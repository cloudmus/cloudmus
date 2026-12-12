"""catalog.listPlaylists / listTracks / listLiked, built on the yandex_music
client. Ported from the fetching logic in ym_player/resolver.py and
ym_player/downloader.py's playlist_tracks()."""
from __future__ import annotations

import asyncio
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
import logging
from typing import Callable, TypeVar

from yandex_music import Album as YAlbum, Artist as YArtist, Client, Like, Playlist as YPlaylist, Track as YTrack

from rpc_common.generated.models import Album, Artist, Playlist, PlaylistArtist, SavedArtist, Track

from .i18n import tr

COVER_SIZE = "400x400"
# The same picture, big enough for a whole screen (largeCoverUrl, 2.4+).
LARGE_COVER_SIZE = "1000x1000"

T = TypeVar("T")

logger = logging.getLogger(__name__)


def _bare_id(track_id: object) -> str:
    # Likes/dislikes lists carry "trackId:albumId" while a Track's own
    # track_id may or may not include the album part — compare bare ids.
    return str(track_id).split(":", 1)[0]


def _is_digits(value: str) -> bool:
    # Yandex's artist, album and playlist-kind ids are plain ASCII digits.
    # Not str.isdigit(), which also accepts superscripts and the like —
    # characters int() then rejects.
    return value.isascii() and value.isdigit()


class LikeCache:
    """The account's liked/disliked track ids.

    yandex_music's Track has no liked/disliked attribute — both are only
    available upstream as separate id lists — so every Track this backend
    returns is annotated from this cache (see to_track()), not just the
    ones listLiked returns. Reloaded with every catalog.listPlaylists (the
    front's refresh point) and patched in place by the feedback.* handlers,
    so a like made from this app shows up immediately everywhere.
    """

    def __init__(self) -> None:
        self.liked: set[str] = set()
        self.disliked: set[str] = set()
        self.loaded = False

    def load(self, client: Client) -> None:
        liked = client.users_likes_tracks()
        self.liked = {_bare_id(i) for i in (liked.tracks_ids if liked else [])}
        try:
            disliked = client.users_dislikes_tracks()
            self.disliked = {_bare_id(i) for i in (disliked.tracks_ids if disliked else [])}
        except Exception as e:  # dislikes are a nice-to-have; likes still load
            logger.debug("loading dislikes failed: %s", e)
            self.disliked = set()
        self.loaded = True

    def ensure_loaded(self, client: Client) -> None:
        if not self.loaded:
            try:
                self.load(client)
            except Exception as e:
                logger.debug("loading likes failed: %s", e)

    def set_liked(self, track_id: str, liked: bool) -> None:
        tid = _bare_id(track_id)
        if liked:
            self.liked.add(tid)
            self.disliked.discard(tid)  # the service cross-clears — docs/protocol.md §7.4
        else:
            self.liked.discard(tid)

    def set_disliked(self, track_id: str, disliked: bool) -> None:
        tid = _bare_id(track_id)
        if disliked:
            self.disliked.add(tid)
            self.liked.discard(tid)
        else:
            self.disliked.discard(tid)


likes = LikeCache()

# The station id yandex_music's rotor API uses for the personal "wave"
# station (see radio.py, which imports this rather than keeping its own
# copy). Also doubles as this synthesized playlist's id (§ list_playlists).
WAVE_STATION_ID = "user:onyourwave"

# rotor_stations_list() never includes the personal wave station, so there
# is no description for it via the API — a static one. Its picture comes
# from rotor_stations_dashboard(), which does list it (see _stations()).
WAVE_DESCRIPTION = "A personal station based on your tastes and listening history"
LIKED_PLAYLIST_ID = "__liked__"
# The account's "Мне нравится" as a regular playlist — only its cover is
# used; its tracks come from users_likes_tracks() (see list_liked()).
LIKES_PLAYLIST_KIND = 3
# The popular-tracks pseudo-playlist get_artist() names — its tracks are
# what list_tracks() serves for this id (docs/protocol.md §7.1).
ARTIST_ID_PREFIX = "artist:"


def _cover_url(cover_uri: str | None, size: str = COVER_SIZE) -> str | None:
    if not cover_uri:
        return None
    return f"https://{cover_uri.replace('%%', size)}"


def _large_cover_url(cover_uri: str | None) -> str | None:
    return _cover_url(cover_uri, LARGE_COVER_SIZE)


def _photo_uri(artist: YArtist) -> str | None:
    cover = artist.cover
    return (cover.uri if cover is not None else None) or artist.og_image or artist.op_image


def _photo(artist: YArtist) -> str | None:
    return _cover_url(_photo_uri(artist))


def _large_photo(artist: YArtist) -> str | None:
    return _large_cover_url(_photo_uri(artist))


def _web_url(t: YTrack) -> str | None:
    # Yandex only has a browsable track page in the context of an album.
    # t.track_id is "trackNum:albumNum" when an album is present (or just
    # the bare track number otherwise) — split it rather than relying on a
    # separate t.id attribute, since track_id is what's already guaranteed
    # to carry the numeric track id in both shapes.
    if not t.albums:
        return None
    track_num = t.track_id.split(":", 1)[0]
    return f"https://music.yandex.ru/album/{t.albums[0].id}/track/{track_num}"


def to_track(t: YTrack, *, liked: bool | None = None) -> Track:
    # liked/disliked come from the account-wide LikeCache (see its doc);
    # `liked` overrides it for callers that know better (list_liked()).
    # Left unset (unknown to the front, not "not liked") until the cache
    # has loaded at least once.
    disliked = None
    if likes.loaded:
        tid = _bare_id(t.track_id)
        if liked is None:
            liked = tid in likes.liked
        disliked = tid in likes.disliked
    artists = [Artist(id=str(a.id), name=a.name or "") for a in (t.artists or [])]
    album = None
    if t.albums:
        a = t.albums[0]
        album = Album(id=str(a.id), title=a.title or "", coverUrl=_cover_url(a.cover_uri))
    return Track(
        id=t.track_id,
        title=t.title or "",
        artists=artists,
        durationMs=t.duration_ms or 0,
        album=album,
        coverUrl=_cover_url(t.cover_uri),
        explicit=t.explicit,
        webUrl=_web_url(t),
        liked=liked,
        disliked=disliked,
    )


def _playlist_cover_uri(p: YPlaylist) -> str | None:
    # A playlist's own picture (a personal playlist's generated art, an
    # uploaded image) when it has one, else the first album of its mosaic
    # — og_image is that same first album.
    cover = getattr(p, "cover", None)
    uri = getattr(cover, "uri", None) or getattr(p, "og_image", None)
    if not uri:
        items = getattr(cover, "items_uri", None) or []
        uri = items[0] if items else None
    return uri


def to_playlist(p: YPlaylist, *, editable: bool = True, featured: bool | None = None) -> Playlist:
    # users_playlists_list() only lists the account's own playlists, so
    # every one of them can be edited (docs/protocol.md §7.6) — unlike a
    # personal playlist, which belongs to a Yandex system user.
    cover_uri = _playlist_cover_uri(p)
    return Playlist(
        id=p.playlist_id,
        title=p.title or tr("(untitled)"),
        description=getattr(p, "description", None) or None,
        coverUrl=_cover_url(cover_uri),
        largeCoverUrl=_large_cover_url(cover_uri),
        trackCount=p.track_count or 0,
        kind="playlist",
        editable=editable,
        featured=featured,
    )


def to_album(a: YAlbum) -> Playlist:
    # An album as a Playlist (docs/protocol.md §6, kind: "album") — on an
    # artist's page, as the `playlist` of its list_tracks(), and among the
    # saved albums. The version ("Deluxe Edition", ...) is part of what
    # tells one release from another of the same title.
    artists = [
        PlaylistArtist(id=str(x.id), name=x.name or "") for x in (a.artists or []) if x.id is not None
    ]
    cover_uri = a.cover_uri or a.og_image
    return Playlist(
        id=str(a.id),
        title=(a.title or "") + (f" ({a.version})" if a.version else ""),
        description=a.description or a.short_description or None,
        coverUrl=_cover_url(cover_uri),
        largeCoverUrl=_large_cover_url(cover_uri),
        trackCount=a.track_count or 0,
        kind="album",
        coverIcon="album",
        artists=artists or None,
        year=a.year or a.original_release_year or None,
        # Known a.type values are 'single' and 'compilation'; anything
        # else — or nothing — is a regular album.
        releaseType={"single": "single", "compilation": "compilation"}.get(a.type, "album"),
    )


# The personal playlist shown at the top level by default (Playlist.featured);
# the others ("Премьера", "Дежавю", "Тайник", ...) wait to be picked as
# favorites. A GeneratedPlaylist.type, stable across UI languages.
FEATURED_PERSONAL_PLAYLIST = "playlistOfTheDay"


def _personal_playlists(feed: object) -> list[Playlist]:
    # Their ids are the usual "<owner uid>:<kind>", so listTracks finds
    # them through _find_playlist() like any other playlist.
    playlists = []
    for generated in getattr(feed, "generated_playlists", None) or []:
        data = generated.data
        if data is None or not generated.ready:
            continue
        featured = True if generated.type == FEATURED_PERSONAL_PLAYLIST else None
        playlists.append(to_playlist(data, editable=False, featured=featured))
    return playlists


def _stations(dashboard: object) -> list[Playlist]:
    # The account's recommended stations ("Электроника", "Рок", ...),
    # addressed "<type>:<tag>" like My Wave — a seed radio.py's
    # _resolve_station() already passes through as is. My Wave is among
    # them — list_playlists() takes just its picture for _wave_playlist().
    stations = []
    for result in getattr(dashboard, "stations", None) or []:
        station = result.station
        if station is None or station.id is None:
            continue
        station_id = f"{station.id.type}:{station.id.tag}"
        image = station.full_image_url or (station.icon.image_url if station.icon else None)
        stations.append(
            Playlist(
                id=station_id,
                title=station.name or station_id,
                coverUrl=_cover_url(image),
                trackCount=0,
                kind="radioStation",
            )
        )
    return stations


def _wave_playlist(cover_url: str | None = None) -> Playlist:
    return Playlist(
        id=WAVE_STATION_ID,
        title=tr("My Wave"),
        description=tr(WAVE_DESCRIPTION),
        coverUrl=cover_url,
        # Continuous, not a fixed-length list — see docs/protocol.md's
        # kind: radioStation note; 0 signals "not applicable" here.
        trackCount=0,
        kind="radioStation",
        featured=True,
    )


def _liked_playlist(track_count: int, cover_url: str | None = None) -> Playlist:
    return Playlist(
        id=LIKED_PLAYLIST_ID,
        title=tr("Liked"),
        coverUrl=cover_url,
        trackCount=track_count,
        kind="liked",
        featured=True,
    )


def playlist_tracks(playlist: YPlaylist) -> list[YTrack]:
    shorts = playlist.tracks or playlist.fetch_tracks() or []
    tracks = []
    for short in shorts:
        track = short.track or short.fetch_track()
        if track is not None:
            tracks.append(track)
    return tracks


def _find_playlist(client: Client, playlist_id: str) -> YPlaylist | None:
    # Every id to_playlist() hands out is "<uid>:<kind>"; a bare numeric id
    # is an album (see list_tracks), never a kind of the account's own
    # playlist — the old meaning of a colon-less id.
    uid_str, sep, kind_str = playlist_id.partition(":")
    if not sep or not _is_digits(kind_str):
        raise LookupError(playlist_id)
    return client.users_playlists(int(kind_str), user_id=uid_str)


def _best_effort(what: str, fetch: Callable[[], T], default: T) -> T:
    # The personal playlists, stations and covers are extras — not worth failing
    # the whole list over the way a failed users_playlists_list() is.
    try:
        return fetch()
    except Exception as e:
        logger.debug("fetching %s failed: %s", what, e)
        return default


async def list_playlists(client: Client) -> dict:
    # My Wave and Liked Tracks are surfaced here as regular Playlist entries
    # (kind: radioStation / liked) rather than the front synthesizing them
    # from capability flags — see docs/protocol.md's Playlist.kind note.
    # This backend's capabilities always have browse.radio/likedTracks true,
    # so both are unconditional.
    def fetch() -> tuple[list[YPlaylist], int, str | None, list[Playlist], list[Playlist]]:
        # All at once: the slowest decides, not the sum. Each is a request of
        # its own, and this is what a start of the app waits for.
        with ThreadPoolExecutor(max_workers=5) as pool:
            own = pool.submit(lambda: client.users_playlists_list() or [])
            # Also refreshes every later track's liked/disliked.
            loaded_likes = pool.submit(likes.load, client)
            cover = pool.submit(
                _best_effort,
                "liked cover",
                lambda: _cover_url(_playlist_cover_uri(client.users_playlists(LIKES_PLAYLIST_KIND))),
                None,
            )
            radio = pool.submit(_best_effort, "stations", lambda: _stations(client.rotor_stations_dashboard()), [])
            feed = pool.submit(_best_effort, "personal playlists", lambda: _personal_playlists(client.feed()), [])
            loaded_likes.result()
            return own.result(), len(likes.liked), cover.result(), radio.result(), feed.result()

    real_playlists, liked_count, liked_cover, stations, personal = await asyncio.to_thread(fetch)
    membership.invalidate()  # the front's refresh point — contents may have changed elsewhere
    wave_cover = next((s.coverUrl for s in stations if s.id == WAVE_STATION_ID), None)
    stations = [s for s in stations if s.id != WAVE_STATION_ID]
    playlists = [_wave_playlist(wave_cover), _liked_playlist(liked_count, liked_cover), *stations, *personal]
    playlists += [to_playlist(p) for p in real_playlists]
    return {"playlists": [p.to_dict() for p in playlists]}


async def _artist_tracks(client: Client, artist_id: str) -> dict:
    # The popular tracks get_artist() names "artist:<id>" — one page of a
    # hundred is what the artist's page itself shows.
    if not _is_digits(artist_id):
        raise LookupError(artist_id)

    def fetch() -> list[YTrack]:
        page = client.artists_tracks(artist_id, page=0, page_size=100)
        if page is None:
            raise LookupError(artist_id)
        likes.ensure_loaded(client)
        return page.tracks or []

    tracks = await asyncio.to_thread(fetch)
    return {"tracks": [to_track(t).to_dict() for t in tracks]}


async def _album_tracks(client: Client, album_id: str) -> dict:
    def fetch() -> dict:
        album = client.albums_with_tracks(album_id)
        if album is None or album.error:
            raise LookupError(album_id)
        # volumes are the discs — flattened in order.
        tracks = [t for volume in (album.volumes or []) for t in (volume or [])]
        for t in tracks:
            if not t.albums:
                # The track list inside an album doesn't name the album on
                # every track; to_track() wants it there.
                t.albums = [album]
        playlist = to_album(album)
        # What is actually listed, not the metadata count, which can lag.
        playlist.trackCount = len(tracks)
        likes.ensure_loaded(client)
        return {"tracks": [to_track(t).to_dict() for t in tracks], "playlist": playlist.to_dict()}

    return await asyncio.to_thread(fetch)


async def list_tracks(client: Client, playlist_id: str) -> dict:
    # An artist's popular tracks ("artist:<id>") and an album (a bare
    # numeric id, browse.albums) are listed here the same way a playlist
    # is (docs/protocol.md §7.1).
    if playlist_id.startswith(ARTIST_ID_PREFIX):
        return await _artist_tracks(client, playlist_id[len(ARTIST_ID_PREFIX) :])
    if _is_digits(playlist_id):
        return await _album_tracks(client, playlist_id)
    playlist = await asyncio.to_thread(_find_playlist, client, playlist_id)
    if playlist is None:
        raise LookupError(playlist_id)
    await asyncio.to_thread(likes.ensure_loaded, client)
    tracks = await asyncio.to_thread(playlist_tracks, playlist)
    return {"tracks": [to_track(t).to_dict() for t in tracks]}


async def list_liked(client: Client) -> dict:
    def fetch() -> list[YTrack]:
        liked = client.users_likes_tracks()
        ids = liked.tracks_ids if liked else []
        likes.ensure_loaded(client)
        return client.tracks(ids) if ids else []

    tracks = await asyncio.to_thread(fetch)
    # Every track here came from users_likes_tracks() itself — liked=True
    # unconditionally, rather than leaving it unset like to_track()'s
    # default (see its docstring).
    return {"tracks": [to_track(t, liked=True).to_dict() for t in tracks]}


# --- saved artists and albums (docs/protocol.md §7.1) ---

# A like without a usable timestamp counts as the oldest, so it keeps the
# API's own order at the end of a stable descending sort.
_NO_TIMESTAMP = datetime.min.replace(tzinfo=timezone.utc)


def _like_time(like: Like) -> datetime | None:
    timestamp = like.timestamp
    if not timestamp:
        return None
    try:
        moment = datetime.fromisoformat(timestamp)
    except ValueError:
        return None
    # A naive one couldn't be compared against the aware ones.
    return moment if moment.tzinfo is not None else moment.replace(tzinfo=timezone.utc)


def _latest_first(likes: list[Like]) -> list[Like]:
    return sorted(likes, key=lambda like: _like_time(like) or _NO_TIMESTAMP, reverse=True)


def to_saved_artist(artist: YArtist | None) -> SavedArtist | None:
    # An empty one (a like whose payload didn't come) or an error one (the
    # artist is gone) is nothing to show or open.
    if artist is None or artist.error or artist.id is None:
        return None
    return SavedArtist(id=str(artist.id), name=artist.name or "", coverUrl=_photo(artist))


def _saved_artists(likes: list[Like]) -> list[SavedArtist]:
    saved = []
    for like in likes:
        artist = to_saved_artist(like.artist)
        if artist is not None:
            saved.append(artist)
    return saved


def _saved_albums(likes: list[Like]) -> list[Playlist]:
    saved = []
    for like in likes:
        album = like.album
        if album is None or album.error or album.id is None:
            continue
        saved.append(to_album(album))
    return saved


async def list_saved(client: Client) -> dict:
    def fetch() -> tuple[list[SavedArtist], list[Playlist]]:
        # Both at once: the slower decides, not the sum. A failure of
        # either is the method's own error — a partial list would pass for
        # the complete one, and the front would drop what it kept of the
        # kind that failed (docs/protocol.md §7.1).
        with ThreadPoolExecutor(max_workers=2) as pool:
            artist_likes = pool.submit(lambda: client.users_likes_artists())
            album_likes = pool.submit(lambda: client.users_likes_albums(rich=True))
            return (
                _saved_artists(_latest_first(artist_likes.result())),
                _saved_albums(_latest_first(album_likes.result())),
            )

    saved_artists, saved_albums = await asyncio.to_thread(fetch)
    return {"artists": [a.to_dict() for a in saved_artists], "albums": [a.to_dict() for a in saved_albums]}


async def set_saved(client: Client, kind: str, id: str, saved: bool) -> dict:
    # The artist and album ids this backend hands out are numeric —
    # anything else isn't one of ours, and Yandex would only answer an
    # error to it.
    if not _is_digits(id):
        raise LookupError(id)

    def change() -> bool:
        if kind == "artist":
            action = client.users_likes_artists_add if saved else client.users_likes_artists_remove
        elif kind == "album":
            action = client.users_likes_albums_add if saved else client.users_likes_albums_remove
        else:
            raise ValueError(kind)
        return action(id)

    if not await asyncio.to_thread(change):
        # The API answered but didn't do it — a silent success here would
        # leave the front believing its save took.
        raise RuntimeError(f"Yandex did not {'save' if saved else 'remove'} {kind} {id}")
    return {}


# --- editing playlists (docs/protocol.md §7.6) ---


class PlaylistMembership:
    """Which of the account's own playlists contain which tracks.

    Answers catalog.getTrackPlaylists without fetching every playlist per
    question: loaded in one users_playlists(kind=[...]) call on first use,
    dropped on catalog.listPlaylists (the front's refresh point) and kept
    in step with this backend's own add/remove calls.
    """

    def __init__(self) -> None:
        self._tracks: dict[str, list[str]] | None = None  # playlist id -> bare track ids, in order

    def invalidate(self) -> None:
        self._tracks = None

    def _ensure_loaded(self, client: Client) -> dict[str, list[str]]:
        if self._tracks is None:
            own = client.users_playlists_list() or []
            kinds = [p.kind for p in own]
            full = client.users_playlists(kinds) if kinds else []
            if full is not None and not isinstance(full, list):
                full = [full]
            self._tracks = {
                p.playlist_id: [_bare_id(short.id) for short in (p.tracks or [])] for p in (full or [])
            }
        return self._tracks

    def playlists_with(self, client: Client, track_id: str) -> list[str]:
        tid = _bare_id(track_id)
        return [pid for pid, ids in self._ensure_loaded(client).items() if tid in ids]

    def added(self, playlist_id: str, track_id: str) -> None:
        if self._tracks is not None and playlist_id in self._tracks:
            self._tracks[playlist_id].append(_bare_id(track_id))

    def removed(self, playlist_id: str, track_id: str) -> None:
        ids = (self._tracks or {}).get(playlist_id)
        tid = _bare_id(track_id)
        if ids is not None and tid in ids:
            ids.remove(tid)


membership = PlaylistMembership()


async def get_track_playlists(client: Client, track_id: str) -> dict:
    ids = await asyncio.to_thread(membership.playlists_with, client, track_id)
    return {"playlistIds": ids}


def _album_id_for(client: Client, track_id: str) -> str:
    # Our Track.id is "<trackId>:<albumId>" when the album is known; the
    # insert call needs the album explicitly.
    bare, _, album = str(track_id).partition(":")
    if album:
        return album
    tracks = client.tracks([bare]) or []
    albums = tracks[0].albums if tracks else None
    if not albums:
        raise LookupError(track_id)
    return str(albums[0].id)


async def add_to_playlist(client: Client, playlist_id: str, track_id: str) -> dict:
    def add() -> int:
        playlist = _find_playlist(client, playlist_id)
        if playlist is None:
            raise LookupError(playlist_id)
        result = client.users_playlists_insert_track(
            playlist.kind,
            _bare_id(track_id),
            _album_id_for(client, track_id),
            at=playlist.track_count or 0,  # append
            revision=playlist.revision or 1,
        )
        return (result.track_count if result else (playlist.track_count or 0) + 1) or 0

    count = await asyncio.to_thread(add)
    membership.added(playlist_id, track_id)
    return {"trackCount": count}


async def remove_from_playlist(client: Client, playlist_id: str, track_id: str) -> dict:
    def remove() -> int:
        playlist = _find_playlist(client, playlist_id)
        if playlist is None:
            raise LookupError(playlist_id)
        shorts = playlist.tracks or playlist.fetch_tracks() or []
        tid = _bare_id(track_id)
        index = next((i for i, short in enumerate(shorts) if _bare_id(short.id) == tid), None)
        if index is None:
            raise LookupError(track_id)
        # Deletes the [index, index + 1) range at the playlist's current
        # revision (the API rejects a stale one).
        result = client.users_playlists_delete_track(playlist.kind, index, index + 1, revision=playlist.revision or 1)
        return (result.track_count if result else (playlist.track_count or 1) - 1) or 0

    count = await asyncio.to_thread(remove)
    membership.removed(playlist_id, track_id)
    return {"trackCount": count}

