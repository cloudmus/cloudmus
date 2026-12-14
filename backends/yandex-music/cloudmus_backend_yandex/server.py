from __future__ import annotations

import asyncio
from datetime import datetime, timezone

from rpc_common import errors
from rpc_common.generated.methods import emit_track_stream_ready
from rpc_common.generated.models import StreamReadyParams
from rpc_common.server import BackendError, BackendServer

from .i18n import tr, translator
from . import artists, catalog, client as client_module, config, http_session, playback, search
from .auth import DeviceAuthSession
from .radio import RadioSession

API_ROOT = "https://api.music.yandex.net/"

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
    # Saved by the front from the stream playback.resolveStream returns —
    # in the quality set for streaming (docs/protocol.md §7.5).
    "download": False,
    "downloadFromStream": True,
    "auth": {"required": True},
}


def _iso_millis(value: str) -> str:
    """The front's ISO-8601 UTC time as play-audio wants it
    (YYYY-MM-DDThh:mm:ss.SSSZ): without the milliseconds it answers
    invalid-timestamp."""
    try:
        moment = datetime.fromisoformat(value.replace("Z", "+00:00"))
    except ValueError:
        moment = datetime.now(timezone.utc)
    if moment.tzinfo is None:
        moment = moment.replace(tzinfo=timezone.utc)
    return moment.astimezone(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.") + f"{moment.microsecond // 1000:03d}Z"


def build_server() -> BackendServer:
    server = BackendServer(
        source_id="yandex-music",
        source_name="Yandex Music",
        source_version="0.1.0",
        source_description="Yandex Music streaming service",
        capabilities=CAPABILITIES,
        translator=translator,
    )

    # Read at use (each play), so a change applies from the next track
    # without any on_change hook.
    settings = config.settings_store()
    settings.register(server)

    # connection.check (docs/protocol.md §7.9): the API's root answers
    # without a session, through the same pooled session and proxy as the
    # rest.
    async def probe() -> None:
        await asyncio.to_thread(http_session.probe, API_ROOT)

    connection = server.set_connection_probe(probe)

    auth_session = DeviceAuthSession()
    radio_session: RadioSession | None = None
    inflight_plays: dict[int, asyncio.Task] = {}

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
    def handle_auth_start(params: dict, request_id: int) -> dict:
        auth_session.start(server.notify)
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
    def handle_auth_submit(params: dict, request_id: int) -> dict:
        # The `code` method submits nothing; nothing to do.
        return {}

    # --- catalog ---

    @server.method("catalog.listPlaylists")
    async def handle_list_playlists(params: dict, request_id: int) -> dict:
        return await catalog.list_playlists(client_module.get_client())

    @server.method("catalog.listTracks")
    async def handle_list_tracks(params: dict, request_id: int) -> dict:
        try:
            return await catalog.list_tracks(client_module.get_client(), params["playlistId"])
        except LookupError:
            raise BackendError(
                errors.RESOURCE_NOT_FOUND,
                tr("Playlist not found"),
                errors.app_error_data(retryable=False, detail=f"playlistId={params['playlistId']}"),
            )

    @server.method("catalog.getArtist")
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
    async def handle_search(params: dict, request_id: int) -> dict:
        return await search.search(client_module.get_client(), params["query"])

    def not_found(message: str, detail: str) -> BackendError:
        return BackendError(
            errors.RESOURCE_NOT_FOUND, message, errors.app_error_data(retryable=False, detail=detail)
        )

    @server.method("catalog.getTrackPlaylists")
    async def handle_get_track_playlists(params: dict, request_id: int) -> dict:
        return await catalog.get_track_playlists(client_module.get_client(), params["trackId"])

    @server.method("catalog.addToPlaylist")
    async def handle_add_to_playlist(params: dict, request_id: int) -> dict:
        try:
            return await catalog.add_to_playlist(client_module.get_client(), params["playlistId"], params["trackId"])
        except LookupError as e:
            raise not_found(tr("Playlist or track not found"), f"{e}")

    @server.method("catalog.removeFromPlaylist")
    async def handle_remove_from_playlist(params: dict, request_id: int) -> dict:
        try:
            return await catalog.remove_from_playlist(
                client_module.get_client(), params["playlistId"], params["trackId"]
            )
        except LookupError as e:
            raise not_found(tr("Track in playlist not found"), f"{e}")

    @server.method("catalog.listLiked")
    async def handle_list_liked(params: dict, request_id: int) -> dict:
        return await catalog.list_liked(client_module.get_client())

    @server.method("catalog.listSaved")
    async def handle_list_saved(params: dict, request_id: int) -> dict:
        return await catalog.list_saved(client_module.get_client())

    @server.method("catalog.setSaved")
    async def handle_set_saved(params: dict, request_id: int) -> dict:
        try:
            return await catalog.set_saved(
                client_module.get_client(), params["kind"], params["id"], params["saved"]
            )
        except LookupError:
            raise not_found(
                tr("Artist or album not found"),
                f"kind={params['kind']} id={params['id']}",
            )

    @server.method("catalog.startRadio")
    async def handle_start_radio(params: dict, request_id: int) -> dict:
        return await get_radio_session().start(
            params.get("seed"), params.get("recentTrackIds"), params.get("recentTracks")
        )

    # --- playback ---

    inflight_resolutions: dict[int, asyncio.Event] = {}

    @server.method("playback.resolveStream")
    async def handle_resolve_stream(params: dict, request_id: int) -> dict:
        cancel_event = asyncio.Event()
        inflight_resolutions[request_id] = cancel_event
        try:
            stream = await playback.resolve_stream_with_retry(
                client_module.get_client(), params["trackId"], cancel_event, settings.get("streamQuality")
            )
        except asyncio.CancelledError:
            raise BackendError(errors.STATE_INVALID, tr("Stream resolution cancelled"))
        except playback.TrackUnavailable as e:
            raise BackendError(
                errors.RESOURCE_NOT_FOUND,
                tr("Track not playable: {error}", error=e),
                errors.app_error_data(
                    retryable=False, track_id=params["trackId"], reason=errors.REASON_UNAVAILABLE
                ),
            ) from e
        except Exception as e:
            raise BackendError(
                errors.UPSTREAM_UNREACHABLE,
                tr("Failed to resolve stream for {track}: {error}", track=params["trackId"], error=e),
                errors.app_error_data(
                    retryable=True,
                    track_id=params["trackId"],
                    reason=errors.REASON_OFFLINE if isinstance(e, errors.OfflineError) else None,
                ),
            ) from e
        finally:
            inflight_resolutions.pop(request_id, None)
        return {"stream": stream.to_dict()}

    @server.method("playback.play")
    def handle_play(params: dict, request_id: int) -> dict:
        track_id = params["trackId"]
        client = client_module.get_client()
        cancel_event = asyncio.Event()

        async def resolve() -> None:
            try:
                stream = await playback.resolve_stream_with_retry(
                    client, track_id, cancel_event, settings.get("streamQuality")
                )
            except asyncio.CancelledError:
                return
            except playback.TrackUnavailable as e:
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
    async def handle_like(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().users_likes_tracks_add, params["trackId"])
        catalog.likes.set_liked(params["trackId"], True)
        return {}

    @server.method("feedback.dislike")
    async def handle_dislike(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().users_dislikes_tracks_add, params["trackId"])
        catalog.likes.set_disliked(params["trackId"], True)
        return {}

    @server.method("feedback.unlike")
    async def handle_unlike(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().users_likes_tracks_remove, params["trackId"])
        catalog.likes.set_liked(params["trackId"], False)
        return {}

    @server.method("feedback.undislike")
    async def handle_undislike(params: dict, request_id: int) -> dict:
        await asyncio.to_thread(client_module.get_client().users_dislikes_tracks_remove, params["trackId"])
        catalog.likes.set_disliked(params["trackId"], False)
        return {}

    @server.method("feedback.trackStarted")
    async def handle_track_started(params: dict, request_id: int) -> dict:
        await get_radio_session().track_started(params["trackId"], params.get("queuedAfter"))
        return {}

    @server.method("feedback.trackFinished")
    async def handle_track_finished(params: dict, request_id: int) -> dict:
        await get_radio_session().track_finished(
            params["trackId"],
            params["playedMs"],
            params.get("queuedAfter"),
            played_at=params.get("playedAt"),
            deferred=bool(params.get("deferred")),
        )
        return {}

    @server.method("feedback.skip")
    async def handle_skip(params: dict, request_id: int) -> dict:
        await get_radio_session().skip(
            params["trackId"], params["playedMs"], played_at=params.get("playedAt"), deferred=bool(params.get("deferred"))
        )
        return {}

    @server.method("feedback.played")
    async def handle_played(params: dict, request_id: int) -> dict:
        # The account's listening history (docs/protocol.md §7.4): what
        # the service's own players send at the end of a play.
        track_id, _, album_id = params["trackId"].partition(":")
        seconds = params["playedMs"] / 1000
        await asyncio.to_thread(
            client_module.get_client().play_audio,
            track_id,
            "cloudmus",
            album_id or track_id,
            from_cache=bool(params.get("deferred")),
            timestamp=_iso_millis(params["playedAt"]),
            total_played_seconds=seconds,
            end_position_seconds=seconds,
        )
        return {}

    return server
