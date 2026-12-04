"""playback.play stream resolution: yt-dlp lists the audio-only formats
of a YouTube videoId, quality.pick() chooses one -> StreamDescriptor, delivered via
track/streamReady. No ytmusicapi client involved here at all — a public
video id is resolvable without an authenticated session, so playback.play
works even in a logged-out session for a track id obtained elsewhere.
Streams are asked for as a guest, unless the user turned on
config.STREAM_WITH_ACCOUNT: then the signed-in session's cookies go along.

Retry/backoff loop structurally mirrors cloudmus_backend_yandex/playback.py's
resolve_stream_with_retry, but with a smaller attempt budget and a fail-fast
branch: yt-dlp extraction is a slower per-attempt operation (~1-3s, an HTTP
round trip plus parsing YouTube's player response) than yandex's near-instant
API call, and a "video pulled/private/geo-blocked" failure is not transient,
so retrying it is pure wasted latency against the front's ~10s playback.play
timeout (docs/protocol.md §11.1).
"""
from __future__ import annotations

import asyncio
import http.cookiejar
import json
import logging
import os
import shutil
import sysconfig
import threading
import time
import urllib.parse
from collections import OrderedDict
from pathlib import Path

import requests
import yt_dlp
from yt_dlp.cookies import YoutubeDLCookieJar
from yt_dlp.extractor.youtube.jsc._builtin.ejs import EJSBaseJCP

from rpc_common.errors import OfflineError
from rpc_common.generated.models import StreamDescriptor
from rpc_common.platform_paths import cache_home

from . import config, quality
from .i18n import tr

logger = logging.getLogger(__name__)

RETRY_INITIAL_DELAY = 1.0
RETRY_MAX_DELAY = 4.0
MAX_ATTEMPTS = 3
# With the network down every attempt fails the same way, so one more try
# (a blip) is all it gets before the track is reported as offline.
OFFLINE_ATTEMPTS = 2
# "Unavailable" is answered for tracks that play later: asked this many
# times, each on a fresh session, before it counts.
UNAVAILABLE_ANSWERS = 2
# A YoutubeDL session YouTube has flagged keeps getting URLs that
# googlevideo answers with 403, until the process restarts. The stream
# check catches that and starts a new session; this is only the backstop,
# long, since every new session is also a new visitor to YouTube.
YDL_MAX_AGE = 6 * 3600
VALIDATE_TIMEOUT = 5.0
# A flagged session's URLs serve the first ~1 MiB and answer 403 to any
# byte past it, so the check has to ask for one that lies beyond. Used
# when the format's size is unknown; a stream shorter than this answers
# 416, which is not a refusal.
VALIDATE_OFFSET = 2 * 1024 * 1024
# googlevideo holds each connection to about playback pace; a few ranges
# fetched at once get a track down that much sooner.
STREAM_CONNECTIONS = 4
# A stream URL stays good for hours (its `expire`), and every new one costs
# YouTube's player API requests, which is what its bot check counts on a
# connection. Replays, retries and downloads take the stream already had,
# until this long before it expires.
STREAM_CACHE_MARGIN = 10 * 60
STREAM_CACHE_SIZE = 50

_YDL_OPTS = {
    "format": "bestaudio/best",
    "noplaylist": True,
    "quiet": True,
    "no_warnings": True,
    "skip_download": True,
}
# The guest's formats come in the player response; the HLS manifest yt-dlp
# fetches on top of it is one more request a track that adds nothing.
_GUEST_EXTRACTOR_ARGS = {"youtube": {"skip": ["hls"]}}

# The JavaScript engine yt-dlp solves YouTube's challenges with: QuickJS-ng,
# which the packages carry (the Android one names it in this variable). A guest
# gets it only when a stream can't be had without: with it yt-dlp asks one
# more client and runs the engine for every track, seconds each, against the
# few a track has to start in. As the account it's needed from the start.
JS_RUNTIME_ENV = "CLOUDMUS_JS_RUNTIME"

# Solving starts by taking YouTube's player script apart, seconds of QuickJS
# for every track. yt-dlp can keep the result, a few MB per player version,
# but leaves that off because it never deletes any — _prune_cache() does.
EJSBaseJCP._ENABLE_PREPROCESSED_PLAYER_CACHE = True
CACHE_ROOT = cache_home() / "cloudmus" / "yt-dlp"
# The guest's cookies (VISITOR_INFO1_LIVE and kin): one returning visitor
# across sessions and restarts, rather than a new one each time, which no
# browser looks like. Session cookies are left out, as a browser would.
GUEST_COOKIES_NAME = "guest-cookies.txt"
# YouTube hands out more than one player version at a time.
CACHED_PLAYERS = 4

# As the account, one client does: yt-dlp's own list for a signed-in session
# makes four requests a track. It is the fallback when this one gives no audio.
ACCOUNT_CLIENT = "tv_samsung"
_NO_FORMATS_SIGNATURES = ("requested format is not available", "no video formats found", "drm protected")

_MIME_TYPES = {"m4a": "audio/mp4", "webm": "audio/webm", "opus": "audio/opus"}

def _codec_name(acodec: str | None) -> str | None:
    """yt-dlp's codec string ("opus", "mp4a.40.2") as the short name the
    protocol's StreamDescriptor.codec uses."""
    if not acodec or acodec == "none":
        return None
    return "aac" if acodec.startswith("mp4a") else acodec.split(".")[0]


# Match the age restriction specifically. YouTube's bot check also starts
# with "sign in to confirm" and can affect every track on a connection.
_NON_TRANSIENT_SIGNATURES = (
    "video unavailable",
    "this video is not available",
    "private video",
    "copyright",
    "sign in to confirm your age",
    "not available in your country",
    "members-only",
)
# yt-dlp reports a dead network as a DownloadError wrapping the transport's
# own text; the signatures are what it (and the OS) say for it.
_OFFLINE_SIGNATURES = (
    "temporary failure in name resolution",
    "name or service not known",
    "failed to resolve",
    "getaddrinfo failed",
    "network is unreachable",
    "no route to host",
    "connection refused",
    "connection reset",
    "connection aborted",
    "timed out",
)


# One YoutubeDL at a time: a fresh one per track threw away its open
# connections and in-memory caches (player JS, client config), so every
# resolve paid the full connection setup again. YoutubeDL isn't
# thread-safe, and the current and the next track may resolve at once —
# hence the lock. It is dropped when it fails or turns out to hand out
# URLs googlevideo refuses, and after YDL_MAX_AGE (see above).
_ydl: yt_dlp.YoutubeDL | None = None
_ydl_created = 0.0
_ydl_account: int | None = None  # _account_stamp() the session was made with
_engine_ydl: yt_dlp.YoutubeDL | None = None  # the guest's, with the engine
# Tracks whose URL from the engine-less session was refused: the engine's
# client is asked first for them.
_ask_engine_first: set[str] = set()
_ydl_lock = threading.Lock()
# (video id, quality, _account_stamp()) -> (stream, monotonic time it stops being handed out)
_streams: OrderedDict[tuple, tuple[StreamDescriptor, float]] = OrderedDict()
_streams_lock = threading.Lock()


class StreamRejected(Exception):
    """googlevideo answered 403 to the URL yt-dlp just produced."""


class BotCheckRequired(Exception):
    """YouTube requested human verification on the current connection."""


def _guest_cookies_file() -> Path:
    return CACHE_ROOT / GUEST_COOKIES_NAME


def _load_identity(ydl: yt_dlp.YoutubeDL) -> None:
    jar = YoutubeDLCookieJar()
    try:
        jar.load(str(_guest_cookies_file()), ignore_discard=False, ignore_expires=False)
    except FileNotFoundError:
        logger.info("YouTube guest: a new visitor")
        return
    except (OSError, http.cookiejar.LoadError) as e:
        logger.info("YouTube guest: saved cookies unreadable, a new visitor: %s", e)
        return
    for cookie in jar:
        ydl.cookiejar.set_cookie(cookie)


def _save_identity(ydl: yt_dlp.YoutubeDL) -> None:
    path = _guest_cookies_file()
    jar = YoutubeDLCookieJar()
    for cookie in ydl.cookiejar:
        if cookie.domain.lstrip(".").endswith("youtube.com"):
            jar.set_cookie(cookie)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        jar.save(str(path), ignore_discard=False, ignore_expires=False)
    except OSError as e:
        logger.debug("saving the guest's cookies failed: %s", e)


def _new_identity(reason: str) -> None:
    """When it is the visitor YouTube has something against: the next
    session is someone else."""
    global _ydl, _engine_ydl
    logger.info("YouTube guest: a new visitor (%s)", reason)
    with _ydl_lock:
        # Its sessions go too, before they save the old visitor again.
        _ydl = None
        _engine_ydl = None
        _guest_cookies_file().unlink(missing_ok=True)


def _drop_session() -> None:
    global _ydl, _engine_ydl
    with _ydl_lock:
        _ydl = None
        _engine_ydl = None
    with _streams_lock:
        _streams.clear()


def _cached_stream(key: tuple) -> StreamDescriptor | None:
    with _streams_lock:
        entry = _streams.get(key)
        if entry is None:
            return None
        stream, until = entry
        if time.monotonic() >= until:
            del _streams[key]
            return None
        _streams.move_to_end(key)
        return stream


def _forget_stream(key: tuple) -> None:
    with _streams_lock:
        _streams.pop(key, None)


def _remember_stream(key: tuple, stream: StreamDescriptor) -> None:
    """Kept only when the URL says when it expires."""
    expire = urllib.parse.parse_qs(urllib.parse.urlparse(stream.url).query).get("expire")
    try:
        left = int(expire[0]) - time.time() - STREAM_CACHE_MARGIN if expire else 0
    except ValueError:
        return
    if left <= 0:
        return
    with _streams_lock:
        _streams[key] = (stream, time.monotonic() + left)
        _streams.move_to_end(key)
        while len(_streams) > STREAM_CACHE_SIZE:
            _streams.popitem(last=False)


def _bundled_js_runtime() -> str | None:
    """QuickJS beside the packaged interpreter's own scripts."""
    suffix = sysconfig.get_config_var("EXE") or ""
    path = os.path.join(sysconfig.get_path("scripts"), "qjs" + suffix)
    return path if os.path.isfile(path) else None


def _js_runtimes() -> dict:
    """The packaged engine where there is one; else, from a checkout or a
    system install, whichever yt-dlp finds."""
    path = os.environ.get(JS_RUNTIME_ENV) or _bundled_js_runtime()
    if path:
        return {"quickjs": {"path": path}}
    return {"deno": {}, "node": {}, "quickjs": {}}


def _cache_dir() -> Path:
    # By version: what one yt-dlp prepared isn't meant for another.
    return CACHE_ROOT / yt_dlp.version.__version__


def _prune_cache() -> None:
    """Drops other versions' caches, and all but the newest players'."""
    try:
        current = _cache_dir()
        for other in CACHE_ROOT.glob("*"):
            if other != current and other.is_dir():
                shutil.rmtree(other, ignore_errors=True)
        players = sorted(
            (current / "challenge-solver").glob("player*"), key=lambda p: p.stat().st_mtime, reverse=True
        )
        for old in players[CACHED_PLAYERS:]:
            old.unlink(missing_ok=True)
    except OSError as e:
        logger.debug("pruning the yt-dlp cache failed: %s", e)


def _account_stamp() -> int | None:
    """When the signed-in session was saved, if streams are to be asked for
    as that account; None: as a guest. Another value means another session."""
    if not config.settings_store().get(config.STREAM_WITH_ACCOUNT):
        return None
    try:
        return config.BROWSER_HEADERS_FILE.stat().st_mtime_ns
    except FileNotFoundError:
        return None


def _account_cookies() -> list[http.cookiejar.Cookie]:
    """The saved request headers' cookies, for yt-dlp's jar. Held in memory
    only: no second file with the session in it."""
    headers = json.loads(config.BROWSER_HEADERS_FILE.read_text(encoding="utf-8"))
    header = next((value for name, value in headers.items() if name.lower() == "cookie"), "")
    expires = int(time.time()) + 30 * 24 * 3600
    cookies = []
    for part in header.split(";"):
        name, separator, value = part.strip().partition("=")
        if separator and name:
            cookies.append(http.cookiejar.Cookie(
                version=0, name=name, value=value, port=None, port_specified=False,
                domain=".youtube.com", domain_specified=True, domain_initial_dot=True,
                path="/", path_specified=True, secure=True, expires=expires, discard=False,
                comment=None, comment_url=None, rest={},
            ))
    return cookies


def _new_session(account: bool, client: str | None = None, engine: bool = True) -> yt_dlp.YoutubeDL:
    _prune_cache()
    options = {
        **_YDL_OPTS,
        # None at all, not even yt-dlp's own default (deno).
        "js_runtimes": _js_runtimes() if engine else {},
        "cachedir": str(_cache_dir()),
    }
    if client:
        options["extractor_args"] = {"youtube": {"player_client": [client]}}
    elif not account and not engine:
        options["extractor_args"] = _GUEST_EXTRACTOR_ARGS
    ydl = yt_dlp.YoutubeDL(options)
    if account:
        for cookie in _account_cookies():
            ydl.cookiejar.set_cookie(cookie)
    else:
        _load_identity(ydl)
    return ydl


def _audio_only(info: dict) -> list[dict]:
    return [
        f for f in info.get("formats") or []
        if f.get("acodec") not in (None, "none") and f.get("vcodec") in (None, "none")
    ]


def _extract_as_account(ydl: yt_dlp.YoutubeDL, video_id: str) -> dict:
    # www, not music: the latter adds one more client's request.
    url = f"https://www.youtube.com/watch?v={video_id}"
    try:
        info = ydl.extract_info(url, download=False)
        if _audio_only(info):
            return info
    except yt_dlp.utils.DownloadError as e:
        if not any(signature in str(e).lower() for signature in _NO_FORMATS_SIGNATURES):
            raise
    # The one client gave no audio: all of yt-dlp's, for this track.
    return _new_session(account=True).extract_info(url, download=False)


def _try_with_engine(url: str) -> dict | None:
    """The guest's second way to a stream; None if it gave no audio either."""
    global _engine_ydl
    if _engine_ydl is None:
        _engine_ydl = _new_session(account=False)
    try:
        info = _engine_ydl.extract_info(url, download=False)
    except yt_dlp.utils.DownloadError as e:
        # The first way's own answer is the one reported.
        logger.info("no stream with the JavaScript engine either: %s", e)
        _engine_ydl = None
        return None
    return info if _audio_only(info) else None


def _extract_as_guest(ydl: yt_dlp.YoutubeDL, video_id: str) -> dict:
    url = f"https://music.youtube.com/watch?v={video_id}"
    engine_first = video_id in _ask_engine_first
    _ask_engine_first.discard(video_id)
    if engine_first and (info := _try_with_engine(url)):
        return info
    failure = None
    try:
        info = ydl.extract_info(url, download=False)
        if _audio_only(info):
            return info
    except yt_dlp.utils.DownloadError as e:
        # A refused or unreachable connection is no different with the engine,
        # and asking again only adds to what YouTube is counting.
        if _is_bot_check(e) or _is_offline(e):
            raise
        failure = e
    if not engine_first and (other := _try_with_engine(url)):
        return other
    if failure:
        raise failure
    return info


def _extract_info(video_id: str) -> dict:
    """Sole yt_dlp seam, kept as its own function so tests can monkeypatch it
    without touching the network."""
    global _ydl, _ydl_created, _ydl_account, _engine_ydl
    with _ydl_lock:
        stamp = _account_stamp()
        if _ydl is None or stamp != _ydl_account or time.monotonic() - _ydl_created > YDL_MAX_AGE:
            if _ydl is not None:
                logger.info(
                    "YouTube: a new session (%s)",
                    "sign-in setting changed" if stamp != _ydl_account else "session too old",
                )
            account = stamp is not None
            _ydl = _new_session(account, ACCOUNT_CLIENT if account else None, engine=account)
            _engine_ydl = None
            _ydl_account = stamp
            _ydl_created = time.monotonic()
        try:
            if stamp is not None:
                return _extract_as_account(_ydl, video_id)
            info = _extract_as_guest(_ydl, video_id)
            # What YouTube set on this visit, from whichever session made it.
            for ydl in (_ydl, _engine_ydl):
                if ydl is not None:
                    _save_identity(ydl)
            return info
        except Exception:
            _ydl = None
            _engine_ydl = None
            raise


def _probe_range(size: int | None) -> str:
    """One byte to ask for: the stream's last when its size is known (a
    flagged session's URL refuses it in any stream longer than ~1 MiB),
    else the one at VALIDATE_OFFSET."""
    offset = size - 1 if size and size > 0 else VALIDATE_OFFSET
    return f"bytes={offset}-{offset}"


def _stream_accepted(url: str, headers: dict | None, size: int | None = None) -> bool:
    """False only when the server says 403. Any other outcome (a network
    hiccup, a 5xx) is not proof the URL is bad, and must not block playback.
    Own seam so tests don't touch the network. requests takes the proxy
    from the environment, the same one the front's relay uses."""
    try:
        with requests.get(
            url,
            headers={**(headers or {}), "Range": _probe_range(size)},
            stream=True,
            timeout=VALIDATE_TIMEOUT,
        ) as response:
            return response.status_code != 403
    except requests.RequestException:
        return True


def _resolve_stream_sync(video_id: str, quality_level: str) -> StreamDescriptor:
    key = (video_id, quality_level, _account_stamp())
    if (cached := _cached_stream(key)) is not None:
        # Checked again: the URL is bound to the address it was asked from,
        # and the proxy may have changed since. googlevideo, not the API.
        if _stream_accepted(cached.url, cached.headers):
            return cached
        _forget_stream(key)
    info = _extract_info(video_id)
    audio_formats = _audio_only(info)
    if not audio_formats:
        raise LookupError(f"no audio-only formats for {video_id}")
    best = quality.pick(audio_formats, quality_level)
    mime = _MIME_TYPES.get(best.get("ext"), "audio/mp4")
    headers = best.get("http_headers") or info.get("http_headers") or None
    if not _stream_accepted(best["url"], headers, best.get("filesize")):
        _ask_engine_first.add(video_id)
        _new_identity("stream refused with 403")
        _drop_session()
        raise StreamRejected(f"googlevideo refused the stream URL for {video_id} (403)")
    bitrate = round(best.get("abr") or best.get("tbr") or 0)
    stream = StreamDescriptor(
        kind="url",
        url=best["url"],
        mimeType=mime,
        headers=headers,
        codec=_codec_name(best.get("acodec")),
        bitrateKbps=bitrate or None,
        maxConnections=STREAM_CONNECTIONS,
    )
    _remember_stream(key, stream)
    return stream


def _is_non_transient(exc: Exception) -> bool:
    message = str(exc).lower()
    return any(sig in message for sig in _NON_TRANSIENT_SIGNATURES)


def _is_bot_check(exc: Exception) -> bool:
    message = str(exc).lower()
    return "sign in to confirm" in message and "not a bot" in message


def _is_offline(exc: Exception) -> bool:
    """True for a failure of the transport itself, not of the service's
    answer: yt-dlp's TransportError, or the OS's network errors, anywhere
    in the chain, or their well-known text."""
    seen: set[int] = set()
    cur: BaseException | None = exc
    while cur is not None and id(cur) not in seen:
        seen.add(id(cur))
        if isinstance(cur, (yt_dlp.networking.exceptions.TransportError, requests.ConnectionError, OSError)):
            return True
        inner = getattr(cur, "exc_info", None)
        cur = cur.__cause__ or cur.__context__ or (inner[1] if inner else None)
    message = str(exc).lower()
    return any(sig in message for sig in _OFFLINE_SIGNATURES)


async def resolve_stream_with_retry(
    video_id: str, cancel_event: asyncio.Event, quality_level: str = quality.BEST
) -> StreamDescriptor:
    delay = RETRY_INITIAL_DELAY
    last_exc: Exception | None = None
    offline_failures = 0
    unavailable_answers = 0
    for attempt in range(1, MAX_ATTEMPTS + 1):
        if cancel_event.is_set():
            raise asyncio.CancelledError
        try:
            return await asyncio.to_thread(_resolve_stream_sync, video_id, quality_level)
        except LookupError:
            raise
        except Exception as e:
            last_exc = e
            if isinstance(e, yt_dlp.utils.DownloadError) and _is_bot_check(e):
                # About the connection, not the track: asking again only adds
                # to what YouTube is counting.
                _new_identity("bot check")
                _drop_session()
                raise BotCheckRequired(tr(
                    "YouTube wants to verify that you're human. "
                    "Change the connection in the YouTube Music source settings and try again."
                )) from e
            if isinstance(e, yt_dlp.utils.DownloadError) and _is_non_transient(e):
                # YouTube answers "unavailable" to a track that plays fine
                # a while later (a flagged session or exit address, a
                # moment's region check): once more, with a fresh session,
                # before it is called unplayable.
                unavailable_answers += 1
                if unavailable_answers >= UNAVAILABLE_ANSWERS:
                    raise LookupError(f"video unavailable: {video_id}") from e
                _new_identity("track answered unavailable")
                _drop_session()
                try:
                    await asyncio.wait_for(cancel_event.wait(), timeout=RETRY_INITIAL_DELAY)
                    raise asyncio.CancelledError
                except asyncio.TimeoutError:
                    continue
            if not isinstance(e, StreamRejected) and _is_offline(e):
                offline_failures += 1
                if offline_failures >= OFFLINE_ATTEMPTS:
                    raise OfflineError(str(e)) from e
            if attempt == MAX_ATTEMPTS:
                break
            try:
                await asyncio.wait_for(cancel_event.wait(), timeout=delay)
                raise asyncio.CancelledError  # cancel_event was set during the backoff wait
            except asyncio.TimeoutError:
                pass
            delay = min(delay * 2, RETRY_MAX_DELAY)
    raise RuntimeError(f"failed after {MAX_ATTEMPTS} attempts: {last_exc}")
