"""catalog.search (docs/protocol.md §7.1): one request, which answers with the
first page of every kind at once."""
from __future__ import annotations

import asyncio

from yandex_music import Client

from rpc_common.generated.models import SearchResult

from . import catalog
from .catalog import to_album, to_saved_artist, to_track


async def search(client: Client, query: str) -> dict:
    if not query.strip():
        return SearchResult(artists=[], albums=[], tracks=[]).to_dict()

    def fetch() -> SearchResult:
        result = client.search(query, type_="all")
        if result is None:
            return SearchResult(artists=[], albums=[], tracks=[])

        artists = []
        seen_artists: set[str] = set()
        block = getattr(result, "artists", None)
        for item in (getattr(block, "results", None) or []):
            artist = to_saved_artist(item)
            if artist is None or not artist.name or artist.id in seen_artists:
                continue
            seen_artists.add(artist.id)
            artists.append(artist)

        albums = []
        seen_albums: set[str] = set()
        block = getattr(result, "albums", None)
        for item in (getattr(block, "results", None) or []):
            if getattr(item, "id", None) is None:
                continue
            album = to_album(item)
            if not album.id or album.id in seen_albums:
                continue
            seen_albums.add(album.id)
            albums.append(album)

        tracks = []
        seen_tracks: set[str] = set()
        block = getattr(result, "tracks", None)
        # Only marks the tracks: not worth losing what was found.
        catalog._best_effort("likes", lambda: catalog.likes.ensure_loaded(client), None)
        for item in (getattr(block, "results", None) or []):
            if getattr(item, "available", True) is False:
                continue
            track_id = getattr(item, "track_id", None)
            if not track_id or str(track_id) in seen_tracks:
                continue
            seen_tracks.add(str(track_id))
            tracks.append(to_track(item))

        return SearchResult(artists=artists, albums=albums, tracks=tracks)

    return (await asyncio.to_thread(fetch)).to_dict()
