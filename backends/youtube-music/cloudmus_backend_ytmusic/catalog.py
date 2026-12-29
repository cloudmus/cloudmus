"""catalog.listPlaylists / listTracks / listLiked, built on ytmusicapi's
YTMusic client. Track ids are YouTube videoIds throughout, so playback.py can
resolve a stream from a trackId with no catalog lookup step."""
from __future__ import annotations

import asyncio
import logging
import re
from collections.abc import Callable

from ytmusicapi import LikeStatus, YTMusic

from rpc_common.generated.models import Album, Artist, Playlist, PlaylistArtist, SavedArtist, Track

from .description import About, album_about
from .i18n import tr

logger = logging.getLogger(__name__)

LIKED_PLAYLIST_ID = "__liked__"
LIKED_PLAYLIST_TITLE = "Liked Songs"

# The popular-tracks pseudo-playlist get_artist() names — its tracks are
# what list_tracks() serves for this id (docs/protocol.md §7.1), for the
# rare artist whose songs shelf has no playlist id of its own.
ARTIST_ID_PREFIX = "artist:"
# ytmusicapi's album browse ids (an album's `playlistId`, what a track's
# album.id carries); get_album() answers them, get_playlist() doesn't.
ALBUM_ID_PREFIX = "MPRE"

# YouTube's own "Liked Music" entry in get_library_playlists() — the same
# songs as our LIKED_PLAYLIST_ID entry, which only lends it its cover.
YT_LIKED_PLAYLIST_ID = "LM"

# The account's personal auto-mixes ("My Supermix", "My Mix 1".."My Mix 7",
# "Discover Mix", "New Release Mix", "Replay Mix", "Archive Mix", ...) have
# no dedicated ytmusicapi lookup — they only show up as get_home() shelf
# items, spread over several shelves ("Mixed for you", "Fresh finds, old
# favorites", "Listen again", ...) whose titles and order vary. What they
# share is this playlistId prefix (confirmed live); editorial playlists
# ("RDCLAK5uy_...") and track/artist radios ("RDAMVM...", "RDAT...") on
# the same shelves don't have it.
MIX_ID_PREFIX = "RDTMAK5uy_"
# Every generated list: the mixes above and the radios saved to the library.
# These may go on without end.
RADIO_ID_PREFIX = "RD"
RADIO_TRACKS = 100
# Enough shelves to reach every mix shelf — they're spread down to about
# the sixth; get_home() pages in batches, so this costs about as much as 10.
HOME_SHELVES = 20
# The one mix shown at the top level by default (Playlist.featured) — the
# rest wait to be picked as favorites. Title match is safe: the client
# always asks for English (YTMusic's default language="en").
SUPERMIX_TITLE = "My Supermix"


# Album art comes from Google's image host at whatever size the URL's
# suffix names ("...=w120-h120-l90-rj"), and the lists carry it no larger
# than 120 px. This is the size YouTube Music's own pages ask for.
COVER_SIZE = 544
# The same art for a whole screen (largeCoverUrl, 2.4+) — the size
# YouTube Music's own album page asks for.
LARGE_COVER_SIZE = 1200
# An artist's photo comes up to 2880 px wide; a whole screen needs no
# more than this many.
PHOTO_MAX_WIDTH = 1600
_SIZED_COVER = re.compile(r"^(https://[^/]+\.(?:googleusercontent|ggpht)\.com/[^=]+=)w(\d+)-h(\d+)(.*)$")


def _cover_url(thumbnails: list[dict] | None) -> str | None:
    if not thumbnails:
        return None
    url = thumbnails[-1].get("url")  # thumbnails are ordered smallest-first
    match = _SIZED_COVER.match(url or "")
    if match and max(int(match[2]), int(match[3])) < COVER_SIZE:
        return f"{match[1]}w{COVER_SIZE}-h{COVER_SIZE}{match[4]}"
    return url


def _large_cover_url(thumbnails: list[dict] | None) -> str | None:
    # coverUrl's own art, square like the art it comes from. Only where
    # Google's image host names the size in the URL — another host can't
    # be asked for one, so it gets no large sibling.
    if not thumbnails:
        return None
    match = _SIZED_COVER.match(thumbnails[-1].get("url") or "")
    if not match:
        return None
    return f"{match[1]}w{LARGE_COVER_SIZE}-h{LARGE_COVER_SIZE}{match[4]}"


def _large_photo_url(thumbnails: list[dict] | None) -> str | None:
    # The largest picture there is, no wider than PHOTO_MAX_WIDTH — with
    # the height that keeps its w/h, not a square: a photo (unlike album
    # art) is not square, and stretching it would distort it.
    if not thumbnails:
        return None
    match = _SIZED_COVER.match(thumbnails[-1].get("url") or "")
    if not match:
        return None
    width, height = int(match[2]), int(match[3])
    if width <= PHOTO_MAX_WIDTH:
        return match[0]
    return f"{match[1]}w{PHOTO_MAX_WIDTH}-h{round(height * PHOTO_MAX_WIDTH / width)}{match[4]}"


def _as_int(value: object) -> int:
    # ytmusicapi is inconsistent about numeric-looking fields' actual JSON
    # type — confirmed directly against a live account: get_library_playlists()
    # returns a real playlist's "count" as a numeric-looking *string* (e.g.
    # "28"), while special entries (liked-music/podcast-queue placeholders)
    # carry a real int 0. The protocol's Playlist.trackCount/Track.durationMs
    # are strict integers (fronts/desktop's generated ...::fromJson() throws
    # ProtocolParseError on a type mismatch), so passing either through
    # unconverted breaks the *entire* listPlaylists/listTracks response, not
    # just that one field — used for both below since the same inconsistency
    # is plausible for "duration_seconds" too (never actually observed there,
    # but the same library, same failure mode, cheap enough to guard either
    # way).
    if isinstance(value, bool):
        return 0
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        try:
            return int(value)
        except ValueError:
            return 0
    return 0


def to_track(song: dict, video: bool = False) -> Track:
    artists = [Artist(id=a.get("id") or "", name=a.get("name") or "") for a in (song.get("artists") or [])]
    album = None
    if song.get("album"):
        album = Album(id=song["album"].get("id") or "", title=song["album"].get("name") or "")
    video_id = song["videoId"]
    return Track(
        id=video_id,
        title=song.get("title") or "",
        artists=artists,
        durationMs=_as_int(song.get("duration_seconds")) * 1000,
        album=album,
        coverUrl=_cover_url(song.get("thumbnails")),
        liked=song.get("likeStatus") == "LIKE" if "likeStatus" in song else None,
        disliked=song.get("likeStatus") == "DISLIKE" if "likeStatus" in song else None,
        explicit=song.get("isExplicit", False),
        webUrl=f"https://music.youtube.com/watch?v={video_id}",
        video=True if video else None,
    )


def to_playlist(playlist: dict) -> Playlist:
    return Playlist(
        id=playlist["playlistId"],
        title=playlist.get("title") or tr("(untitled)"),
        trackCount=_as_int(playlist.get("count")),
        kind="playlist",
        coverUrl=_cover_url(playlist.get("thumbnails")),
        largeCoverUrl=_large_cover_url(playlist.get("thumbnails")),
        # Only the user's own playlists — not ones saved from others.
        editable=bool(playlist.get("owned")),
    )


def _album_artists(artists: list[dict] | None) -> list[PlaylistArtist] | None:
    result = [PlaylistArtist(id=a.get("id") or "", name=a.get("name") or "") for a in (artists or [])]
    return result or None


def _album_year(value: object) -> int | None:
    # YouTube names a year as a string; only a four-digit one is a year.
    if isinstance(value, str) and len(value) == 4 and value.isdigit():
        return int(value)
    return None


def release_type(item: dict, singles_section: bool = False) -> str:
    # YouTube labels a release "Album", "Single" or "EP"; the protocol has
    # no EP, and one is closest to a regular album. An item of the Singles
    # & EPs section that only names a year is still a single.
    if item.get("type") == "Single" or (singles_section and not item.get("type")):
        return "single"
    return "album"


def to_album(
    album_id: str,
    album: dict,
    artists: list[PlaylistArtist] | None,
    *,
    singles_section: bool = False,
    track_count: int = 0,
    about: About | None = None,
) -> Playlist:
    # An album as a Playlist (docs/protocol.md §6, kind: "album") — on an
    # artist's page, as the `playlist` of its list_tracks(), and among the
    # saved albums. The artist page's album items don't carry a track
    # count (0: unknown until it's opened); the album branch of
    # list_tracks() passes what it listed, and what's to read about it.
    about = about or album_about(album)
    return Playlist(
        id=album_id,
        title=album.get("title") or "",
        description=about.description,
        coverUrl=_cover_url(album.get("thumbnails")),
        largeCoverUrl=_large_cover_url(album.get("thumbnails")),
        trackCount=track_count,
        kind="album",
        coverIcon="album",
        artists=artists,
        year=_album_year(album.get("year")),
        releaseType=release_type(album, singles_section),
        links=about.links or None,
    )


def _liked_playlist(track_count: int, cover_url: str | None = None) -> Playlist:
    return Playlist(
        id=LIKED_PLAYLIST_ID,
        title=tr(LIKED_PLAYLIST_TITLE),
        trackCount=track_count,
        kind="liked",
        coverUrl=cover_url,
        featured=True,
    )


def _find_mixes(home: list[dict]) -> list[dict]:
    # The same mix can sit on several shelves at once — keep its first spot.
    mixes: dict[str, dict] = {}
    for shelf in home:
        for item in shelf.get("contents") or []:
            playlist_id = (item or {}).get("playlistId") or ""
            if playlist_id.startswith(MIX_ID_PREFIX) and playlist_id not in mixes:
                mixes[playlist_id] = item
    return list(mixes.values())


def _mix_playlist(mix: dict) -> Playlist:
    title = mix.get("title") or tr("(untitled)")
    # trackCount=0 — same "not applicable" convention as Yandex's My Wave
    # (a continuous radio, not a fixed-length list; see docs/protocol.md's
    # kind: radioStation note).
    return Playlist(
        id=mix["playlistId"],
        title=title,
        # A few of the artists in it, e.g. "ABBA, Michael Jackson, a-ha".
        description=mix.get("description") or None,
        coverUrl=_cover_url(mix.get("thumbnails")),
        trackCount=0,
        kind="radioStation",
        featured=True if title == SUPERMIX_TITLE else None,
    )


def _available_tracks(songs: list[dict]) -> list[dict]:
    # isAvailable=False tracks (region-blocked, taken down, ...) would just
    # fail in playback.py's yt-dlp resolution — filter them out here instead
    # of surfacing a dead entry the front can select but never play.
    return [s for s in songs if s.get("isAvailable", True) and s.get("videoId")]


async def list_playlists(client: YTMusic) -> dict:
    def fetch() -> tuple[list[dict], int, list[dict]]:
        real_playlists = client.get_library_playlists(limit=None) or []
        liked = client.get_liked_songs(limit=1)
        # Only the first songs are here: the count is the one the page names.
        liked_count = _as_int(liked.get("trackCount")) or len(_available_tracks(liked.get("tracks") or []))
        try:
            mixes = _find_mixes(client.get_home(limit=HOME_SHELVES))
        except Exception:
            # Best-effort — the mixes are nice-to-have extra entries, not
            # worth failing the whole playlists list over a get_home()
            # hiccup the way a failed get_liked_songs()/
            # get_library_playlists() legitimately would.
            mixes = []
        return real_playlists, liked_count, mixes

    real_playlists, liked_count, mixes = await asyncio.to_thread(fetch)
    membership.invalidate()  # the front's refresh point — contents may have changed elsewhere
    yt_liked = next((p for p in real_playlists if p.get("playlistId") == YT_LIKED_PLAYLIST_ID), None)
    real_playlists = [p for p in real_playlists if p is not yt_liked]
    playlists = [_liked_playlist(liked_count, _cover_url((yt_liked or {}).get("thumbnails")))]
    playlists += [_mix_playlist(m) for m in mixes]
    playlists += [to_playlist(p) for p in real_playlists]
    return {"playlists": [p.to_dict() for p in playlists]}


def _channel_videos(client: YTMusic, channel_id: str) -> list[dict]:
    # A plain channel's videos: the page shows the first few, the whole
    # shelf is one get_user_videos() away. They come without a duration.
    videos = client.get_user(channel_id).get("videos") or {}
    if videos.get("browseId") and videos.get("params"):
        return client.get_user_videos(videos["browseId"], videos["params"])
    return videos.get("results") or []


async def _artist_tracks(client: YTMusic, artist_id: str) -> dict:
    # The popular tracks getArtist() names "artist:<id>" — the rare artist
    # whose songs shelf has no playlist id of its own to hand the front, and
    # a plain channel (see artists._channel()), which has videos for songs.
    def fetch() -> list[dict]:
        try:
            artist = client.get_artist(artist_id)
        except (KeyError, IndexError):
            return _channel_videos(client, artist_id)
        return (artist.get("songs") or {}).get("results") or []

    try:
        songs = await asyncio.to_thread(fetch)
    except Exception:
        raise LookupError(artist_id)
    songs = _available_tracks(songs)
    return {"tracks": [to_track(s).to_dict() for s in songs]}


# How much longer than the album itself its description in the user's language
# may take; past that the English one will do.
LOCALIZED_WAIT = 3.0


async def _localized_about(get_localized: Callable[[], YTMusic | None], album_id: str) -> About:
    def fetch() -> About:
        client = get_localized()
        return album_about(client.get_album(album_id)) if client is not None else About()

    try:
        return await asyncio.to_thread(fetch)
    except Exception as e:
        logger.debug("the localized description of %s failed: %s", album_id, e)
        return About()


async def _album_tracks(
    client: YTMusic, album_id: str, get_localized: Callable[[], YTMusic | None] | None = None
) -> dict:
    # The album is asked for in English, which its release type is told by,
    # and beside it in the user's language, for the description alone.
    localized = asyncio.create_task(_localized_about(get_localized, album_id)) if get_localized else None
    try:
        album = await asyncio.to_thread(client.get_album, album_id)
        about = About()
        if localized is not None:
            try:
                about = await asyncio.wait_for(localized, LOCALIZED_WAIT)
            except asyncio.TimeoutError:
                logger.debug("the localized description of %s is late", album_id)
        if not about.description:
            about = album_about(album)
        # get_album()'s tracks name the album only as a bare title string
        # and carry no art of their own — to_track() wants both as the
        # album's.
        cover = album.get("thumbnails")
        songs = []
        for song in _available_tracks(album.get("tracks") or []):
            song = dict(song)
            song["album"] = {"id": album_id, "name": album.get("title") or ""}
            song["thumbnails"] = song.get("thumbnails") or cover
            songs.append(song)
        playlist = to_album(
            album_id,
            album,
            _album_artists(album.get("artists")),
            track_count=len(songs),
            about=about,
        )
        return {"tracks": [to_track(s).to_dict() for s in songs], "playlist": playlist.to_dict()}
    except Exception:
        raise LookupError(album_id)
    finally:
        if localized is not None:
            localized.cancel()


async def list_tracks(
    client: YTMusic, playlist_id: str, get_localized: Callable[[], YTMusic | None] | None = None
) -> dict:
    # `get_localized`: the same account's client in the user's language, for an
    # album's description; None in English.
    if playlist_id == LIKED_PLAYLIST_ID:
        return await list_liked(client)
    # An artist's popular tracks ("artist:<id>") and an album ("MPRE…", a
    # track's album.id) are listed here the same way a playlist is
    # (docs/protocol.md §7.1).
    if playlist_id.startswith(ARTIST_ID_PREFIX):
        artist_id = playlist_id[len(ARTIST_ID_PREFIX) :]
        if not artist_id:
            raise LookupError(playlist_id)
        return await _artist_tracks(client, artist_id)
    if playlist_id.startswith(ALBUM_ID_PREFIX):
        return await _album_tracks(client, playlist_id, get_localized)

    def fetch() -> dict:
        limit = RADIO_TRACKS if playlist_id.startswith(RADIO_ID_PREFIX) else None
        return client.get_playlist(playlist_id, limit=limit)

    try:
        playlist = await asyncio.to_thread(fetch)
    except Exception:
        raise LookupError(playlist_id)
    songs = _available_tracks(playlist.get("tracks") or [])
    return {"tracks": [to_track(s).to_dict() for s in songs]}


async def list_liked(client: YTMusic) -> dict:
    def fetch() -> dict:
        return client.get_liked_songs(limit=None)

    liked = await asyncio.to_thread(fetch)
    songs = _available_tracks(liked.get("tracks") or [])
    return {"tracks": [to_track(s).to_dict() for s in songs]}


# --- saved artists and albums (docs/protocol.md §7.1) ---


def _saved_albums(albums: list[dict]) -> list[Playlist]:
    saved = []
    for album in albums:
        # The browseId is the id a track's album.id and get_album() know
        # the album by; its playlistId is only the one rating takes.
        if album.get("browseId"):
            saved.append(to_album(album["browseId"], album, _album_artists(album.get("artists"))))
    return saved


def _saved_artists(subscriptions: list[dict]) -> list[SavedArtist]:
    saved = []
    for item in subscriptions:
        # The name is in "artist" (get_library_subscriptions' shape); the
        # id is the channel's browseId, sometimes "MPLA"-prefixed — the
        # same id a track's artists[] carry once the prefix is off
        # (get_artist() strips it the same way).
        browse_id = item.get("browseId")
        if not browse_id:
            continue
        saved.append(
            SavedArtist(
                id=browse_id.removeprefix("MPLA"),
                name=item.get("artist") or "",
                coverUrl=_cover_url(item.get("thumbnails")),
            )
        )
    return saved


async def list_saved(client: YTMusic) -> dict:
    def fetch() -> tuple[list[Playlist], list[SavedArtist]]:
        # The library's own "recently added" order is the latest saved
        # first (docs/protocol.md §7.1). A failure of either call is the
        # method's error — a partial list would pass for the complete
        # one, and the front would drop what it kept of the kind that
        # failed.
        albums = client.get_library_albums(limit=None, order="recently_added")
        subscriptions = client.get_library_subscriptions(limit=None, order="recently_added")
        return _saved_albums(albums), _saved_artists(subscriptions)

    saved_albums, saved_artists = await asyncio.to_thread(fetch)
    return {"artists": [a.to_dict() for a in saved_artists], "albums": [a.to_dict() for a in saved_albums]}


async def set_saved(client: YTMusic, kind: str, id: str, saved: bool) -> dict:
    # An empty id has nowhere to go (docs/protocol.md §7.1) — and isn't
    # worth a request YouTube only answers an error to.
    if not id:
        raise LookupError(id)

    def change() -> None:
        try:
            if kind == "artist":
                # The subscription endpoints take the channelId the artist
                # page answers, not the id the rest of the API knows the
                # artist by (get_artist()'s docstring warns about it).
                channel_id = client.get_artist(id)["channelId"]
                if saved:
                    client.subscribe_artist(channel_id)
                else:
                    client.unsubscribe_artists([channel_id])
            elif kind == "album":
                # An album is saved by rating the audio playlist that
                # plays it; one without an audioPlaylistId can't be.
                playlist_id = client.get_album(id).get("audioPlaylistId")
                if not playlist_id:
                    raise LookupError(id)
                client.rate_playlist(playlist_id, LikeStatus.LIKE if saved else LikeStatus.INDIFFERENT)
            else:
                raise ValueError(kind)
        except (KeyError, IndexError):
            # ytmusicapi's answer to an unknown page: there is no page,
            # and its parser walks into nothing. Anything else — the
            # network, YouTube itself — is not "no such thing", so it
            # propagates to the server's own error handling.
            raise LookupError(id) from None

    await asyncio.to_thread(change)
    return {}


# --- editing playlists (docs/protocol.md §7.6) ---


class PlaylistMembership:
    """Which of the user's own playlists contain which videos.

    Answers catalog.getTrackPlaylists without re-fetching every playlist
    per question: each owned library playlist is fetched once, on first
    use; dropped on catalog.listPlaylists (the front's refresh point) and
    kept in step with this backend's own add/remove calls.
    """

    def __init__(self) -> None:
        self._videos: dict[str, list[str]] | None = None  # playlist id -> videoIds, in order

    def invalidate(self) -> None:
        self._videos = None

    def _ensure_loaded(self, client: YTMusic) -> dict[str, list[str]]:
        if self._videos is None:
            owned = [p for p in (client.get_library_playlists(limit=None) or []) if p.get("owned")]
            self._videos = {}
            for p in owned:
                full = client.get_playlist(p["playlistId"], limit=None)
                self._videos[p["playlistId"]] = [t["videoId"] for t in full.get("tracks") or [] if t.get("videoId")]
        return self._videos

    def playlists_with(self, client: YTMusic, video_id: str) -> list[str]:
        return [pid for pid, ids in self._ensure_loaded(client).items() if video_id in ids]

    def added(self, playlist_id: str, video_id: str) -> None:
        if self._videos is not None and playlist_id in self._videos:
            self._videos[playlist_id].append(video_id)

    def removed(self, playlist_id: str, video_id: str) -> None:
        ids = (self._videos or {}).get(playlist_id)
        if ids is not None and video_id in ids:
            ids.remove(video_id)


membership = PlaylistMembership()


async def get_track_playlists(client: YTMusic, video_id: str) -> dict:
    ids = await asyncio.to_thread(membership.playlists_with, client, video_id)
    return {"playlistIds": ids}


async def add_to_playlist(client: YTMusic, playlist_id: str, video_id: str) -> dict:
    def add() -> int:
        # duplicates=True: appending is what was asked, even if it's there.
        client.add_playlist_items(playlist_id, [video_id], duplicates=True)
        return _as_int(client.get_playlist(playlist_id, limit=1).get("trackCount"))

    count = await asyncio.to_thread(add)
    membership.added(playlist_id, video_id)
    return {"trackCount": count}


async def remove_from_playlist(client: YTMusic, playlist_id: str, video_id: str) -> dict:
    def remove() -> int:
        tracks = client.get_playlist(playlist_id, limit=None).get("tracks") or []
        # Removal is by the entry's setVideoId (its slot in this playlist),
        # not the videoId — the first occurrence's.
        entry = next((t for t in tracks if t.get("videoId") == video_id and t.get("setVideoId")), None)
        if entry is None:
            raise LookupError(video_id)
        client.remove_playlist_items(playlist_id, [{"videoId": video_id, "setVideoId": entry["setVideoId"]}])
        return max(0, len(tracks) - 1)

    count = await asyncio.to_thread(remove)
    membership.removed(playlist_id, video_id)
    return {"trackCount": count}

