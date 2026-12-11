from types import SimpleNamespace

import pytest

from rpc_common.generated.models import SearchResult

from cloudmus_backend_yandex import catalog, search, server


@pytest.fixture(autouse=True)
def _fresh_like_cache(monkeypatch):
    monkeypatch.setattr(catalog, "likes", catalog.LikeCache())


def _artist(id=1, name="Artist"):
    return SimpleNamespace(id=id, name=name, cover=SimpleNamespace(uri="img/a/%%"), og_image=None, op_image=None, error=None)


def _album(id=10, title="Album", cover_uri="img/al/%%"):
    return SimpleNamespace(id=id, title=title, version=None, cover_uri=cover_uri, og_image=None, track_count=3,
                           description=None, short_description=None, artists=[_artist()], year=2024, original_release_year=None, type="album")


def _track(track_id="123:10", title="Song", available=True):
    return SimpleNamespace(track_id=track_id, title=title, artists=[_artist()], albums=[_album()],
                           duration_ms=200000, cover_uri=None, explicit=False, available=available)


class _SearchClient:
    def __init__(self, result, fail_likes=False):
        self.result = result
        self.fail_likes = fail_likes
        self.queries = []

    def search(self, query, type_="all"):
        self.queries.append((query, type_))
        return self.result

    def users_likes_tracks(self):
        if self.fail_likes:
            raise RuntimeError("boom")
        return SimpleNamespace(tracks_ids=[])

    def users_dislikes_tracks(self):
        return SimpleNamespace(tracks_ids=[])


@pytest.mark.asyncio
async def test_search_maps_items_and_keeps_order():
    client = _SearchClient(SimpleNamespace(
        artists=SimpleNamespace(results=[_artist(1, "A1"), _artist(2, "A2")]),
        albums=SimpleNamespace(results=[_album(10, "Al1"), _album(11, "Al2")]),
        tracks=SimpleNamespace(results=[_track("t1:1", "S1"), _track("t2:1", "S2")]),
    ))
    result = await search.search(client, "hello")
    SearchResult.from_dict(result)
    assert client.queries == [("hello", "all")]
    assert [a["id"] for a in result["artists"]] == ["1", "2"]
    assert [a["title"] for a in result["albums"]] == ["Al1", "Al2"]
    assert [t["id"] for t in result["tracks"]] == ["t1:1", "t2:1"]
    assert result["artists"][0]["name"] == "A1"
    assert result["albums"][0]["kind"] == "album"
    assert result["tracks"][0]["title"] == "S1"


@pytest.mark.asyncio
async def test_search_skips_missing_ids_unavailable_and_duplicates():
    client = _SearchClient(SimpleNamespace(
        artists=SimpleNamespace(results=[_artist(None, "NoId"), _artist(1, "A1"), _artist(1, "A1dup"), SimpleNamespace(id=2, name=None, error=None, cover=None, og_image=None, op_image=None)]),
        albums=SimpleNamespace(results=[SimpleNamespace(id=None, title="NoId"), _album(10, "Al1"), _album(10, "Al1dup")]),
        tracks=SimpleNamespace(results=[_track(None, "NoId"), _track("t1:1", "Gone", available=False), _track("t2:1", "S2"), _track("t2:1", "S2dup")]),
    ))
    result = await search.search(client, "q")
    assert [a["id"] for a in result["artists"]] == ["1"]
    assert [a["id"] for a in result["albums"]] == ["10"]
    assert [t["id"] for t in result["tracks"]] == ["t2:1"]


@pytest.mark.asyncio
async def test_search_handles_none_and_empty_results():
    client = _SearchClient(None)
    result = await search.search(client, "q")
    assert result == {"artists": [], "albums": [], "tracks": []}

    client = _SearchClient(SimpleNamespace(artists=None, albums=None, tracks=None))
    result = await search.search(client, "q")
    assert result == {"artists": [], "albums": [], "tracks": []}


@pytest.mark.asyncio
async def test_search_blank_query_makes_no_request():
    client = _SearchClient(None)
    result = await search.search(client, "   ")
    assert result == {"artists": [], "albums": [], "tracks": []}
    assert client.queries == []


@pytest.mark.asyncio
async def test_search_ignores_like_loading_failure():
    client = _SearchClient(SimpleNamespace(
        artists=SimpleNamespace(results=[]),
        albums=SimpleNamespace(results=[]),
        tracks=SimpleNamespace(results=[_track("t1:1", "S1")]),
    ), fail_likes=True)
    result = await search.search(client, "q")
    assert [t["id"] for t in result["tracks"]] == ["t1:1"]


def test_search_capability_is_declared():
    assert server.CAPABILITIES["browse"]["search"] is True


@pytest.mark.asyncio
async def test_search_is_answered_by_the_server(monkeypatch):
    client = _SearchClient(SimpleNamespace(
        artists=SimpleNamespace(results=[_artist()]), albums=None, tracks=None,
    ))
    monkeypatch.setattr(server.client_module, "get_client", lambda: client)
    result = await server.build_server()._handlers["catalog.search"]({"query": "q"}, 1)
    assert [a["id"] for a in result["artists"]] == ["1"]
