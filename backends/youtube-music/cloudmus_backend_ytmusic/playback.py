"""Resolve a YouTube video ID to a StreamDescriptor with yt-dlp.

The usual selection is audio-only, with quality.pick() applying the quality
setting. A small progressive stream can stand in after a bot check or when
the CDN refuses the audio stream. Streams are asked for as a guest unless
config.STREAM_WITH_ACCOUNT is on and a signed-in session is available.
Fresh URLs that get HTTP 403 can be retried until yt-dlp's availability time.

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
import tempfile
import threading
import time
import urllib.parse
from collections import OrderedDict
from copy import copy
from dataclasses import dataclass
from enum import Enum, auto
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
# yt-dlp's diagnostics can contain complete URLs. Its exceptions still carry
# the messages used to classify playback failures.
_ydl_logger = logging.Logger(__name__ + ".yt_dlp")
_ydl_logger.disabled = True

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
MAX_AVAILABILITY_WAIT = 30.0
AVAILABILITY_RECHECK_INTERVAL = 1.0
AVAILABILITY_CANCEL_INTERVAL = 0.05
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
BOT_CHECK_PAUSE = 30 * 60

_YDL_OPTS = {
    "format": "bestaudio/best",
    "noplaylist": True,
    "quiet": True,
    "no_warnings": True,
    "skip_download": True,
    "logger": _ydl_logger,
}
# The guest's formats come in the player response; the HLS manifest yt-dlp
# fetches on top of it is one more request a track that adds nothing.
_GUEST_EXTRACTOR_ARGS = {"youtube": {"skip": ["hls"]}}

# The JavaScript engine yt-dlp solves YouTube's challenges with: QuickJS-ng,
# which the packages carry (the Android one names it in this variable).
# The ordinary guest starts without it to keep startup quick. Account and
# progressive fallback requests use it from the start.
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
PROGRESSIVE_CLIENTS = ("web_music", "web_embedded")
_NO_FORMATS_SIGNATURES = ("requested format is not available", "no video formats found", "drm protected")

_MIME_TYPES = {"m4a": "audio/mp4", "webm": "audio/webm", "opus": "audio/opus"}
_VIDEO_MIME_TYPES = {"mp4": "video/mp4", "webm": "video/webm"}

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


# One thread uses the YoutubeDL sessions at a time. A fresh one per track threw
# away its open connections and in-memory caches (player JS, client config), so every
# resolve paid the full connection setup again. YoutubeDL isn't
# thread-safe, and the current and the next track may resolve at once —
# hence the lock. It is dropped when it fails or turns out to hand out
# URLs googlevideo refuses, and after YDL_MAX_AGE (see above).
_ydl: yt_dlp.YoutubeDL | None = None
_ydl_created = 0.0
_ydl_account: int | None = None  # _account_stamp() the session was made with
_engine_ydl: yt_dlp.YoutubeDL | None = None  # the guest's, with the engine
_progressive_ydls: dict[str, yt_dlp.YoutubeDL] = {}
# Tracks whose URL from the engine-less session was refused: the engine's
# client is asked first for them.
_ask_engine_first: set[str] = set()
_ydl_lock = threading.Lock()
# (video id, quality, _account_stamp()) -> (stream, monotonic time it stops being handed out)
_streams: OrderedDict[tuple, tuple[StreamDescriptor, float]] = OrderedDict()
_streams_lock = threading.Lock()


class GuestVisitor(Enum):
    SAVED = auto()
    FRESH = auto()


@dataclass
class GuestState:
    visitor: GuestVisitor = GuestVisitor.SAVED
    bot_check_until: float = 0.0


_guest = GuestState()


class StreamRejected(Exception):
    """googlevideo answered 403 to the URL yt-dlp just produced."""


class BotCheckRequired(Exception):
    """YouTube requested human verification on the current connection."""


def _guest_cookies_file() -> Path:
    return CACHE_ROOT / GUEST_COOKIES_NAME


def _load_identity(ydl: yt_dlp.YoutubeDL) -> None:
    # yt-dlp's loader can print the raw contents of a malformed cookie line.
    jar = http.cookiejar.MozillaCookieJar()
    try:
        jar.load(str(_guest_cookies_file()), ignore_discard=False, ignore_expires=False)
    except FileNotFoundError:
        logger.info("YouTube guest: a new visitor")
        return
    except (OSError, UnicodeError):
        logger.info("YouTube guest: saved cookies unreadable, a new visitor")
        return
    for cookie in jar:
        ydl.cookiejar.set_cookie(cookie)


def _snapshot_identity(ydl: yt_dlp.YoutubeDL) -> YoutubeDLCookieJar:
    jar = YoutubeDLCookieJar()
    for cookie in ydl.cookiejar:
        if not cookie.discard and cookie.domain.lstrip(".").endswith("youtube.com"):
            jar.set_cookie(copy(cookie))
    return jar


def _save_identity(jar: YoutubeDLCookieJar) -> None:
    path = _guest_cookies_file()
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        # Keep the proven visitor if writing the replacement fails partway.
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as file:
            temp_path = Path(file.name)
        try:
            jar.save(str(temp_path), ignore_discard=False, ignore_expires=False)
            temp_path.replace(path)
        finally:
            temp_path.unlink(missing_ok=True)
    except OSError as e:
        logger.debug("saving the guest's cookies failed: %s", e)


def _guest_failed(reason: str, *, try_fresh: bool = False) -> None:
    if _guest.visitor is GuestVisitor.FRESH:
        _guest.visitor = GuestVisitor.SAVED
        logger.info("YouTube guest: returning to the saved visitor (%s)", reason)
    elif try_fresh:
        _guest.visitor = GuestVisitor.FRESH
        logger.info("YouTube guest: trying a new visitor (%s)", reason)


def _drop_session(stamp: int | None, *, clear_streams: bool = True) -> None:
    global _ydl, _engine_ydl
    _ydl = None
    _engine_ydl = None
    if clear_streams:
        with _streams_lock:
            for key in list(_streams):
                if key[2] == stamp:
                    del _streams[key]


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


def _forget_stream(key: tuple, stream: StreamDescriptor) -> None:
    with _streams_lock:
        entry = _streams.get(key)
        if entry is not None and entry[0] is stream:
            del _streams[key]


def _remember_stream(key: tuple, stream: StreamDescriptor, *, fallback_until: float | None = None) -> None:
    """Kept only when the URL says when it expires."""
    expire = urllib.parse.parse_qs(urllib.parse.urlparse(stream.url).query).get("expire")
    try:
        left = int(expire[0]) - time.time() - STREAM_CACHE_MARGIN if expire else 0
    except ValueError:
        return
    if left <= 0:
        return
    now = time.monotonic()
    until = now + left
    if fallback_until is not None:
        until = min(until, fallback_until)
        if until <= now:
            return
    with _streams_lock:
        _streams[key] = (stream, until)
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


def _new_session(
    account: bool, client: str | None = None, engine: bool = True, *,
    progressive: bool = False, guest_jar: YoutubeDLCookieJar | None = None,
) -> yt_dlp.YoutubeDL:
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
    if progressive:
        options["format"] = "best"
        options["extractor_args"]["youtube"]["skip"] = ["hls", "dash"]
    ydl = yt_dlp.YoutubeDL(options)
    if account:
        for cookie in _account_cookies():
            ydl.cookiejar.set_cookie(cookie)
    elif guest_jar is not None:
        # Both ordinary clients belong to the same visitor.
        ydl.cookiejar = guest_jar
    elif not progressive and _guest.visitor is GuestVisitor.SAVED:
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


def _try_with_engine(url: str, guest_jar: YoutubeDLCookieJar) -> tuple[dict, yt_dlp.YoutubeDL]:
    global _engine_ydl
    if _engine_ydl is None:
        _engine_ydl = _new_session(account=False, guest_jar=guest_jar)
    try:
        info = _engine_ydl.extract_info(url, download=False)
    except yt_dlp.utils.DownloadError:
        _engine_ydl = None
        raise
    return info, _engine_ydl


def _extract_as_guest(ydl: yt_dlp.YoutubeDL, video_id: str) -> tuple[dict, yt_dlp.YoutubeDL]:
    url = f"https://music.youtube.com/watch?v={video_id}"
    engine_first = video_id in _ask_engine_first
    _ask_engine_first.discard(video_id)
    if engine_first:
        try:
            info, engine = _try_with_engine(url, ydl.cookiejar)
            if _audio_only(info):
                return info, engine
        except yt_dlp.utils.DownloadError as e:
            if _is_bot_check(e) or _is_offline(e):
                raise
    failure = None
    try:
        info = ydl.extract_info(url, download=False)
        if _audio_only(info):
            return info, ydl
    except yt_dlp.utils.DownloadError as e:
        # A refused or unreachable connection is no different with the engine,
        # and asking again only adds to what YouTube is counting.
        if _is_bot_check(e) or _is_offline(e):
            raise
        failure = e
    if not engine_first:
        try:
            other, engine = _try_with_engine(url, ydl.cookiejar)
            if _audio_only(other):
                return other, engine
        except yt_dlp.utils.DownloadError as e:
            if failure is None and (_is_bot_check(e) or _is_offline(e)):
                raise
    if failure:
        raise failure
    return info, ydl


def _extract_info(video_id: str, stamp: int | None) -> tuple[dict, yt_dlp.YoutubeDL | None]:
    """Extract under the session lock, returning the guest session that produced the formats."""
    global _ydl, _ydl_created, _ydl_account, _engine_ydl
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
    if stamp is not None:
        return _extract_as_account(_ydl, video_id), None
    return _extract_as_guest(_ydl, video_id)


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


def _check_cancelled(cancel_event: asyncio.Event) -> None:
    if cancel_event.is_set():
        raise asyncio.CancelledError


def _wait_for_availability(probe, available_at: float | None, cancel_event: asyncio.Event) -> bool:
    if available_at is None:
        return False
    left = available_at - time.time()
    if not left > 0:
        return False

    start = time.monotonic()
    deadline = start + MAX_AVAILABILITY_WAIT
    logger.info("YouTube: waiting for stream availability (%.1f s until available_at)", left)
    try:
        while (left := min(deadline - time.monotonic(), available_at + 1 - time.time())) > 0:
            next_check = time.monotonic() + min(left, AVAILABILITY_RECHECK_INTERVAL)
            while (sleep_for := next_check - time.monotonic()) > 0:
                _check_cancelled(cancel_event)
                time.sleep(min(sleep_for, AVAILABILITY_CANCEL_INTERVAL))
            if probe():
                return True
        return False
    finally:
        logger.info("YouTube: stream availability wait finished after %.1f s", time.monotonic() - start)


def _checked_stream(
    info: dict, fmt: dict, mime: str, bitrate: float, cancel_event: asyncio.Event
) -> StreamDescriptor | None:
    headers = fmt.get("http_headers") or info.get("http_headers") or None

    def probe():
        _check_cancelled(cancel_event)
        accepted = _stream_accepted(fmt["url"], headers, fmt.get("filesize"))
        _check_cancelled(cancel_event)
        return accepted

    if not probe() and not _wait_for_availability(probe, fmt.get("available_at"), cancel_event):
        return None
    return StreamDescriptor(
        kind="url",
        url=fmt["url"],
        mimeType=mime,
        headers=headers,
        codec=_codec_name(fmt.get("acodec")),
        bitrateKbps=round(bitrate) or None,
        maxConnections=STREAM_CONNECTIONS,
    )


def _progressive_stream(info: dict, cancel_event: asyncio.Event) -> StreamDescriptor | None:
    formats = []
    for fmt in info.get("formats") or []:
        if fmt.get("acodec") in (None, "none") or fmt.get("vcodec") in (None, "none"):
            continue
        try:
            url = urllib.parse.urlsplit(fmt.get("url") or "")
        except ValueError:
            continue
        if url.scheme != "https" or not url.netloc or fmt.get("protocol", "https") != "https":
            continue
        if fmt.get("manifest_url") or fmt.get("fragments") or url.path.lower().endswith((".mpd", ".m3u8")):
            continue
        if fmt.get("ext") in _VIDEO_MIME_TYPES and not fmt.get("has_drm"):
            formats.append(fmt)
    if not formats:
        return None
    unknown = float("inf")
    smallest = min(formats, key=lambda f: (
        f.get("filesize") or f.get("filesize_approx") or unknown,
        f.get("tbr") or unknown,
        f.get("height") or unknown,
        f.get("width") or unknown,
    ))
    return _checked_stream(
        info, smallest, _VIDEO_MIME_TYPES[smallest["ext"]], smallest.get("abr") or 0, cancel_event
    )


def _progressive_fallback(
    key: tuple, cancel_event: asyncio.Event, *, pause_until: float | None = None
) -> StreamDescriptor | None:
    video_id = key[0]
    for client in PROGRESSIVE_CLIENTS:
        ydl = None
        offline = False
        try:
            with _ydl_lock:
                _check_cancelled(cancel_event)
                ydl = _progressive_ydls.get(client)
                if ydl is None:
                    ydl = _progressive_ydls[client] = _new_session(False, client, progressive=True)
                _check_cancelled(cancel_event)
                try:
                    info = ydl.extract_info(f"https://www.youtube.com/watch?v={video_id}", download=False)
                except Exception:
                    del _progressive_ydls[client]
                    raise
            if stream := _progressive_stream(info, cancel_event):
                logger.info("YouTube: progressive stream from %s", client)
                until = pause_until if pause_until is not None else time.monotonic() + BOT_CHECK_PAUSE
                _remember_stream(key, stream, fallback_until=until)
                return stream
        except Exception as e:
            logger.info("YouTube: progressive stream extraction failed with %s (%s)", client, type(e).__name__)
            offline = _is_offline(e)
        else:
            logger.info("YouTube: no accepted progressive stream from %s", client)
        with _ydl_lock:
            if ydl is not None and _progressive_ydls.get(client) is ydl:
                del _progressive_ydls[client]
        if offline:
            break
    _check_cancelled(cancel_event)
    return None


def _bot_check_error() -> BotCheckRequired:
    return BotCheckRequired(tr(
        "YouTube wants to verify that you're human. "
        "Change the connection in the YouTube Music source settings and try again."
    ))


def _resolve_stream_sync(
    video_id: str, quality_level: str, stamp: int | None, cancel_event: asyncio.Event, last_rejection: bool
) -> StreamDescriptor:
    key = (video_id, quality_level, stamp)
    _check_cancelled(cancel_event)
    if (cached := _cached_stream(key)) is not None:
        # The URL is bound to the address it was asked from. Check it
        # with googlevideo before asking YouTube for another one.
        accepted = _stream_accepted(cached.url, cached.headers)
        _check_cancelled(cancel_event)
        if accepted:
            logger.info("YouTube: cached stream")
            return cached
        _forget_stream(key, cached)

    guest = stamp is None
    bot_cause = None
    with _ydl_lock:
        _check_cancelled(cancel_event)
        pause_until = _guest.bot_check_until if guest and time.monotonic() < _guest.bot_check_until else None
        if pause_until is None:
            try:
                info, guest_session = _extract_info(video_id, stamp)
            except Exception as e:
                download_error = isinstance(e, yt_dlp.utils.DownloadError)
                bot_check = download_error and _is_bot_check(e)
                unavailable = download_error and _is_non_transient(e)
                _drop_session(stamp, clear_streams=bot_check or unavailable)
                if guest:
                    reason = "bot check" if bot_check else "track answered unavailable" if unavailable else "extraction failed"
                    _guest_failed(reason, try_fresh=unavailable and not bot_check)
                if not bot_check:
                    raise
                if not guest:
                    raise _bot_check_error() from e
                bot_cause = e
                pause_until = _guest.bot_check_until = time.monotonic() + BOT_CHECK_PAUSE
            else:
                _check_cancelled(cancel_event)
                audio_formats = _audio_only(info)
                if not audio_formats:
                    if guest and _guest.visitor is GuestVisitor.FRESH:
                        _guest_failed("no audio-only formats")
                        _drop_session(stamp, clear_streams=False)
                    raise LookupError(f"no audio-only formats for {video_id}")
                session = _ydl
                engine = guest_session is not None and guest_session is _engine_ydl
                # Another extraction can modify the jar while this URL is probed.
                cookies = _snapshot_identity(guest_session) if guest_session is not None else None

    if pause_until is not None:
        if bot_cause is not None:
            logger.info("YouTube guest: bot check, trying the progressive fallback")
        else:
            logger.info("YouTube guest: progressive fallback during bot check pause")
        stream = _progressive_fallback(key, cancel_event, pause_until=pause_until)
        if stream is not None:
            return stream
        raise _bot_check_error() from bot_cause

    best = quality.pick(audio_formats, quality_level)
    stream = _checked_stream(
        info, best, _MIME_TYPES.get(best.get("ext"), "audio/mp4"),
        best.get("abr") or best.get("tbr") or 0, cancel_event,
    )

    with _ydl_lock:
        _check_cancelled(cancel_event)
        # A late refusal can only retire the session that supplied the URL.
        current = session is _ydl and (not engine or guest_session is _engine_ydl)
        if stream is not None:
            if guest:
                mode = " with the JavaScript engine" if engine else ""
                logger.info("YouTube guest: audio-only stream%s", mode)
                # Even an older successful probe shows ordinary playback works.
                _guest.bot_check_until = 0.0
                if current:
                    if cookies is not None:
                        _save_identity(cookies)
                    _guest.visitor = GuestVisitor.SAVED
            else:
                logger.info("YouTube account: audio-only stream")
            _remember_stream(key, stream)
            return stream

        if current:
            _drop_session(stamp)
            if guest:
                _ask_engine_first.add(video_id)
                _guest_failed("stream refused with 403", try_fresh=True)

    if not guest:
        logger.info("YouTube account: audio stream refused with 403, checking its answer for a progressive stream")
        if stream := _progressive_stream(info, cancel_event):
            logger.info("YouTube account: progressive stream from the same answer")
            _remember_stream(key, stream, fallback_until=time.monotonic() + BOT_CHECK_PAUSE)
            return stream
    if not guest or last_rejection:
        logger.info("YouTube: trying the guest progressive fallback after 403")
        stream = _progressive_fallback(key, cancel_event)
        if stream is not None:
            return stream
    raise StreamRejected(f"googlevideo refused the stream URL for {video_id} (403)")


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
    _check_cancelled(cancel_event)
    stamp = _account_stamp()
    delay = RETRY_INITIAL_DELAY
    last_exc: Exception | None = None
    offline_failures = 0
    unavailable_answers = 0
    rejected_attempts = 0
    for attempt in range(1, MAX_ATTEMPTS + 1):
        _check_cancelled(cancel_event)
        try:
            return await asyncio.to_thread(
                _resolve_stream_sync, video_id, quality_level, stamp, cancel_event,
                attempt == MAX_ATTEMPTS and rejected_attempts == attempt - 1,
            )
        except (LookupError, BotCheckRequired):
            raise
        except Exception as e:
            _check_cancelled(cancel_event)
            last_exc = e
            if isinstance(e, StreamRejected):
                rejected_attempts += 1
                if stamp is not None:
                    raise RuntimeError(f"failed after 1 attempt: {e}") from e
            elif isinstance(e, yt_dlp.utils.DownloadError) and _is_non_transient(e):
                # YouTube answers "unavailable" to a track that plays fine
                # a while later (a flagged session or exit address, a
                # moment's region check): once more, with a fresh session,
                # before it is called unplayable.
                unavailable_answers += 1
                if unavailable_answers >= UNAVAILABLE_ANSWERS:
                    raise LookupError(f"video unavailable: {video_id}") from e
                try:
                    await asyncio.wait_for(cancel_event.wait(), timeout=RETRY_INITIAL_DELAY)
                    raise asyncio.CancelledError
                except asyncio.TimeoutError:
                    continue
            elif _is_offline(e):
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
