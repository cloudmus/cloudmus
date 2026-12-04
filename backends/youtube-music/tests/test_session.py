"""The yt-dlp session: the JavaScript engine, the account's cookies, the cache."""
import asyncio
import contextlib
import json
import os

import pytest
import yt_dlp
from yt_dlp.extractor.youtube.jsc._builtin.ejs import EJSBaseJCP
from yt_dlp.extractor.youtube.jsc._builtin.vendor import _info

from cloudmus_backend_ytmusic import config, playback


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
        answer = FakeYdl.answers.pop(0) if FakeYdl.answers else {"formats": [{"acodec": "opus", "vcodec": "none"}]}
        if isinstance(answer, Exception):
            raise answer
        return answer


@pytest.fixture
def fake_ydl(monkeypatch):
    FakeYdl.created, FakeYdl.answers = [], []
    monkeypatch.setattr(playback.yt_dlp, "YoutubeDL", FakeYdl)
    return FakeYdl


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


def test_a_guest_sends_no_cookies(fake_ydl):
    _sign_in()
    playback._extract_info("a")
    (session,) = fake_ydl.created
    assert session.cookiejar == []
    # No HLS manifest: one request a track fewer.
    assert session.opts["extractor_args"] == {"youtube": {"skip": ["hls"]}}
    assert session.urls == ["https://music.youtube.com/watch?v=a"]


NO_AUDIO = {"formats": [{"acodec": "none", "vcodec": "avc1"}]}


def _error(text):
    return yt_dlp.utils.DownloadError(f"ERROR: [youtube] a: {text}")


def test_a_guest_does_without_the_engine(fake_ydl):
    playback._extract_info("a")
    playback._extract_info("b")
    (session,) = fake_ydl.created
    assert session.opts["js_runtimes"] == {}


def test_the_account_has_the_engine_from_the_start(fake_ydl):
    _sign_in()
    _stream_with_account()
    playback._extract_info("a")
    assert fake_ydl.created[0].opts["js_runtimes"]


@pytest.mark.parametrize("answer", [NO_AUDIO, _error("Video unavailable")])
def test_a_guest_turns_to_the_engine_without_a_stream(fake_ydl, answer):
    fake_ydl.answers = [answer]
    assert playback._audio_only(playback._extract_info("a"))
    plain, engine = fake_ydl.created
    assert plain.opts["js_runtimes"] == {}
    assert engine.opts["js_runtimes"]
    # The next track starts without it again, and both sessions are kept.
    fake_ydl.answers = [answer]
    playback._extract_info("b")
    assert len(fake_ydl.created) == 2
    assert len(plain.urls) == len(engine.urls) == 2


@pytest.mark.parametrize("text", [
    "Sign in to confirm you’re not a bot.",
    "Unable to download API page: Temporary failure in name resolution",
])
def test_a_refused_or_dead_connection_is_not_asked_again(fake_ydl, text):
    fake_ydl.answers = [_error(text)]
    with pytest.raises(yt_dlp.utils.DownloadError):
        playback._extract_info("a")
    assert len(fake_ydl.created) == 1


def test_the_first_answer_stands_when_the_engine_fails_too(fake_ydl):
    fake_ydl.answers = [_error("Video unavailable"), _error("Sign in to confirm you’re not a bot.")]
    with pytest.raises(yt_dlp.utils.DownloadError, match="Video unavailable"):
        playback._extract_info("a")


def test_a_refused_url_is_next_asked_of_the_engine(fake_ydl, monkeypatch):
    playable = {"formats": [{"acodec": "opus", "vcodec": "none", "url": "https://u", "ext": "webm"}]}
    fake_ydl.answers = [playable, playable]
    verdicts = iter([False, True])
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: next(verdicts))
    with pytest.raises(playback.StreamRejected):
        playback._resolve_stream_sync("a", "best")
    playback._resolve_stream_sync("a", "best")
    assert [bool(s.opts["js_runtimes"]) for s in fake_ydl.created] == [False, False, True]
    assert [len(s.urls) for s in fake_ydl.created] == [1, 0, 1]


def test_account_cookies_go_into_the_jar_only(fake_ydl):
    _sign_in()
    _stream_with_account()
    playback._extract_info("a")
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


def test_without_a_sign_in_the_setting_changes_nothing(fake_ydl):
    _stream_with_account()
    playback._extract_info("a")
    assert fake_ydl.created[0].cookiejar == []


def test_session_follows_the_setting_and_the_sign_in(fake_ydl):
    _sign_in()
    playback._extract_info("a")
    _stream_with_account()
    playback._extract_info("b")
    playback._extract_info("c")
    assert len(fake_ydl.created) == 2
    _sign_in("SID=other")
    stat = config.BROWSER_HEADERS_FILE.stat()
    os.utime(config.BROWSER_HEADERS_FILE, ns=(stat.st_atime_ns, stat.st_mtime_ns + 1))
    playback._extract_info("d")
    assert [c.value for c in fake_ydl.created[-1].cookiejar] == ["other"]
    config.clear_browser_auth()
    playback._extract_info("e")
    assert fake_ydl.created[-1].cookiejar == []


@pytest.mark.parametrize("answer", [
    {"formats": [{"acodec": "none", "vcodec": "avc1"}]},
    yt_dlp.utils.DownloadError("ERROR: [youtube] a: Requested format is not available"),
])
def test_account_falls_back_to_all_clients_without_audio(fake_ydl, answer):
    _sign_in()
    _stream_with_account()
    fake_ydl.answers = [answer]
    info = playback._extract_info("a")
    assert playback._audio_only(info)
    narrow, wide = fake_ydl.created
    assert "extractor_args" not in wide.opts
    assert wide.cookiejar


def test_account_does_not_fall_back_on_other_errors(fake_ydl):
    _sign_in()
    _stream_with_account()
    fake_ydl.answers = [yt_dlp.utils.DownloadError("ERROR: [youtube] a: Video unavailable")]
    with pytest.raises(yt_dlp.utils.DownloadError):
        playback._extract_info("a")
    assert len(fake_ydl.created) == 1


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
    import time

    expires = int(time.time()) + 3600 if expires is None else expires
    return http.cookiejar.Cookie(
        version=0, name=name, value=value, port=None, port_specified=False,
        domain=domain, domain_specified=True, domain_initial_dot=domain.startswith("."),
        path="/", path_specified=True, secure=True, expires=expires or None, discard=not expires,
        comment=None, comment_url=None, rest={},
    )


def _visit_setting(fake_ydl, *cookies):
    """One track, on which YouTube sets these cookies."""
    playback._extract_info("a")
    fake_ydl.created[-1].cookiejar.extend(cookies)
    playback._extract_info("b")


def _next_session(fake_ydl):
    playback._ydl = None
    playback._extract_info("c")
    return fake_ydl.created[-1]


def test_a_guest_comes_back_as_the_same_visitor(fake_ydl):
    _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "me"), _cookie("YSC", expires=0),
                   _cookie("other", domain=".example.com"))
    later = _next_session(fake_ydl)
    # Not the browser-session cookie, nor anybody else's.
    assert [(c.name, c.value) for c in later.cookiejar] == [("VISITOR_INFO1_LIVE", "me")]


def test_the_account_is_not_given_the_guests_cookies(fake_ydl):
    _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "me"))
    _sign_in()
    _stream_with_account()
    playback._extract_info("c")
    assert "VISITOR_INFO1_LIVE" not in {c.name for c in fake_ydl.created[-1].cookiejar}


def test_an_unreadable_cookie_file_means_a_new_visitor(fake_ydl):
    playback.CACHE_ROOT.mkdir(parents=True)
    (playback.CACHE_ROOT / playback.GUEST_COOKIES_NAME).write_text("garbage")
    playback._extract_info("a")
    assert fake_ydl.created[0].cookiejar == []


@pytest.mark.asyncio
@pytest.mark.parametrize("trouble", ["bot check", "403", "unavailable"])
async def test_trouble_with_the_visitor_makes_a_new_one(fake_ydl, monkeypatch, trouble):

    _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "me"))
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 0.01)
    if trouble == "bot check":
        fake_ydl.answers = [_error("Sign in to confirm you're not a bot")]
    elif trouble == "unavailable":
        fake_ydl.answers = [_error("Video unavailable"), NO_AUDIO]
    verdicts = iter([trouble != "403", True, True])
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: next(verdicts))
    fake_ydl.answers += [{"formats": [{"acodec": "opus", "vcodec": "none", "url": "https://u"}]}] * 3
    with contextlib.suppress(playback.BotCheckRequired):
        await playback.resolve_stream_with_retry("z", asyncio.Event())
    playback._ydl = None
    playback._extract_info("y")
    assert fake_ydl.created[-1].cookiejar == []


def test_an_ordinary_failure_keeps_the_visitor(fake_ydl):
    _visit_setting(fake_ydl, _cookie("VISITOR_INFO1_LIVE", "me"))
    fake_ydl.answers = [TimeoutError("boom")]
    with pytest.raises(TimeoutError):
        playback._extract_info("c")
    playback._extract_info("d")
    assert [c.value for c in fake_ydl.created[-1].cookiejar] == ["me"]
