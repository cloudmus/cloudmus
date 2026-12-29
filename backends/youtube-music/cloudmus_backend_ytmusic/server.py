from __future__ import annotations

import asyncio
import functools

import requests

from ytmusicapi import LikeStatus

from rpc_common import errors
from rpc_common.generated.methods import emit_track_stream_ready
from rpc_common.generated.models import StreamReadyParams, SubmitParams
from rpc_common.server import BackendError, BackendServer

from .i18n import tr, translator
from . import artists, catalog, client as client_module, config, playback, search
from .auth import BrowserAuthSession
from .radio import RadioSession

# What connection.check asks (docs/protocol.md §7.9): the front page,
# without a session — the proxy comes from the environment like the rest.
PROBE_URL = "https://music.youtube.com/"
PROBE_TIMEOUT_SEC = 5


def _probe() -> None:
    resp = requests.head(PROBE_URL, timeout=PROBE_TIMEOUT_SEC, allow_redirects=False)
    if resp.status_code >= 500:
        raise ConnectionError(f"HTTP {resp.status_code}")


CAPABILITIES = {
    "playback": {
        "providesStream": True,
        "resolveStream": True,
        "selfPlayback": False,
        "controls": {"pause": False, "seek": False, "volume": False},
    },
    "browse": {
        "playlists": True,
        "likedTracks": True,
        "radio": True,
        "search": True,
        "editPlaylists": True,
        "artists": True,
        "albums": True,
        "savedArtists": True,
        "savedAlbums": True,
    },
    "feedback": {"like": True, "dislike": True, "skip": True, "played": True},
    # Saved by the front from the stream playback.resolveStream returns
    # (docs/protocol.md §7.5).
    "download": False,
    "downloadFromStream": True,
    "auth": {"required": True},
}


def blocked_data(track_id: str) -> dict:
    """The error data of a track refused to this connection (docs/protocol.md §9.1)."""
    return errors.app_error_data(retryable=False, track_id=track_id, reason=errors.REASON_BLOCKED)


def build_server() -> BackendServer:
    server = BackendServer(
        source_id="youtube-music",
        source_name="YouTube Music",
        source_version="0.1.0",
        source_description="YouTube Music streaming service",
        capabilities=CAPABILITIES,
        translator=translator,
    )

    settings = config.settings_store()
    settings.register(server)

    async def probe() -> None:
        await asyncio.to_thread(_probe)

    connection = server.set_connection_probe(probe)

    auth_session = BrowserAuthSession()
    radio_session: RadioSession | None = None
    inflight_plays: dict[int, tuple[asyncio.Task, asyncio.Event]] = {}

    def get_radio_session() -> RadioSession:
        nonlocal radio_session
        client = client_module.get_client()
        if radio_session is None or radio_session.client is not client:
            radio_session = RadioSession(client, server.notify, connection)
        return radio_session

    # --- auth ---

    @server.method("auth.getStatus")
    def handle_auth_get_status(params: dict, request_id: int) -> dict:
        return auth_session.get_status()

    @server.method("auth.start")
    async def handle_auth_start(params: dict, request_id: int) -> dict:
        await auth_session.start(server.notify)
        return {}

    @server.method("auth.cancel")
    def handle_auth_cancel(params: dict, request_id: int) -> dict:
        auth_session.cancel()
        return {}

    @server.method("auth.logout")
    def handle_auth_logout(params: dict, request_id: int) -> dict:
        auth_session.logout()
        return {}

    @server.method("auth.submit")
    async def handle_auth_submit(params: dict, request_id: int) -> dict:
        await auth_session.submit(SubmitParams.from_dict(params), server.notify)
        return {}

    def with_account(handler):
        """For the calls that need the account: a failure with the session
        signed out is told as that — to the caller (AUTH_EXPIRED) and to
        the front's sign-in (auth/statusChanged) — not as whatever
        ytmusicapi made of YouTube's "Sign in" page."""

        @functools.wraps(handler)
        async def guarded(params: dict, request_id: int) -> dict:
            try:
                return await handler(params, request_id)
            except Exception:
                if not await asyncio.to_thread(client_module.signed_out):
                    raise
            message = await auth_session.mark_expired(server.notify)
            raise BackendError(errors.AUTH_EXPIRED, message, errors.app_error_data(retryable=False))

        return guarded

    # --- catalog ---

    @server.method("catalog.listPlaylists")
    @with_account
    async def handle_list_playlists(params: dict, request_id: int) -> dict:
        return await catalog.list_playlists(client_module.get_client())

    @server.method("catalog.listTracks")
    @with_account
    async def handle_list_tracks(params: dict, request_id: int) -> dict:
        try:
            return await catalog.list_tracks(
                client_module.get_client(), params["playlistId"], client_module.get_localized_client
            )
        except LookupError:
            raise BackendError(
                errors.RESOURCE_NOT_FOUND,
                tr("Playlist not found"),
                errors.app_error_data(retryable=False, detail=f"playlistId={params['playlistId']}"),
            )

    @server.method("catalog.getArtist")
    @with_account
    async def handle_get_artist(params: dict, request_id: int) -> dict:
        try:
            return await artists.get_artist(client_module.get_client(), params["artistId"])
        except LookupError:
            raise BackendError(
                errors.RESOURCE_NOT_FOUND,
                tr("Artist not found"),
                errors.app_error_data(retryable=False, detail=f"artistId={params['artistId']}"),
            )

    @server.method("catalog.search")
    @with_account
    async def handle_search(params: dict, request_id: int) -> dict:
        return await search.search(client_module.get_client(), params["query"])

    @server.method("catalog.getTrackPlaylists")
    @with_account
    async def handle_get_track_playlists(params: dict, request_id: int) -> dict:
        return await catalog.get_track_playlists(client_module.get_client(), params["trackId"])

    @server.method("catalog.addToPlaylist")
    @with_account
    async def handle_add_to_playlist(params: dict, request_id: int) -> dict:
        return await catalog.add_to_playlist(client_module.get_client(), params["playlistId"], params["trackId"])

    @server.method("catalog.removeFromPlaylist")
    @with_account
    async def handle_remove_from_playlist(params: dict, request_id: int) -> dict:
        try:
            return await catalog.remove_from_playlist(
                client_module.get_client(), params["playlistId"], params["trackId"]
            )
        except LookupError as e:
            raise BackendError(
                errors.RESOURCE_NOT_FOUND,
                tr("Track in playlist not found"),
                errors.app_error_data(retryable=False, detail=f"{e}"),
            )

    @server.method("catalog.listLiked")
    @with_account
    async def handle_list_liked(params: dict, request_id: int) -> dict:
        return await catalog.list_liked(client_module.get_client())

    @server.method("catalog.listSaved")
    @with_account
    async def handle_list_saved(params: dict, request_id: int) -> dict:
        return await catalog.list_saved(client_module.get_client())

    @server.method("catalog.setSaved")
    @with_account
    async def handle_set_saved(params: dict, request_id: int) -> dict:
        try:
            return await catalog.set_saved(
                client_module.get_client(), params["kind"], params["id"], params["saved"]
            )
        except LookupError:
            raise BackendError(
                errors.RESOURCE_NOT_FOUND,
                tr("Artist or album not found"),
                errors.app_error_data(retryable=False, detail=f"kind={params['kind']} id={params['id']}"),
            )

    @server.method("catalog.startRadio")
    @with_account
    async def handle_start_radio(params: dict, request_id: int) -> dict:
        try:
            return await get_radio_session().start(
                params.get("seed"), params.get("recentTrackIds"), params.get("recentTracks")
            )
        except ValueError as e:
            raise BackendError(errors.STATE_INVALID, str(e), errors.app_error_data(retryable=False))

    # --- playback ---

    inflight_resolutions: dict[int, asyncio.Event] = {}

    @server.method("playback.resolveStream")
    async def handle_resolve_stream(params: dict, request_id: int) -> dict:
        cancel_event = asyncio.Event()
        inflight_resolutions[request_id] = cancel_event
        try:
            stream = await playback.resolve_stream_with_retry(
                params["trackId"], cancel_event, settings.get("streamQuality")
            )
        except asyncio.CancelledError:
            raise BackendError(errors.STATE_INVALID, tr("Stream resolution cancelled"))
        except LookupError as e:
            raise BackendError(
                errors.RESOURCE_NOT_FOUND,
                str(e),
                errors.app_error_data(
                    retryable=False, track_id=params["trackId"], reason=errors.REASON_UNAVAILABLE
                ),
            ) from e
        except playback.BotCheckRequired as e:
            raise BackendError(errors.UPSTREAM_RATE_LIMITED, str(e), blocked_data(params["trackId"])) from e
        except Exception as e:
            offline = isinstance(e, errors.OfflineError)
            raise BackendError(
                errors.UPSTREAM_UNREACHABLE,
                str(e),
                errors.app_error_data(
                    retryable=True,
                    track_id=params["trackId"],
                    reason=errors.REASON_OFFLINE if offline else None,
                ),
            ) from e
        finally:
            inflight_resolutions.pop(request_id, None)
        return {"stream": stream.to_dict()}

    @server.method("playback.play")
    def handle_play(params: dict, request_id: int) -> dict:
        track_id = params["trackId"]
        cancel_event = asyncio.Event()

        async def resolve() -> None:
            try:
                stream = await playback.resolve_stream_with_retry(track_id, cancel_event, settings.get("streamQuality"))
            except asyncio.CancelledError:
                return
            except LookupError as e:
                await server.notify(
                    "error",
                    {
                        "code": errors.RESOURCE_NOT_FOUND,
                        "message": tr("Track not playable: {error}", error=e),
                        "data": errors.app_error_data(
                            retryable=False, track_id=track_id, reason=errors.REASON_UNAVAILABLE
                        ),
                    },
                )
                return
            except playback.BotCheckRequired as e:
                await server.notify(
                    "error",
                    {"code": errors.UPSTREAM_RATE_LIMITED, "message": str(e), "data": blocked_data(track_id)},
                )
                return
            except Exception as e:
                await server.notify(
                    "error",
                    {
                        "code": errors.UPSTREAM_UNREACHABLE,
                        "message": tr("Failed to resolve stream for {track}: {error}", track=track_id, error=e),
                        "data": errors.app_error_data(
                            retryable=True,
                            track_id=track_id,
                            reason=errors.REASON_OFFLINE if isinstance(e, errors.OfflineError) else None,
                        ),
                    },
                )
                return
            await emit_track_stream_ready(
                server.notify,
                StreamReadyParams(requestId=request_id, trackId=track_id, stream=stream),
            )

        task = asyncio.create_task(resolve())
        inflight_plays[request_id] = (task, cancel_event)
        task.add_done_callback(lambda t: inflight_plays.pop(request_id, None))
        return {"accepted": True}

    @server.method("playback.cancel")
    def handle_cancel(params: dict, request_id: int) -> dict:
        entry = inflight_plays.get(params["requestId"])
        if entry is not None:
            _, cancel_event = entry
            cancel_event.set()
        resolution = inflight_resolutions.get(params["requestId"])
        if resolution is not None:
            resolution.set()
        return {}

    # --- feedback ---

    @server.method("feedback.like")
    @with_account
    async def handle_like(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().rate_song, params["trackId"], LikeStatus.LIKE)
        return {}

    @server.method("feedback.dislike")
    @with_account
    async def handle_dislike(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().rate_song, params["trackId"], LikeStatus.DISLIKE)
        return {}

    # Rating is a single tri-state field on this backend (LIKE/DISLIKE/
    # INDIFFERENT) — unlike and undislike both just clear it back to
    # INDIFFERENT, there's no separate "remove" call.
    @server.method("feedback.unlike")
    @with_account
    async def handle_unlike(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().rate_song, params["trackId"], LikeStatus.INDIFFERENT)
        return {}

    @server.method("feedback.undislike")
    @with_account
    async def handle_undislike(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().rate_song, params["trackId"], LikeStatus.INDIFFERENT)
        return {}

    @server.method("feedback.trackStarted")
    async def handle_track_started(params: dict, request_id: int) -> dict:
        await get_radio_session().track_started(params["trackId"], params.get("queuedAfter"))
        return {}

    @server.method("feedback.trackFinished")
    async def handle_track_finished(params: dict, request_id: int) -> dict:
        await get_radio_session().track_finished(
            params["trackId"], params["playedMs"], params.get("queuedAfter"), deferred=bool(params.get("deferred"))
        )
        return {}

    @server.method("feedback.skip")
    async def handle_skip(params: dict, request_id: int) -> dict:
        await get_radio_session().skip(params["trackId"], params["playedMs"], deferred=bool(params.get("deferred")))
        return {}

    @server.method("feedback.played")
    async def handle_played(params: dict, request_id: int) -> dict:
        # The account's history (docs/protocol.md §7.4). YouTube takes no time
        # of play: a deferred one lands as played now.
        ytm = client_module.get_client()
        await asyncio.to_thread(lambda: ytm.add_history_item(ytm.get_song(params["trackId"])))
        return {}

    return server
