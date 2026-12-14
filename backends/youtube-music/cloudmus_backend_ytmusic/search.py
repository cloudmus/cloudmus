"""catalog.search (docs/protocol.md §7.1): a request for each kind, as without a
filter YouTube gives only three of each. Videos (uploads that are no release
of the service, so no song) come after the songs, marked."""
from __future__ import annotations

import asyncio
import logging
from concurrent.futures import ThreadPoolExecutor

from ytmusicapi import YTMusic

from rpc_common.generated.models import SavedArtist, SearchResult

from .catalog import _album_artists, _cover_url, to_album, to_track

logger = logging.getLogger(__name__)

_VIDEOS = 10


async def search(client: YTMusic, query: str) -> dict:
    if not query.strip():
        return SearchResult(artists=[], albums=[], tracks=[]).to_dict()

    def fetch() -> SearchResult:
        with ThreadPoolExecutor(max_workers=3) as pool:
            futures = {
                kind: pool.submit(client.search, query, filter=kind, limit=20)
                for kind in ("songs", "albums", "artists", "videos")
            }
            results: dict[str, list] = {}
            errors: dict[str, Exception] = {}
            for kind, future in futures.items():
                try:
                    results[kind] = future.result() or []
                except Exception as e:
                    # The type alone: the text may hold the query.
                    logger.debug("search %s failed: %s", kind, type(e).__name__)
                    errors[kind] = e
        if not results:
            raise next(iter(errors.values()))

        tracks = []
        seen_tracks: set[str] = set()
        for item in results.get("songs", []):
            video_id = (item or {}).get("videoId")
            if not video_id or video_id in seen_tracks:
                continue
            if item.get("isAvailable") is False:
                continue
            seen_tracks.add(video_id)
            tracks.append(to_track(item))

        # Only what the songs lack, and the best few: uploads are many.
        for item in results.get("videos", [])[:_VIDEOS]:
            video_id = (item or {}).get("videoId")
            if not video_id or video_id in seen_tracks:
                continue
            seen_tracks.add(video_id)
            tracks.append(to_track(item, video=True))

        albums = []
        seen_albums: set[str] = set()
        for item in results.get("albums", []):
            browse_id = (item or {}).get("browseId")
            title = (item or {}).get("title")
            if not browse_id or not title or browse_id in seen_albums:
                continue
            seen_albums.add(browse_id)
            albums.append(to_album(browse_id, item, _album_artists(item.get("artists"))))

        artists = []
        seen_artists: set[str] = set()
        for item in results.get("artists", []):
            browse_id = (item or {}).get("browseId")
            name = (item or {}).get("artist")
            if not browse_id or not name or browse_id in seen_artists:
                continue
            seen_artists.add(browse_id)
            artists.append(SavedArtist(id=browse_id, name=name, coverUrl=_cover_url(item.get("thumbnails"))))

        return SearchResult(artists=artists, albums=albums, tracks=tracks)

    return (await asyncio.to_thread(fetch)).to_dict()
