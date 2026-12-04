import asyncio
import time

import pytest
import yt_dlp

from cloudmus_backend_ytmusic import playback


@pytest.fixture(autouse=True)
def _no_network(monkeypatch):
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: True)


def _format(acodec="opus", vcodec="none", abr=0, url="https://x", ext="webm", http_headers=None):
    f = {"acodec": acodec, "vcodec": vcodec, "abr": abr, "url": url, "ext": ext}
    if http_headers is not None:
        f["http_headers"] = http_headers
    return f


@pytest.mark.asyncio
async def test_resolves_best_audio_by_abr(monkeypatch):
    monkeypatch.setattr(
        playback,
        "_extract_info",
        lambda vid: {
            "formats": [
                _format(abr=70, url="https://low"),
                _format(abr=160, url="https://high", http_headers={"User-Agent": "x"}),
                _format(acodec="opus", vcodec="mp4a", abr=999, url="https://video"),  # not audio-only
            ]
        },
    )
    stream = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert stream.url == "https://high"
    assert stream.headers == {"User-Agent": "x"}
    assert stream.mimeType == "audio/webm"
    assert stream.codec == "opus"
    assert stream.bitrateKbps == 160
    assert stream.maxConnections == playback.STREAM_CONNECTIONS


@pytest.mark.asyncio
async def test_stream_names_aac_by_its_short_name(monkeypatch):
    aac = _format(acodec="mp4a.40.2", abr=129.5, ext="m4a")
    monkeypatch.setattr(playback, "_extract_info", lambda vid: {"formats": [aac]})
    stream = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert (stream.codec, stream.bitrateKbps) == ("aac", 130)


@pytest.mark.asyncio
async def test_retries_then_succeeds(monkeypatch):
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 0.01)

    calls = {"n": 0}

    def fake_extract(vid):
        calls["n"] += 1
        if calls["n"] < 3:
            raise RuntimeError("transient blip")
        return {"formats": [_format(abr=128, url="https://ok")]}

    monkeypatch.setattr(playback, "_extract_info", fake_extract)
    stream = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert stream.url == "https://ok"
    assert calls["n"] == 3


@pytest.mark.asyncio
async def test_gives_up_after_max_attempts(monkeypatch):
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 0.01)
    monkeypatch.setattr(playback, "MAX_ATTEMPTS", 2)

    calls = {"n": 0}

    def fake_extract(vid):
        calls["n"] += 1
        raise RuntimeError("transient blip")

    monkeypatch.setattr(playback, "_extract_info", fake_extract)
    with pytest.raises(RuntimeError):
        await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert calls["n"] == 2


@pytest.mark.asyncio
async def test_cancel_event_aborts_retry(monkeypatch):
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 5.0)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 5.0)

    def fake_extract(vid):
        raise RuntimeError("transient blip")

    monkeypatch.setattr(playback, "_extract_info", fake_extract)

    cancel_event = asyncio.Event()

    async def cancel_soon():
        await asyncio.sleep(0.05)
        cancel_event.set()

    asyncio.create_task(cancel_soon())
    with pytest.raises(asyncio.CancelledError):
        await playback.resolve_stream_with_retry("abc", cancel_event)


@pytest.mark.asyncio
async def test_fails_fast_on_non_transient_error(monkeypatch):
    # Asked once more on a fresh session, not through all the retries.
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    calls = {"n": 0}

    def fake_extract(vid):
        calls["n"] += 1
        raise yt_dlp.utils.DownloadError("ERROR: [youtube] abc: Video unavailable")

    monkeypatch.setattr(playback, "_extract_info", fake_extract)
    with pytest.raises(LookupError):
        await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert calls["n"] == playback.UNAVAILABLE_ANSWERS


@pytest.mark.asyncio
async def test_an_unavailable_answer_that_does_not_repeat_plays(monkeypatch):
    # YouTube says "unavailable" to tracks that play a moment later.
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    answers = iter([yt_dlp.utils.DownloadError("ERROR: [youtube] abc: Video unavailable"), None])

    def fake_extract(vid):
        error = next(answers)
        if error:
            raise error
        return {"formats": [_format(abr=128, url="https://u")]}

    monkeypatch.setattr(playback, "_extract_info", fake_extract)
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: True)
    dropped = {"n": 0}
    monkeypatch.setattr(playback, "_drop_session", lambda: dropped.__setitem__("n", dropped["n"] + 1))
    stream = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert stream.url == "https://u"
    assert dropped["n"] == 1  # the second ask is on a fresh session


@pytest.mark.asyncio
async def test_fails_immediately_when_no_audio_only_formats(monkeypatch):
    calls = {"n": 0}

    def fake_extract(vid):
        calls["n"] += 1
        return {"formats": [_format(acodec="none", vcodec="avc1")]}  # video-only

    monkeypatch.setattr(playback, "_extract_info", fake_extract)
    with pytest.raises(LookupError):
        await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert calls["n"] == 1


@pytest.mark.asyncio
async def test_rejected_url_is_re_resolved_with_a_fresh_session(monkeypatch):
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 0.01)
    monkeypatch.setattr(playback, "_extract_info", lambda vid: {"formats": [_format(abr=128, url="https://u")]})
    verdicts = iter([False, True])
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: next(verdicts))
    dropped = {"n": 0}
    monkeypatch.setattr(playback, "_drop_session", lambda: dropped.__setitem__("n", dropped["n"] + 1))

    stream = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert stream.url == "https://u"
    assert dropped["n"] == 1


@pytest.mark.asyncio
async def test_validation_is_given_the_format_size(monkeypatch):
    monkeypatch.setattr(
        playback, "_extract_info", lambda vid: {"formats": [{**_format(abr=128), "filesize": 3444361}]}
    )
    seen = []
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: seen.append(size) or True)
    await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert seen == [3444361]


def test_probe_asks_for_a_byte_past_the_first_mebibyte():
    # A flagged session's URL serves only the start of the stream.
    assert playback._probe_range(3444361) == "bytes=3444360-3444360"
    assert playback._probe_range(None) == f"bytes={playback.VALIDATE_OFFSET}-{playback.VALIDATE_OFFSET}"
    assert playback._probe_range(0) == f"bytes={playback.VALIDATE_OFFSET}-{playback.VALIDATE_OFFSET}"


@pytest.mark.asyncio
async def test_always_rejected_gives_up(monkeypatch):
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 0.01)
    monkeypatch.setattr(playback, "_extract_info", lambda vid: {"formats": [_format(abr=128)]})
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: False)
    with pytest.raises(RuntimeError):
        await playback.resolve_stream_with_retry("abc", asyncio.Event())


def test_session_is_dropped_on_extraction_error_and_after_max_age(monkeypatch):
    created = []

    class FakeYdl:
        def __init__(self, opts):
            created.append(self)
            self.fail = False
            self.cookiejar = []

        def extract_info(self, url, download=False):
            if self.fail:
                raise TimeoutError("boom")
            return {"formats": [{"acodec": "opus", "vcodec": "none"}]}

    monkeypatch.setattr(playback.yt_dlp, "YoutubeDL", FakeYdl)
    monkeypatch.setattr(playback, "_ydl", None)
    playback._extract_info("a")
    playback._extract_info("b")
    assert len(created) == 1  # reused

    created[0].fail = True
    with pytest.raises(TimeoutError):
        playback._extract_info("c")
    playback._extract_info("d")
    assert len(created) == 2  # dropped after the failure

    monkeypatch.setattr(playback, "YDL_MAX_AGE", -1)
    playback._extract_info("e")
    assert len(created) == 3  # too old


def _tier(format_id, acodec, abr, **kw):
    return {"format_id": format_id, "acodec": acodec, "vcodec": "none", "abr": abr, "ext": "webm", **kw}


_YOUTUBE_FORMATS = [
    _tier("139", "mp4a.40.5", 48.8, ext="m4a"),
    _tier("249", "opus", 46.2),
    _tier("250", "opus", 61.1),
    _tier("140", "mp4a.40.2", 129.5, ext="m4a"),
    _tier("251", "opus", 128.9),
]


@pytest.mark.parametrize("level, expected", [("best", "251"), ("medium", "250"), ("low", "249")])
def test_quality_caps_the_bitrate(level, expected):
    from cloudmus_backend_ytmusic import quality

    assert quality.pick(_YOUTUBE_FORMATS, level)["format_id"] == expected


def test_quality_prefers_opus_over_aac_at_the_same_tier():
    from cloudmus_backend_ytmusic import quality

    formats = [_tier("140", "mp4a.40.2", 129.9, ext="m4a"), _tier("251", "opus", 128.9)]
    assert quality.pick(formats, "best")["format_id"] == "251"


def test_quality_falls_back_to_the_lowest_above_the_cap():
    from cloudmus_backend_ytmusic import quality

    assert quality.pick([_tier("140", "mp4a.40.2", 129.5), _tier("251", "opus", 128.9)], "low")["format_id"] == "251"


def test_quality_prefers_the_original_language_and_uncompressed_audio():
    from cloudmus_backend_ytmusic import quality

    formats = [
        _tier("251-dub", "opus", 130, language_preference=-1),
        _tier("251-drc", "opus", 130, language_preference=10),
        _tier("251", "opus", 129, language_preference=10),
    ]
    assert quality.pick(formats, "best")["format_id"] == "251"


@pytest.mark.asyncio
async def test_stream_uses_the_quality_level(monkeypatch):
    formats = [_format(abr=128, url="https://high"), _format(abr=62, url="https://mid"), _format(abr=48, url="https://low")]
    monkeypatch.setattr(playback, "_extract_info", lambda vid: {"formats": formats})
    stream = await playback.resolve_stream_with_retry("abc", asyncio.Event(), "medium")
    assert stream.url == "https://mid"


@pytest.mark.asyncio
async def test_not_available_video_fails_fast(monkeypatch):
    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    calls = {"n": 0}

    def fake_extract(vid):
        calls["n"] += 1
        raise yt_dlp.utils.DownloadError("ERROR: [youtube] abc: This video is not available")

    monkeypatch.setattr(playback, "_extract_info", fake_extract)
    with pytest.raises(LookupError):
        await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert calls["n"] == playback.UNAVAILABLE_ANSWERS


@pytest.mark.asyncio
async def test_network_down_is_reported_offline_after_two_attempts(monkeypatch):
    from rpc_common.errors import OfflineError

    monkeypatch.setattr(playback, "RETRY_INITIAL_DELAY", 0.01)
    monkeypatch.setattr(playback, "RETRY_MAX_DELAY", 0.01)
    calls = {"n": 0}

    def fake_extract(vid):
        calls["n"] += 1
        raise yt_dlp.utils.DownloadError(
            "ERROR: [youtube] abc: Unable to download API page: "
            "<urlopen error [Errno -3] Temporary failure in name resolution>"
        )

    monkeypatch.setattr(playback, "_extract_info", fake_extract)
    with pytest.raises(OfflineError):
        await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert calls["n"] == playback.OFFLINE_ATTEMPTS


def _expiring_url(seconds_left: float, path="u") -> str:
    return f"https://rr1.googlevideo.com/{path}?expire={int(time.time() + seconds_left)}&ip=1.2.3.4"


@pytest.mark.asyncio
async def test_a_stream_is_reused_until_near_its_expiry(monkeypatch):
    calls = []
    url = _expiring_url(6 * 3600)
    monkeypatch.setattr(
        playback, "_extract_info", lambda vid: calls.append(vid) or {"formats": [_format(abr=128, url=url)]}
    )
    first = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    again = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert again.url == first.url == url
    assert calls == ["abc"]
    await playback.resolve_stream_with_retry("abc", asyncio.Event(), "low")
    assert calls == ["abc", "abc"]  # another quality is another stream


@pytest.mark.asyncio
async def test_a_stream_near_its_expiry_or_without_one_is_not_kept(monkeypatch):
    calls = []
    urls = iter([_expiring_url(playback.STREAM_CACHE_MARGIN - 60), "https://no-expiry", "https://no-expiry"])
    monkeypatch.setattr(
        playback, "_extract_info", lambda vid: calls.append(vid) or {"formats": [_format(abr=128, url=next(urls))]}
    )
    for _ in range(3):
        await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert len(calls) == 3


@pytest.mark.asyncio
async def test_a_kept_stream_the_server_refuses_is_asked_for_anew(monkeypatch):
    # Bound to the address it was asked from: a new proxy refuses it.
    urls = iter([_expiring_url(3600, "old"), _expiring_url(3600, "new")])
    monkeypatch.setattr(playback, "_extract_info", lambda vid: {"formats": [_format(abr=128, url=next(urls))]})
    await playback.resolve_stream_with_retry("abc", asyncio.Event())
    monkeypatch.setattr(playback, "_stream_accepted", lambda url, headers, size=None: "old" not in url)
    stream = await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert "new" in stream.url


@pytest.mark.asyncio
async def test_a_dropped_session_forgets_its_streams(monkeypatch):
    calls = []
    monkeypatch.setattr(
        playback, "_extract_info",
        lambda vid: calls.append(vid) or {"formats": [_format(abr=128, url=_expiring_url(3600))]},
    )
    await playback.resolve_stream_with_retry("abc", asyncio.Event())
    playback._drop_session()
    await playback.resolve_stream_with_retry("abc", asyncio.Event())
    assert len(calls) == 2


def test_only_the_most_recent_streams_are_kept(monkeypatch):
    monkeypatch.setattr(playback, "STREAM_CACHE_SIZE", 2)
    for vid in "abc":
        playback._remember_stream((vid,), playback.StreamDescriptor(kind="url", url=_expiring_url(3600), mimeType="audio/webm"))
    assert list(playback._streams) == [("b",), ("c",)]
