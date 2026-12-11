import logging

import pytest

from rpc_common.generated.models import SearchResult

from cloudmus_backend_ytmusic import search, server


def _song(video_id="v1", title="Song", available=True, with_duration=True):
    item = {
        "videoId": video_id,
        "title": title,
        "artists": [{"id": "UC1", "name": "Artist"}],
        "album": {"id": "MPRE1", "name": "Album"},
        "thumbnails": [{"url": "https://lh3.googleusercontent.com/a=w120-h120-l90-rj", "width": 120, "height": 120}],
        "likeStatus": "INDIFFERENT",
        "isExplicit": False,
        "isAvailable": available,
    }
    if with_duration:
        item["duration_seconds"] = 215
    return item


def _album(browse_id="MPREb_1", title="Album", album_type="Album"):
    return {
        "browseId": browse_id,
        "title": title,
        "type": album_type,
        "year": "2024",
        "artists": [{"id": "UC1", "name": "Artist"}],
        "thumbnails": [{"url": "https://lh3.googleusercontent.com/a=w120-h120-l90-rj", "width": 120, "height": 120}],
    }


def _artist(browse_id="UCa", name="Artist"):
    return {
        "browseId": browse_id,
        "artist": name,
        "thumbnails": [{"url": "https://lh3.googleusercontent.com/a=w120-h120-l90-rj", "width": 120, "height": 120}],
    }


class _Client:
    def __init__(self, songs=None, albums=None, artists=None, fail=None, videos=None):
        self.videos = videos or []
        self.songs = songs or []
        self.albums = albums or []
        self.artists = artists or []
        self.fail = fail or {}
        self.calls = []

    def search(self, query, filter=None, limit=None):
        self.calls.append({"query": query, "filter": filter, "limit": limit})
        if filter in self.fail:
            raise self.fail[filter]
        if filter == "songs":
            return self.songs
        if filter == "albums":
            return self.albums
        if filter == "artists":
            return self.artists
        if filter == "videos":
            return self.videos
        return []


@pytest.mark.asyncio
async def test_search_maps_items_keeps_order_and_asks_four_filters():
    client = _Client(songs=[_song("v1", "S1"), _song("v2", "S2")], albums=[_album("MPREb_1", "A1"), _album("MPREb_2", "A2")], artists=[_artist("UC1", "N1"), _artist("UC2", "N2")])
    result = await search.search(client, "hello")
    SearchResult.from_dict(result)
    assert sorted((c["filter"], c["limit"]) for c in client.calls) == [("albums", 20), ("artists", 20), ("songs", 20), ("videos", 20)]
    assert all(c["query"] == "hello" for c in client.calls)
    assert [t["id"] for t in result["tracks"]] == ["v1", "v2"]
    assert [a["id"] for a in result["albums"]] == ["MPREb_1", "MPREb_2"]
    assert [a["id"] for a in result["artists"]] == ["UC1", "UC2"]
    assert result["tracks"][0]["title"] == "S1"
    assert result["albums"][0]["title"] == "A1"
    assert result["albums"][0]["kind"] == "album"
    assert result["artists"][0]["name"] == "N1"


@pytest.mark.asyncio
async def test_search_skips_missing_ids_unavailable_duplicates_and_maps_types():
    client = _Client(
        songs=[{"title": "NoId"}, _song("v1", "Gone", available=False), _song("v2", "S2"), _song("v2", "S2dup"), _song("v3", "NoDur", with_duration=False)],
        albums=[{"title": "NoId"}, _album("MPREb_1", "A1", "Single"), _album("MPREb_1", "A1dup"), _album("MPREb_2", "EP", "EP")],
        artists=[{"artist": "NoId"}, _artist("UC1", "N1"), _artist("UC1", "N1dup"), {"browseId": "UC2"}],
    )
    result = await search.search(client, "q")
    assert [t["id"] for t in result["tracks"]] == ["v2", "v3"]
    assert result["tracks"][1]["durationMs"] == 0
    assert [(a["id"], a["releaseType"]) for a in result["albums"]] == [("MPREb_1", "single"), ("MPREb_2", "album")]
    assert [a["id"] for a in result["artists"]] == ["UC1"]


@pytest.mark.asyncio
async def test_search_lists_videos_after_the_songs_marked_without_duplicates():
    client = _Client(songs=[_song("v1", "S1")], videos=[_song("v1", "Dup"), {"title": "NoId"}, _song("u1", "Upload"), _song("u2", "Upload2")])
    result = await search.search(client, "q")
    SearchResult.from_dict(result)
    assert [t["id"] for t in result["tracks"]] == ["v1", "u1", "u2"]
    assert "video" not in result["tracks"][0]
    assert [t.get("video") for t in result["tracks"][1:]] == [True, True]


@pytest.mark.asyncio
async def test_search_blank_query_makes_no_request():
    client = _Client(songs=[_song()])
    result = await search.search(client, "  ")
    assert result == {"artists": [], "albums": [], "tracks": []}
    assert client.calls == []


@pytest.mark.asyncio
async def test_search_returns_partial_on_some_failures_and_logs_kind_only(caplog):
    client = _Client(songs=[_song("v1", "S1")], albums=[_album()], fail={"albums": RuntimeError("secret query text")})
    with caplog.at_level(logging.DEBUG, logger="cloudmus_backend_ytmusic.search"):
        result = await search.search(client, "secret query text")
    assert [t["id"] for t in result["tracks"]] == ["v1"]
    assert result["albums"] == []
    assert [a["id"] for a in result["artists"]] == []
    assert any("albums" in r.message and "RuntimeError" in r.message for r in caplog.records)
    assert all("secret query text" not in r.message for r in caplog.records)


@pytest.mark.asyncio
async def test_search_raises_when_all_fail():
    client = _Client(fail={"songs": ValueError("s"), "albums": RuntimeError("a"), "artists": KeyError("r"), "videos": KeyError("v")})
    with pytest.raises(ValueError):
        await search.search(client, "q")


def test_search_capability_is_declared():
    assert server.CAPABILITIES["browse"]["search"] is True


@pytest.mark.asyncio
async def test_search_is_answered_by_the_server(monkeypatch):
    monkeypatch.setattr(server.client_module, "get_client", lambda: _Client(artists=[_artist("UC1")]))
    result = await server.build_server()._handlers["catalog.search"]({"query": "q"}, 1)
    assert [a["id"] for a in result["artists"]] == ["UC1"]
