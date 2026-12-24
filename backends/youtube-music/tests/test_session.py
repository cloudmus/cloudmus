"""The yt-dlp session: the JavaScript engine, the account's cookies, the cache."""
import asyncio
import json
import os
import threading
import time
from types import SimpleNamespace

import pytest
import yt_dlp
from yt_dlp.extractor.youtube.jsc._builtin.ejs import EJSBaseJCP
from yt_dlp.extractor.youtube.jsc._builtin.vendor import _info

from cloudmus_backend_ytmusic import config, playback
from rpc_common.errors import OfflineError


def _sign_in(cookie="SID=abc; __Secure-3PAPISID=x/y=z; LOGIN_INFO=l"):
    config.browser_headers_path().write_text(json.dumps({"Cookie": cookie, "x-goog-authuser": "0"}))


def _stream_with_account(on=True):
    config.settings_store().update({config.STREAM_WITH_ACCOUNT: on})


class FakeJar(list):
    set_cookie = list.append


class FakeYdl:
    created: list = []
    answers: list = []

    def __init__(self, opts):
        self.opts = opts
        self.cookiejar = FakeJar()
        self.urls = []
        FakeYdl.created.append(self)

    def extract_info(self, url, download=False):
        self.urls.append(url)
        answer = FakeYdl.answers.pop(0) if FakeYdl.answers else AUDIO
        if callable(answer):
            answer = answer(self)
        if isinstance(answer, Exception):
            raise answer
        return answer


@pytest.fixture
def fake_ydl(monkeypatch):
    FakeYdl.created, FakeYdl.answers = [], []
    monkeypatch.setattr(playback.yt_dlp, "YoutubeDL", FakeYdl)
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: True)
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.001)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 0.001)
    return FakeYdl


async def _resolve(video_id="a", quality="best", cancel_event=None):
    return await playback.resolve_stream_with_retry(video_id, cancel_event or asyncio.Event(), quality)


def test_ejs_is_the_version_this_yt_dlp_expects():
    import yt_dlp_ejs

    assert yt_dlp_ejs.version == _info.VERSION


def test_yt_dlp_still_has_the_player_cache_switch():
    # A private attribute, turned on by playback.py: a bump must not lose it.
    assert "_ENABLE_PREPROCESSED_PLAYER_CACHE" in vars(EJSBaseJCP)


def test_packaged_engine_is_the_only_one(monkeypatch):
    monkeypatch.setenv(playback.JS_RUNTIME_ENV, "/lib/libqjs.so")
    assert playback._js_runtimes() == {"quickjs": {"path": "/lib/libqjs.so"}}


def test_engine_beside_the_interpreter_is_used(monkeypatch, tmp_path):
    monkeypatch.delenv(playback.JS_RUNTIME_ENV, raising=False)
    monkeypatch.setattr(playback.sysconfig, "get_path", lambda name: str(tmp_path))
    assert set(playback._js_runtimes()) == {"deno", "node", "quickjs"}
    qjs = tmp_path / ("qjs" + (playback.sysconfig.get_config_var("EXE") or ""))
    qjs.write_bytes(b"")
    assert playback._js_runtimes() == {"quickjs": {"path": str(qjs)}}


@pytest.mark.asyncio
async def test_a_guest_sends_no_cookies(fake_ydl):
    _sign_in()
    await _resolve("a")
    (session,) = fake_ydl.created
    assert session.cookiejar == []
    # No HLS manifest: one request a track fewer.
    assert session.opts["extractor_args"] == {"youtube": {"skip": ["hls"]}}
    assert session.urls == ["https://music.youtube.com/watch?v=a"]


AUDIO = {"formats": [{"acodec": "opus", "vcodec": "none", "url": "https://audio.test", "ext": "webm"}]}
NO_AUDIO = {"formats": [{"acodec": "none", "vcodec": "avc1"}]}


BOT_CHECK = "Sign in to confirm you’re not a bot."


def _error(text):
    return yt_dlp.utils.DownloadError(f"ERROR: [youtube] a: {text}")


@pytest.mark.asyncio
async def test_a_guest_does_without_the_engine(fake_ydl):
    await _resolve("a")
    await _resolve("b")
    (session,) = fake_ydl.created
    assert session.opts["js_runtimes"] == {}


@pytest.mark.asyncio
async def test_the_account_has_the_engine_from_the_start(fake_ydl):
    _sign_in()
    _stream_with_account()
    await _resolve("a")
    assert fake_ydl.created[0].opts["js_runtimes"]


@pytest.mark.parametrize("answer", [NO_AUDIO, _error("Video unavailable")])
@pytest.mark.asyncio
async def test_a_guest_turns_to_the_engine_without_a_stream(fake_ydl, answer):
    fake_ydl.answers = [answer]
    assert (await _resolve("a")).codec == "opus"
    plain, engine = fake_ydl.created
    assert plain.opts["js_runtimes"] == {}
    assert engine.opts["js_runtimes"]
    # The next track starts without it again, and both sessions are kept.
    fake_ydl.answers = [answer]
    await _resolve("b")
    assert len(fake_ydl.created) == 2
    assert len(plain.urls) == len(engine.urls) == 2


@pytest.mark.asyncio
async def test_a_dead_connection_is_only_retried_once(fake_ydl):
    offline = _error("Unable to download API page: Temporary failure in name resolution")
    fake_ydl.answers = [offline, offline]
    with pytest.raises(OfflineError):
        await _resolve()
    assert len(fake_ydl.created) == 2
    assert all(not session.opts["js_runtimes"] for session in fake_ydl.created)


@pytest.mark.asyncio
async def test_the_first_answer_stands_when_the_engine_fails_too(fake_ydl):
    fake_ydl.answers = [_error("Video unavailable"), _error(BOT_CHECK)] * 2
    with pytest.raises(LookupError, match="video unavailable"):
        await _resolve()
    assert len(fake_ydl.created) == 4


@pytest.mark.asyncio
async def test_a_refused_url_is_next_asked_of_the_engine(fake_ydl, monkeypatch):
    verdicts = iter([False, True])
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: next(verdicts))
    await _resolve()
    assert [bool(s.opts["js_runtimes"]) for s in fake_ydl.created] == [False, False, True]
    assert [len(s.urls) for s in fake_ydl.created] == [1, 0, 1]


@pytest.mark.asyncio
async def test_account_cookies_go_into_the_jar_only(fake_ydl):
    _sign_in()
    _stream_with_account()
    await _resolve("a")
    (session,) = fake_ydl.created
    assert {c.name: c.value for c in session.cookiejar} == {
        "SID": "abc", "__Secure-3PAPISID": "x/y=z", "LOGIN_INFO": "l"}
    assert all(c.domain == ".youtube.com" and c.secure for c in session.cookiejar)
    assert "cookiefile" not in session.opts
    assert session.opts["extractor_args"] == {"youtube": {"player_client": [playback.ACCOUNT_CLIENT]}}
    assert session.urls == ["https://www.youtube.com/watch?v=a"]


def test_real_session_takes_the_cookies():
    _sign_in()
    _stream_with_account()
    ydl = playback._new_session(account=True)
    assert "LOGIN_INFO" in {c.name for c in ydl.cookiejar}


@pytest.mark.asyncio
async def test_without_a_sign_in_the_setting_changes_nothing(fake_ydl):
    _stream_with_account()
    await _resolve("a")
    assert fake_ydl.created[0].cookiejar == []


@pytest.mark.asyncio
async def test_session_follows_the_setting_and_the_sign_in(fake_ydl):
    _sign_in()
    await _resolve("a")
    _stream_with_account()
    await _resolve("b")
    await _resolve("c")
    assert len(fake_ydl.created) == 2
    _sign_in("SID=other")
    stat = config.BROWSER_HEADERS_FILE.stat()
    os.utime(config.BROWSER_HEADERS_FILE, ns=(stat.st_atime_ns, stat.st_mtime_ns + 1))
    await _resolve("d")
    assert [c.value for c in fake_ydl.created[-1].cookiejar] == ["other"]
    config.clear_browser_auth()
    await _resolve("e")
    assert fake_ydl.created[-1].cookiejar == []


@pytest.mark.parametrize("answer", [
    {"formats": [{"acodec": "none", "vcodec": "avc1"}]},
    yt_dlp.utils.DownloadError("ERROR: [youtube] a: Requested format is not available"),
])
@pytest.mark.asyncio
async def test_account_falls_back_to_all_clients_without_audio(fake_ydl, answer):
    _sign_in()
    _stream_with_account()
    fake_ydl.answers = [answer]
    assert (await _resolve("a")).codec == "opus"
    narrow, wide = fake_ydl.created
    assert "extractor_args" not in wide.opts
    assert wide.cookiejar


@pytest.mark.asyncio
async def test_account_does_not_fall_back_on_other_errors(fake_ydl):
    _sign_in()
    _stream_with_account()
    fake_ydl.answers = [_error("Video unavailable")] * 2
    with pytest.raises(LookupError, match="video unavailable"):
        await _resolve()
    assert len(fake_ydl.created) == 2
    assert all(_player_client(s) == playback.ACCOUNT_CLIENT for s in fake_ydl.created)


def test_cache_keeps_only_the_newest_players():
    solver = playback._cache_dir() / "challenge-solver"
    solver.mkdir(parents=True)
    names = [f"{age}" for age in range(playback.CACHED_PLAYERS + 2)]  # newest first
    for age, name in enumerate(names):
        file = solver / f"player,{name}.json"
        file.write_text("{}")
        os.utime(file, (1_000_000 - age, 1_000_000 - age))
    (playback.CACHE_ROOT / "2000.01.01").mkdir()
    playback._prune_cache()
    kept = [f"player,{name}.json" for name in names[: playback.CACHED_PLAYERS]]
    assert sorted(f.name for f in solver.iterdir()) == kept
    assert [d.name for d in playback.CACHE_ROOT.iterdir()] == [playback._cache_dir().name]


def _cookie(name, value="v", expires=None, domain=".youtube.com"):
    import http.cookiejar

    expires = int(time.time()) + 3600 if expires is None else expires
    return http.cookiejar.Cookie(
        version=0, name=name, value=value, port=None, port_specified=False,
        domain=domain, domain_specified=True, domain_initial_dot=domain.startswith("."),
        path="/", path_specified=True, secure=True, expires=expires or None, discard=not expires,
        comment=None, comment_url=None, rest={},
    )


def _player_client(ydl):
    return ydl.opts.get("extractor_args", {}).get("youtube", {}).get("player_client", [None])[0]


def _cookie_values(ydl):
    return [c.value for c in ydl.cookiejar]


def _sees_visitor(*values, answer=AUDIO, sets=None):
    def extract(ydl):
        assert _cookie_values(ydl) == list(values)
        if sets:
            ydl.cookiejar.clear()
            ydl.cookiejar.extend(sets)
        return answer
    return extract


async def _visit_setting(fake_ydl, *cookies):
    fake_ydl.answers = [_sees_visitor(sets=cookies)]
    await _resolve("first")
    return playback._guest_cookies_file()


def _progressive(**overrides):
    return {
        "format_id": "18", "acodec": "mp4a.40.2", "vcodec": "avc1.42001E",
        "ext": "mp4", "protocol": "https", "url": "https://progressive.test",
        "filesize": 6_000_000, "height": 360, "tbr": 602, **overrides,
    }


@pytest.fixture
def clock(monkeypatch):
    clock = SimpleNamespace(now=100.0)
    monkeypatch.setattr(playback, "time", SimpleNamespace(monotonic=lambda: clock.now, time=time.time))
    return clock


@pytest.mark.asyncio
async def test_a_guest_comes_back_as_the_same_visitor(fake_ydl, clock):
    await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "me"), _cookie("YSC", expires=0),
                         _cookie("other", domain=".example.com"))
    clock.now += playback.YDL_MAX_AGE + 1
    await _resolve("later")
    # Not the browser-session cookie, nor anybody else's.
    assert [(c.name, c.value) for c in fake_ydl.created[-1].cookiejar] == [("VISITOR_INFO1_LIVE", "me")]


@pytest.mark.asyncio
async def test_the_account_is_not_given_the_guests_cookies(fake_ydl):
    await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "me"))
    _sign_in()
    _stream_with_account()
    await _resolve()
    assert "VISITOR_INFO1_LIVE" not in {c.name for c in fake_ydl.created[-1].cookiejar}


@pytest.mark.asyncio
async def test_an_unreadable_cookie_file_means_a_new_visitor(fake_ydl):
    playback.CACHE_ROOT.mkdir(parents=True)
    playback._guest_cookies_file().write_text("garbage")
    await _resolve()
    assert fake_ydl.created[0].cookiejar == []


@pytest.mark.asyncio
@pytest.mark.parametrize("trouble", ["403", "unavailable"])
async def test_failed_visitors_leave_the_saved_cookies_untouched(fake_ydl, monkeypatch, trouble):
    path = await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "saved"))
    saved = path.read_bytes()
    changed = (_cookie("VISITOR_INFO1_LIVE", "unproven"),)
    if trouble == "403":
        monkeypatch.setattr(playback, "MAX_ATTEMPTS", 2)
        monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: False)
        fake_ydl.answers = [_sees_visitor("saved", sets=changed), _sees_visitor(sets=changed), NO_AUDIO, NO_AUDIO]
        with pytest.raises(RuntimeError, match=r"failed after 2 attempts: .*403"):
            await _resolve()
    else:
        unavailable = _error("Video unavailable")
        fake_ydl.answers = [
            _sees_visitor("saved", answer=unavailable, sets=changed), unavailable,
            _sees_visitor(answer=unavailable, sets=changed), unavailable,
        ]
        with pytest.raises(LookupError, match="video unavailable"):
            await _resolve()
        assert all(_player_client(s) is None for s in fake_ydl.created)
    assert path.read_bytes() == saved

    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: True)
    fake_ydl.answers = [_sees_visitor("saved")]
    await _resolve("another")


@pytest.mark.asyncio
async def test_a_new_visitor_replaces_the_saved_one_only_after_its_stream_is_accepted(fake_ydl, monkeypatch, clock):
    path = await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "saved"))
    saved = path.read_bytes()
    fake_ydl.answers = [
        _sees_visitor("saved", sets=(_cookie("VISITOR_INFO1_LIVE", "refused"),)),
        _sees_visitor(sets=(_cookie("VISITOR_INFO1_LIVE", "accepted"),)),
    ]
    verdicts = iter([False, True])

    def probe(url, headers, size=None):
        assert path.read_bytes() == saved
        return next(verdicts)

    monkeypatch.setattr(playback, "_stream_accepted", probe)
    await _resolve()
    assert b"accepted" in path.read_bytes()
    # The ordinary session and its engine session share the accepted visitor.
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: True)
    fake_ydl.answers = [_sees_visitor("accepted"), _sees_visitor("accepted")]
    await _resolve("plain")
    clock.now += playback.YDL_MAX_AGE + 1
    await _resolve("restarted")


@pytest.mark.asyncio
@pytest.mark.parametrize("fresh", [False, True])
async def test_bot_check_keeps_saved_cookies_and_uses_the_fallback_immediately(fake_ydl, monkeypatch, clock, fresh):
    path = await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "saved"))
    saved = path.read_bytes()
    if fresh:
        verdicts = iter([False, True])
        monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: next(verdicts))
        fake_ydl.answers = [AUDIO]
    bot = _sees_visitor(*(() if fresh else ("saved",)), answer=_error(BOT_CHECK),
                        sets=(_cookie("VISITOR_INFO1_LIVE", "bot"),))
    fake_ydl.answers += [bot, _sees_visitor(answer={"formats": [_progressive()]},
                                          sets=(_cookie("VISITOR_INFO1_LIVE", "fallback"),))]
    assert (await _resolve()).mimeType == "video/mp4"
    assert sum(len(s.urls) for s in fake_ydl.created) == (4 if fresh else 3)
    assert path.read_bytes() == saved

    clock.now += playback.BOT_CHECK_PAUSE
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: True)
    fake_ydl.answers = [_sees_visitor("saved")]
    assert (await _resolve("after-pause")).mimeType == "audio/webm"


@pytest.mark.asyncio
@pytest.mark.parametrize("abr", [None, 96.2])
async def test_account_403_uses_the_smallest_progressive_format_from_the_same_answer(fake_ydl, monkeypatch, abr):
    path = await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "saved"))
    saved = path.read_bytes()
    _sign_in()
    _stream_with_account()
    fallback = _progressive(format_id="custom", abr=abr)
    fake_ydl.answers = [{"http_headers": {"User-Agent": "test"}, "formats": [
        *AUDIO["formats"],
        _progressive(url="https://too-large.test", filesize=18_000_000),
        _progressive(url="https://hls.test", filesize=1, protocol="m3u8_native"),
        _progressive(url="https://sabr.test", filesize=1, protocol="sabr"),
        _progressive(url="https://dash.test", filesize=1, manifest_url="https://dash.test/a.mpd"),
        _progressive(url="http://insecure.test", filesize=1),
        _progressive(url="https://video-only.test", filesize=1, acodec="none"),
        fallback,
    ]}]
    probes = []

    def probe(url, headers, size=None):
        probes.append((url, headers, size))
        return url != AUDIO["formats"][0]["url"]

    monkeypatch.setattr(playback, "_stream_accepted", probe)
    stream = await _resolve(quality="low")
    assert path.read_bytes() == saved
    _, account = fake_ydl.created
    assert _player_client(account) == playback.ACCOUNT_CLIENT
    assert len(account.urls) == 1
    assert probes == [("https://audio.test", {"User-Agent": "test"}, None),
                      (fallback["url"], {"User-Agent": "test"}, fallback["filesize"])]
    assert (stream.url, stream.mimeType, stream.codec) == (fallback["url"], "video/mp4", "aac")
    assert stream.bitrateKbps == (96 if abr else None)
    assert stream.maxConnections == playback.STREAM_CONNECTIONS


@pytest.mark.asyncio
async def test_account_403_tries_a_guest_client_when_its_own_answer_has_no_progressive_stream(fake_ydl, monkeypatch):
    _sign_in()
    _stream_with_account()
    fake_ydl.answers = [AUDIO, _sees_visitor(answer={"formats": [_progressive()]})]
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: url != "https://audio.test")
    assert (await _resolve()).mimeType == "video/mp4"
    assert [_player_client(s) for s in fake_ydl.created] == [playback.ACCOUNT_CLIENT, "web_music"]


@pytest.mark.asyncio
async def test_account_403_keeps_its_original_error_when_the_fallback_fails(fake_ydl, monkeypatch):
    _sign_in()
    _stream_with_account()
    fake_ydl.answers = [AUDIO, NO_AUDIO, NO_AUDIO]
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: False)
    with pytest.raises(RuntimeError, match=r"failed after 1 attempt: .*403"):
        await _resolve()
    assert [_player_client(s) for s in fake_ydl.created] == [playback.ACCOUNT_CLIENT, "web_music", "web_embedded"]


@pytest.mark.asyncio
async def test_all_guest_403s_try_both_progressive_clients_in_order(fake_ydl, monkeypatch):
    refused = _progressive(url="https://refused.test")
    fallback = _progressive()
    fake_ydl.answers = [AUDIO] * playback.MAX_ATTEMPTS + [
        {"formats": [refused]}, {"formats": [fallback]},
    ]
    probes = []
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, *args: probes.append(url) or url == fallback["url"])
    assert (await _resolve()).url == fallback["url"]
    assert probes == ["https://audio.test"] * playback.MAX_ATTEMPTS + [refused["url"], fallback["url"]]
    music, embedded = fake_ydl.created[-2:]
    assert [_player_client(s) for s in (music, embedded)] == ["web_music", "web_embedded"]
    assert all(s.opts["js_runtimes"] and not s.cookiejar for s in (music, embedded))


@pytest.mark.asyncio
async def test_bot_check_pause_reuses_fallback_sessions_and_keeps_the_original_error(fake_ydl):
    progressive = {"formats": [_progressive()]}
    fake_ydl.answers = [_error(BOT_CHECK), progressive, progressive, _error("no formats"), NO_AUDIO]
    assert (await _resolve("one")).mimeType == "video/mp4"
    assert (await _resolve("two")).mimeType == "video/mp4"
    with pytest.raises(playback.BotCheckRequired, match="Change the connection"):
        await _resolve("three")
    assert [_player_client(s) for s in fake_ydl.created] == [None, "web_music", "web_embedded"]
    assert [len(s.urls) for s in fake_ydl.created] == [1, 3, 1]

    fake_ydl.answers = [progressive]
    assert (await _resolve("four")).mimeType == "video/mp4"
    assert _player_client(fake_ydl.created[-1]) == "web_music"


@pytest.mark.asyncio
async def test_guest_pause_and_cached_fallback_end_at_the_same_time(fake_ydl, clock):
    url = f"https://progressive.test?expire={int(time.time() + 6 * 3600)}"
    progressive = {"formats": [_progressive(url=url)]}
    fake_ydl.answers = [_error(BOT_CHECK), progressive, progressive]
    assert (await _resolve("one")).url == url
    clock.now += playback.BOT_CHECK_PAUSE - 5
    assert (await _resolve("two")).url == url
    assert (await _resolve("two")).url == url
    assert [len(s.urls) for s in fake_ydl.created] == [1, 2]

    clock.now += 5
    assert (await _resolve("two")).url == "https://audio.test"
    assert _player_client(fake_ydl.created[-1]) is None
    assert playback._guest.bot_check_until == 0


@pytest.mark.asyncio
async def test_an_account_fallback_is_cached_for_at_most_thirty_minutes(fake_ydl, monkeypatch, clock):
    _sign_in()
    _stream_with_account()
    url = f"https://progressive.test?expire={int(time.time() + 6 * 3600)}"
    fake_ydl.answers = [{"formats": [*AUDIO["formats"], _progressive(url=url)]}]
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: url != "https://audio.test")
    assert (await _resolve()).url == url
    clock.now += playback.BOT_CHECK_PAUSE - 1
    assert (await _resolve()).url == url
    assert len(fake_ydl.created[0].urls) == 1

    clock.now += 1
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: True)
    assert (await _resolve()).url == "https://audio.test"
    assert len(fake_ydl.created) == 2


@pytest.mark.asyncio
async def test_account_does_not_set_or_heed_guest_pause(fake_ydl):
    _sign_in()
    _stream_with_account()
    fake_ydl.answers = [_error(BOT_CHECK)]
    with pytest.raises(playback.BotCheckRequired, match="Change the connection"):
        await _resolve("account-blocked")

    _stream_with_account(False)
    assert (await _resolve("guest-before")).mimeType == "audio/webm"
    progressive = {"formats": [_progressive()]}
    fake_ydl.answers = [_error(BOT_CHECK), progressive]
    assert (await _resolve("guest-blocked")).mimeType == "video/mp4"

    _stream_with_account()
    assert (await _resolve("account-allowed")).mimeType == "audio/webm"
    assert _player_client(fake_ydl.created[-1]) == playback.ACCOUNT_CLIENT
    _stream_with_account(False)
    fake_ydl.answers = [progressive]
    assert (await _resolve("guest-still-blocked")).mimeType == "video/mp4"


@pytest.mark.asyncio
@pytest.mark.parametrize("reason", ["Video unavailable", "Private video", "Sign in to confirm your age"])
async def test_an_unplayable_track_does_not_reach_the_progressive_clients(fake_ydl, reason):
    failure = _error(reason)
    fake_ydl.answers = [failure] * 4
    with pytest.raises(LookupError, match="video unavailable"):
        await _resolve()
    assert all(_player_client(s) is None for s in fake_ydl.created)


@pytest.mark.asyncio
async def test_cancellation_during_a_bot_check_prevents_the_fallback(fake_ydl):
    cancel = asyncio.Event()

    def blocked(ydl):
        cancel.set()
        return _error(BOT_CHECK)

    fake_ydl.answers = [blocked]
    with pytest.raises(asyncio.CancelledError):
        await _resolve(cancel_event=cancel)
    assert len(fake_ydl.created) == 1


@pytest.mark.asyncio
async def test_an_ordinary_failure_keeps_the_visitor_but_drops_the_session(fake_ydl, monkeypatch):
    await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "me"))
    await _resolve("reuse")
    assert len(fake_ydl.created) == 1

    monkeypatch.setattr(playback, "MAX_ATTEMPTS", 1)
    fake_ydl.answers = [TimeoutError("boom")]
    with pytest.raises(RuntimeError, match="boom"):
        await _resolve("fails")
    await _resolve("later")
    assert len(fake_ydl.created) == 2
    assert _cookie_values(fake_ydl.created[-1]) == ["me"]


@pytest.fixture
def availability_clock(monkeypatch):
    start = time.time()
    clock = SimpleNamespace(elapsed=0.0)
    clock.monotonic = lambda: clock.elapsed
    clock.time = lambda: start + clock.elapsed

    def sleep(seconds):
        clock.elapsed += seconds

    clock.sleep = sleep
    monkeypatch.setattr(playback, "time", clock)
    return clock


def _audio_url(**overrides):
    return {"formats": [{**AUDIO["formats"][0], **overrides}]}


@pytest.mark.asyncio
@pytest.mark.parametrize("account", [False, True])
async def test_a_fresh_audio_url_can_start_working_before_available_at(
    fake_ydl, monkeypatch, availability_clock, caplog, account,
):
    if account:
        _sign_in()
        _stream_with_account()
    clock = availability_clock
    fake_ydl.answers = [_audio_url(available_at=clock.time() + 5)]
    probes = []

    def probe(url, headers, size=None):
        assert not playback._ydl_lock.locked()
        probes.append((url, clock.monotonic()))
        return len(probes) >= 3

    monkeypatch.setattr(playback, "_stream_accepted", probe)
    with caplog.at_level("INFO", logger=playback.__name__):
        assert (await _resolve()).url == "https://audio.test"
    assert probes == [("https://audio.test", elapsed) for elapsed in (0, 1, 2)]
    (session,) = fake_ydl.created
    assert len(session.urls) == 1
    assert [message for message in caplog.messages if "availability" in message] == [
        "YouTube: waiting for stream availability (5.0 s until available_at)",
        "YouTube: stream availability wait finished after 2.0 s",
    ]
    await _resolve("next")
    assert len(fake_ydl.created) == 1


@pytest.mark.asyncio
@pytest.mark.parametrize(("available_in", "expected_wait"), [
    (None, 0),
    (-1, 0),
    (2, 3),
    (600, playback.MAX_AVAILABILITY_WAIT),
])
async def test_account_uses_progressive_after_a_real_refusal(
    fake_ydl, monkeypatch, availability_clock, available_in, expected_wait,
):
    _sign_in()
    _stream_with_account()
    clock = availability_clock
    available_at = None if available_in is None else clock.time() + available_in
    audio = _audio_url(available_at=available_at)
    fallback = _progressive(available_at=clock.time() + 100)
    fake_ydl.answers = [{"formats": [*audio["formats"], fallback]}]
    probes = []

    def probe(url, headers, size=None):
        assert not playback._ydl_lock.locked()
        probes.append((url, clock.monotonic()))
        return url == fallback["url"]

    monkeypatch.setattr(playback, "_stream_accepted", probe)
    assert (await _resolve()).url == fallback["url"]
    assert probes == [("https://audio.test", elapsed) for elapsed in range(int(expected_wait) + 1)] + [
        (fallback["url"], expected_wait),
    ]
    (session,) = fake_ydl.created
    assert len(session.urls) == 1


@pytest.mark.asyncio
@pytest.mark.parametrize("account", [False, True])
async def test_a_progressive_url_can_wait_for_availability(fake_ydl, monkeypatch, availability_clock, account):
    clock = availability_clock
    fallback = _progressive(available_at=clock.time() + 5)
    if account:
        _sign_in()
        _stream_with_account()
        fake_ydl.answers = [{"formats": [*AUDIO["formats"], fallback]}]
    else:
        fake_ydl.answers = [_error(BOT_CHECK), {"formats": [fallback]}]
    probes = []

    def probe(url, headers, size=None):
        assert not playback._ydl_lock.locked()
        if url != fallback["url"]:
            return False
        probes.append(clock.monotonic())
        return len(probes) == 2

    monkeypatch.setattr(playback, "_stream_accepted", probe)
    assert (await _resolve()).url == fallback["url"]
    assert probes == [0, 1]


@pytest.mark.asyncio
async def test_a_cached_url_refused_by_the_cdn_is_reextracted_immediately(fake_ydl, monkeypatch, availability_clock):
    clock = availability_clock
    url = f"https://cached.test?expire={int(clock.time() + 3600)}"
    fake_ydl.answers = [_audio_url(url=url, available_at=clock.time() + 20)]
    assert (await _resolve()).url == url

    def probe(candidate, headers, size=None):
        assert not playback._ydl_lock.locked()
        return candidate != url

    monkeypatch.setattr(playback, "_stream_accepted", probe)
    assert (await _resolve()).url == "https://audio.test"
    assert clock.monotonic() == 0
    assert len(fake_ydl.created[0].urls) == 2


@pytest.mark.asyncio
async def test_cancel_during_availability_wait_stops_promptly(fake_ydl, monkeypatch):
    loop = asyncio.get_running_loop()
    sleeping = asyncio.Event()
    cancel = asyncio.Event()
    fake_ydl.answers = [_audio_url(available_at=time.time() + 20)]
    probes = []

    def sleep(seconds):
        loop.call_soon_threadsafe(sleeping.set)
        time.sleep(seconds)

    monkeypatch.setattr(playback, "time", SimpleNamespace(time=time.time, monotonic=time.monotonic, sleep=sleep))
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, *args: probes.append(url) or False)
    pending = asyncio.create_task(_resolve(cancel_event=cancel))
    try:
        await asyncio.wait_for(sleeping.wait(), 0.5)
    finally:
        cancel.set()
    with pytest.raises(asyncio.CancelledError):
        # Shielding ensures the timeout cannot masquerade as prompt cancellation.
        await asyncio.wait_for(asyncio.shield(pending), 0.4)
    assert probes == ["https://audio.test"]


@pytest.fixture
def gated_availability_wait(availability_clock):
    def make_gate():
        clock = availability_clock
        loop = asyncio.get_running_loop()
        entered = asyncio.Event()
        release = threading.Event()
        advance = clock.sleep

        def sleep(seconds):
            if not release.is_set():
                loop.call_soon_threadsafe(entered.set)
                assert release.wait(0.8), "availability wait was not released"
            advance(seconds)

        clock.sleep = sleep
        return entered, release

    return make_gate


@pytest.mark.asyncio
async def test_another_track_resolves_while_the_first_waits(fake_ydl, monkeypatch, availability_clock, gated_availability_wait):
    entered, release = gated_availability_wait()
    clock = availability_clock
    first_url = "https://waiting.test"
    fake_ydl.answers = [_audio_url(url=first_url, available_at=clock.time() + 5), AUDIO]
    probes = []

    def probe(url, headers, size=None):
        probes.append(url)
        return url != first_url or probes.count(first_url) > 1

    monkeypatch.setattr(playback, "_stream_accepted", probe)
    first = asyncio.create_task(_resolve("first"))
    try:
        await asyncio.wait_for(entered.wait(), 0.5)
        assert (await asyncio.wait_for(_resolve("second"), 0.5)).url == "https://audio.test"
        assert not first.done()
    finally:
        release.set()
        stream = await first
    assert stream.url == first_url
    assert probes == [first_url, "https://audio.test", first_url]
    assert len(fake_ydl.created) == 1


@pytest.mark.asyncio
async def test_a_stale_refusal_does_not_drop_a_newer_guest(
    fake_ydl, monkeypatch, availability_clock, gated_availability_wait,
):
    entered, release = gated_availability_wait()
    clock = availability_clock
    path = await _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "original"))
    old_url = "https://old.test"
    fake_ydl.answers = [
        _audio_url(url=old_url, available_at=clock.time() + 5),
        _sees_visitor("original", sets=(_cookie("VISITOR_INFO1_LIVE", "newer"),)),
        NO_AUDIO, NO_AUDIO,
    ]
    monkeypatch.setattr(playback, "MAX_ATTEMPTS", 1)
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, *args: url != old_url)
    old = asyncio.create_task(_resolve("old"))
    try:
        await asyncio.wait_for(entered.wait(), 0.5)
        clock.elapsed += playback.YDL_MAX_AGE + 1
        assert (await asyncio.wait_for(_resolve("new"), 0.5)).url == "https://audio.test"
    finally:
        release.set()
        with pytest.raises(RuntimeError, match="403"):
            await old
    assert b"newer" in path.read_bytes()
    old_session, newer_session, *_ = fake_ydl.created
    await _resolve("next")
    assert len(old_session.urls) == 2
    assert len(newer_session.urls) == 2


@pytest.mark.asyncio
async def test_an_ordinary_probe_already_in_flight_can_end_a_bot_check_pause(
    fake_ydl, monkeypatch, availability_clock, gated_availability_wait,
):
    entered, release = gated_availability_wait()
    clock = availability_clock
    waiting_url = "https://waiting.test"
    fake_ydl.answers = [
        _audio_url(url=waiting_url, available_at=clock.time() + 5),
        _error(BOT_CHECK), {"formats": [_progressive()]},
    ]
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, *args: url != waiting_url or release.is_set())
    waiting = asyncio.create_task(_resolve("waiting"))
    try:
        await asyncio.wait_for(entered.wait(), 0.5)
        assert (await asyncio.wait_for(_resolve("blocked"), 0.5)).mimeType == "video/mp4"
    finally:
        release.set()
        assert (await waiting).mimeType == "audio/webm"
    assert (await _resolve("after")).mimeType == "audio/webm"


@pytest.mark.asyncio
async def test_guest_acceptance_saves_the_cookies_as_of_its_extraction(
    fake_ydl, monkeypatch, availability_clock, gated_availability_wait,
):
    entered, release = gated_availability_wait()
    clock = availability_clock
    waiting_url = "https://waiting.test"
    fake_ydl.answers = [
        _sees_visitor(
            sets=(_cookie("VISITOR_INFO1_LIVE", "from-stream"),),
            answer=_audio_url(url=waiting_url, available_at=clock.time() + 5),
        ),
        _sees_visitor(
            "from-stream", sets=(_cookie("VISITOR_INFO1_LIVE", "from-later-extraction"),), answer=NO_AUDIO,
        ),
        NO_AUDIO,
    ]
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, *args: release.is_set())
    waiting = asyncio.create_task(_resolve("waiting"))
    try:
        await asyncio.wait_for(entered.wait(), 0.5)
        with pytest.raises(LookupError, match="no audio-only formats"):
            await asyncio.wait_for(_resolve("no-audio"), 0.5)
    finally:
        release.set()
        await waiting
    saved = playback._guest_cookies_file().read_bytes()
    assert b"from-stream" in saved
    assert b"from-later-extraction" not in saved
