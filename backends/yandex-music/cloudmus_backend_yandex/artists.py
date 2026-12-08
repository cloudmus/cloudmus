"""catalog.getArtist (docs/protocol.md §7.1): an artist's page, assembled
from three requests — brief-info (the page's own blocks: the artist, stats,
similar artists), the paged direct-albums discography and the about-artist
text. Popular tracks aren't fetched here: their playlist is only named
("artist:<id>"), and catalog.list_tracks() serves it."""
from __future__ import annotations

import asyncio
from concurrent.futures import ThreadPoolExecutor
from typing import Optional
from urllib.parse import urlparse

from yandex_music import Album as YAlbum, Artist as YArtist, ArtistAbout, BriefInfo, Client, Stats

from rpc_common.generated.models import ArtistDetails, ArtistLink, Playlist, SimilarArtist

from .catalog import ARTIST_ID_PREFIX, _best_effort, _cover_url, _is_digits, to_album

# One discography page; ten pages of them is a thousand albums — past any
# real discography, so a pager that misreports its total can't loop the
# fetch forever.
ALBUMS_PAGE_SIZE = 100
MAX_ALBUM_PAGES = 10


def _photo(artist: YArtist) -> str | None:
    cover = artist.cover
    return _cover_url((cover.uri if cover is not None else None) or artist.og_image or artist.op_image)


def _listeners(stats: Optional[Stats]) -> str | None:
    count = getattr(stats, "last_month_listeners", None)
    # Grouped with spaces, the way a listener reads a count: 1234567 -> "1 234 567".
    return f"{count:,}".replace(",", " ") if count else None


def _is_wikipedia(url: str) -> bool:
    host = urlparse(url).hostname or ""
    return host == "wikipedia.org" or host.endswith(".wikipedia.org")


# How a social network is called; another goes by its site's name.
SOCIAL_NETWORKS = {
    "facebook": "Facebook", "instagram": "Instagram", "telegram": "Telegram", "tiktok": "TikTok",
    "twitter": "Twitter", "vk": "VK", "youtube": "YouTube",
}


def _link_title(title: str | None, url: str, kind: str, network: str | None) -> str:
    host = (urlparse(url).hostname or url).removeprefix("www.")
    if kind == "wikipedia":
        # There may be one in English and one in the user's language.
        return f"Wikipedia ({host.split('.')[0]})"
    if kind == "social":
        # Yandex titles these with the account's path ("channel/UCX2Zz28...").
        return SOCIAL_NETWORKS.get((network or "").lower()) or SOCIAL_NETWORKS.get(host.split(".")[0]) or host
    return title or host


# Genre codes ("rusrock") -> names to read, asked once; empty until then.
_genre_names: dict[str, str] = {}


def _genres(client: Client, codes: list[str] | None) -> list[str] | None:
    if not codes:
        return None
    if not _genre_names:

        def collect(genres: list) -> None:
            for genre in genres or []:
                if genre.id and genre.title:
                    _genre_names[genre.id] = genre.title
                collect(genre.sub_genres)

        _best_effort("genres", lambda: collect(client.genres()), None)
    # A bare code is nothing to read.
    return [_genre_names[code] for code in codes if code in _genre_names] or None


def _links(artist: YArtist, brief: BriefInfo, about: Optional[ArtistAbout]) -> list[ArtistLink]:
    # Three sources of links in two shapes: artist.links are Link objects,
    # typed official/social; brief's and about's are ArtistLink objects,
    # untyped — those are classified by their domain.
    candidates: list[tuple[Optional[str], Optional[str], Optional[str], Optional[str]]] = []
    for link in artist.links or []:
        candidates.append((link.title, link.href, link.type, link.social_network))
    for link in brief.links or []:
        candidates.append((link.title, link.url, None, None))
    for link in (about.links if about is not None else None) or []:
        candidates.append((link.title, link.url, None, None))
    # Wikipedia, which Yandex keeps in fields of its own instead of among
    # the links: the English page, and the description's source when that
    # source is Wikipedia itself.
    candidates.append((None, artist.en_wikipedia_link, None, None))
    source = artist.description.uri if artist.description is not None else None
    if source is not None and _is_wikipedia(source):
        candidates.append((None, source, None, None))

    links: list[ArtistLink] = []
    seen: set[str] = set()
    for title, url, link_type, network in candidates:
        # Wikipedia's come with the title as it's written: "Queen (band)".
        url = (url or "").replace(" ", "%20")
        if not url or urlparse(url).scheme not in ("http", "https") or url in seen:
            continue
        seen.add(url)
        kind = (
            link_type
            if link_type in ("official", "social")
            else ("wikipedia" if _is_wikipedia(url) else "other")
        )
        links.append(ArtistLink(title=_link_title(title, url, kind, network), url=url, kind=kind))
    return links


def _similar(brief: BriefInfo) -> list[SimilarArtist]:
    similar = []
    for artist in brief.similar_artists or []:
        if artist.id is None:
            continue
        similar.append(SimilarArtist(id=str(artist.id), name=artist.name or "", coverUrl=_photo(artist)))
    return similar


def _albums(albums: list[YAlbum]) -> list[Playlist]:
    unique: list[YAlbum] = []
    seen: set[str] = set()
    for album in albums:
        if album.id is None or str(album.id) in seen:
            continue
        seen.add(str(album.id))
        unique.append(album)
    # The latest first (docs/protocol.md §6); a yearless album counts as 0
    # and lands at the end. Stable, so the API's own order holds within a
    # year.
    unique.sort(key=lambda a: a.year or a.original_release_year or 0, reverse=True)
    return [to_album(a) for a in unique]


def _direct_albums(client: Client, artist_id: str, brief: BriefInfo) -> list[YAlbum]:
    # The whole discography, page by page as the pager counts it; brief's
    # own short album list is the fallback when the paged endpoint can't
    # be reached.
    def paged() -> list[YAlbum]:
        albums: list[YAlbum] = []
        for page in range(MAX_ALBUM_PAGES):
            result = client.artists_direct_albums(
                artist_id, page=page, page_size=ALBUMS_PAGE_SIZE, sort_by="year"
            )
            if result is None:
                break
            albums.extend(result.albums or [])
            total = result.pager.total if result.pager is not None else None
            if len(result.albums) < ALBUMS_PAGE_SIZE or (total is not None and len(albums) >= total):
                break
        return albums

    return _best_effort("artist albums", paged, list(brief.albums or []))


async def get_artist(client: Client, artist_id: str) -> dict:
    # The artist ids this backend hands out (a track's artists, an artist
    # page's similar) are all numeric — anything else is not one of ours,
    # and Yandex would only answer an error to it.
    if not _is_digits(artist_id):
        raise LookupError(artist_id)

    def fetch() -> ArtistDetails:
        # brief-info is required, about and the discography are extras on
        # top of it — asked in parallel, like list_playlists does.
        with ThreadPoolExecutor(max_workers=3) as pool:
            brief_future = pool.submit(client.artists_brief_info, artist_id)
            about_future = pool.submit(_best_effort, "artist about", lambda: client.artists_about(artist_id), None)
            brief = brief_future.result()
            if brief is None or brief.artist is None or brief.artist.error:
                raise LookupError(artist_id)
            albums = pool.submit(_direct_albums, client, artist_id, brief).result()
            about = about_future.result()

        artist = brief.artist
        photo = _photo(artist)
        counts = artist.counts
        return ArtistDetails(
            id=str(artist_id),
            name=artist.name or "",
            links=_links(artist, brief, about),
            albums=_albums(albums),
            similar=_similar(brief),
            coverUrl=photo,
            description=(about.description if about is not None else None)
            or (artist.description.text if artist.description is not None else None),
            genres=_genres(client, artist.genres),
            countries=artist.countries or None,
            listeners=_listeners(brief.stats or (about.stats if about is not None else None)),
            webUrl=f"https://music.yandex.ru/artist/{artist_id}",
            popular=Playlist(
                id=f"{ARTIST_ID_PREFIX}{artist_id}",
                # The artist's own name: opening the list makes it the
                # active playlist, and this is the title it plays under.
                title=artist.name or "",
                trackCount=(counts.tracks if counts is not None else 0) or 0,
                kind="artistTracks",
                coverUrl=photo,
            ),
        )

    return (await asyncio.to_thread(fetch)).to_dict()
