"""catalog.getArtist (docs/protocol.md §7.1): an artist's page, from the
page YouTube Music itself shows — get_artist(). The biography's hyperlinks
become the links, the songs shelf is named as the `popular` playlist (its
tracks are what catalog.list_tracks() serves), the albums and singles
sections are the discography (each one a get_artist_albums() call when the
section points at the full list), and related artists the similar ones.

A track anybody uploaded names the uploader's channel as its artist, and that
has a page of another shape: a name, a picture and videos."""
from __future__ import annotations

import asyncio
import logging
import re
from concurrent.futures import ThreadPoolExecutor
from urllib.parse import urlparse

from ytmusicapi import YTMusic

from rpc_common.generated.models import ArtistDetails, ArtistLink, Playlist, PlaylistArtist, SimilarArtist

from .catalog import ARTIST_ID_PREFIX, _cover_url, _large_photo_url, to_album

logger = logging.getLogger(__name__)

# A Wikipedia url spelled out in the plain-text biography — the one link
# worth digging out of the text when the description's runs carry none.
_WIKIPEDIA_URL = re.compile(r"https?://(?:[a-z-]+\.)?wikipedia\.org/\S+")


def _is_wikipedia(url: str) -> bool:
    host = urlparse(url).hostname or ""
    return host == "wikipedia.org" or host.endswith(".wikipedia.org")


def _is_license(url: str) -> bool:
    # What Wikipedia's text is under, linked from every biography taken from it.
    host = urlparse(url).hostname or ""
    return host == "creativecommons.org" or host.endswith(".creativecommons.org")


def _without_sentence(url: str) -> str:
    # In the text the url is often in parentheses, "(https://.../Oasis_(band))":
    # the punctuation after it isn't the url's, a pair of its own is.
    while url and (url[-1] in ".,;" or (url[-1] == ")" and url.count(")") > url.count("("))):
        url = url[:-1]
    return url


def _links(artist: dict) -> list[ArtistLink]:
    # The biography's hyperlinks, as descriptionRuns carries them — each
    # with the anchor text it was linked on.
    links: list[ArtistLink] = []
    seen: set[str] = set()
    for run in artist.get("descriptionRuns") or []:
        url = run.get("url")
        if not url or urlparse(url).scheme not in ("http", "https") or url in seen or _is_license(url):
            continue
        seen.add(url)
        if _is_wikipedia(url):
            links.append(ArtistLink(title="Wikipedia", url=url, kind="wikipedia"))
        else:
            # A bare url is no title to read.
            text = run.get("text") or ""
            title = text if text and "://" not in text else urlparse(url).hostname or url
            links.append(ArtistLink(title=title, url=url, kind="other"))
    if not any(link.kind == "wikipedia" for link in links):
        match = _WIKIPEDIA_URL.search(artist.get("description") or "")
        if match:
            links.append(ArtistLink(title="Wikipedia", url=_without_sentence(match.group()), kind="wikipedia"))
    return links


# An artist's photo comes as wide as 2880 px; this tall is enough for a page.
PHOTO_HEIGHT = 400


def _photo(artist: dict) -> str | None:
    thumbnails = artist.get("thumbnails") or []  # smallest first
    enough = next((i for i, t in enumerate(thumbnails) if (t.get("height") or 0) >= PHOTO_HEIGHT), len(thumbnails) - 1)
    return _cover_url(thumbnails[: enough + 1])


def _similar(artist: dict) -> list[SimilarArtist]:
    similar = []
    for item in (artist.get("related") or {}).get("results") or []:
        if not item.get("browseId") or not item.get("title"):
            continue
        similar.append(
            SimilarArtist(id=item["browseId"], name=item["title"], coverUrl=_cover_url(item.get("thumbnails")))
        )
    return similar


def _section_albums(
    client: YTMusic, section: dict | None, page_artist: list[PlaylistArtist] | None, *, singles_section: bool
) -> list[Playlist]:
    # A section's own results are the few items the artist's page shows;
    # with a browseId and params, the whole section is one
    # get_artist_albums() away — worth it for a full discography, but not
    # worth failing the page over.
    items = (section or {}).get("results") or []
    browse_id = (section or {}).get("browseId")
    params = (section or {}).get("params")
    if browse_id and params:
        try:
            items = client.get_artist_albums(browse_id, params, limit=None) or []
        except Exception as e:
            logger.debug("fetching the artist's %s failed: %s", "singles" if singles_section else "albums", e)
    albums: list[Playlist] = []
    seen: set[str] = set()
    for item in items:
        album_id = item.get("browseId")
        if not album_id or album_id in seen:
            continue
        seen.add(album_id)
        albums.append(to_album(album_id, item, page_artist, singles_section=singles_section))
    return albums


def _albums(client: YTMusic, artist: dict, page_artist: list[PlaylistArtist]) -> list[Playlist]:
    # Both sections asked at once — each is a request of its own.
    with ThreadPoolExecutor(max_workers=2) as pool:
        albums = pool.submit(_section_albums, client, artist.get("albums"), page_artist, singles_section=False)
        singles = pool.submit(_section_albums, client, artist.get("singles"), page_artist, singles_section=True)
        merged = albums.result() + singles.result()
    unique: list[Playlist] = []
    seen: set[str] = set()
    for playlist in merged:
        if playlist.id in seen:
            continue
        seen.add(playlist.id)
        unique.append(playlist)
    # The latest first (docs/protocol.md §6); a yearless album counts as 0
    # and lands at the end. Stable, so YouTube's own order holds within a
    # year.
    unique.sort(key=lambda p: p.year or 0, reverse=True)
    return unique


def _popular(
    artist_id: str, name: str, artist: dict, photo: str | None, large_photo: str | None
) -> Playlist | None:
    songs = artist.get("songs") or {}
    if not songs.get("results") and not songs.get("browseId"):
        # No songs section at all — the API sometimes leaves it out.
        return None
    # The songs shelf is a playlist of YouTube's own when it has an id;
    # "artist:<id>" serves it otherwise (see catalog._artist_tracks).
    return Playlist(
        id=songs.get("browseId") or f"{ARTIST_ID_PREFIX}{artist_id}",
        # The artist's own name: opening the list makes it the active
        # playlist, and this is the title it plays under.
        title=name,
        trackCount=len(songs.get("results") or []),
        kind="artistTracks",
        coverUrl=photo,
        largeCoverUrl=large_photo,
    )


def _header_thumbnails(header: dict, key: str) -> list[dict]:
    thumbnail = (header.get(key) or {}).get("musicThumbnailRenderer") or {}
    return (thumbnail.get("thumbnail") or {}).get("thumbnails") or []


def _channel(client: YTMusic, channel_id: str) -> ArtistDetails:
    # The page of a channel that isn't an artist's, its videos as the popular
    # tracks. Asked for as it is: get_user() leaves the picture out. No such
    # channel is a page without a header, so a KeyError here too.
    page = client._send_request("browse", {"browseId": channel_id})
    header = page["header"]["musicVisualHeaderRenderer"]
    name = "".join(run.get("text") or "" for run in header["title"]["runs"]).strip()
    # The wide picture, as an artist's page has; the avatar if there's none.
    thumbnails = _header_thumbnails(header, "thumbnail") or _header_thumbnails(header, "foregroundThumbnail")
    photo = _photo({"thumbnails": thumbnails})
    large_photo = _large_photo_url(thumbnails)
    sections = page["contents"]["singleColumnBrowseResultsRenderer"]["tabs"][0]["tabRenderer"]["content"][
        "sectionListRenderer"
    ]["contents"]
    videos = client.parser.parse_channel_contents(sections).get("videos") or {}
    return ArtistDetails(
        id=channel_id,
        name=name,
        links=[],
        albums=[],
        similar=[],
        coverUrl=photo,
        largeCoverUrl=large_photo,
        webUrl=f"https://music.youtube.com/channel/{channel_id}",
        # Without the shelf's own id, which is the channel's: list_tracks()
        # serves them for "artist:<id>" (see catalog._artist_tracks).
        popular=_popular(channel_id, name, {"songs": {"results": videos.get("results")}}, photo, large_photo),
    )


async def get_artist(client: YTMusic, artist_id: str) -> dict:
    # An empty id has nowhere to go (docs/protocol.md §7.1) — and isn't
    # worth a request YouTube only answers an error to.
    if not artist_id:
        raise LookupError(artist_id)

    def fetch() -> ArtistDetails:
        try:
            artist = client.get_artist(artist_id)
        except (KeyError, IndexError):
            # ytmusicapi's parser walks into nothing on a page that isn't an
            # artist's: a plain channel's, or none at all. Anything else — the
            # network, YouTube itself — is not "no such artist", so it
            # propagates to the server's own error handling.
            try:
                return _channel(client, artist_id)
            except (KeyError, IndexError):
                raise LookupError(artist_id) from None
        name = artist.get("name") or ""
        photo = _photo(artist)
        large_photo = _large_photo_url(artist.get("thumbnails"))
        return ArtistDetails(
            id=artist_id,
            name=name,
            links=_links(artist),
            albums=_albums(client, artist, [PlaylistArtist(id=artist_id, name=name)]),
            similar=_similar(artist),
            coverUrl=photo,
            largeCoverUrl=large_photo,
            description=artist.get("description") or None,
            # As YouTube writes it: "29.1M".
            listeners=artist.get("monthlyListeners") or None,
            webUrl=f"https://music.youtube.com/channel/{artist_id}",
            popular=_popular(artist_id, name, artist, photo, large_photo),
        )

    return (await asyncio.to_thread(fetch)).to_dict()
