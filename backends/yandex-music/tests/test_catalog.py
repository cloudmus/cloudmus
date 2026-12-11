from types import SimpleNamespace

import pytest

from rpc_common.generated.models import Playlist, SavedArtist

from cloudmus_backend_yandex import catalog, server


@pytest.fixture(autouse=True)
def _fresh_like_cache(monkeypatch):
    # catalog.likes is module state — never let one test's cache leak into another.
    monkeypatch.setattr(catalog, "likes", catalog.LikeCache())
    monkeypatch.setattr(catalog, "membership", catalog.PlaylistMembership())


def test_saved_browsing_is_declared():
    # The front calls catalog.listSaved / setSaved only once it sees these.
    assert server.CAPABILITIES["browse"]["savedArtists"] is True
    assert server.CAPABILITIES["browse"]["savedAlbums"] is True


def _artist(id=1, name="Artist"):
    return SimpleNamespace(id=id, name=name)


def _album(id=10, title="Album", cover_uri="avatars.yandex.net/get-music-content/abc/%%"):
    return SimpleNamespace(id=id, title=title, cover_uri=cover_uri)


def _track(track_id="123", title="Song", artists=None, albums=None, duration_ms=200000, cover_uri=None, explicit=False):
    return SimpleNamespace(
        track_id=track_id,
        title=title,
        artists=artists if artists is not None else [_artist()],
        albums=albums if albums is not None else [_album()],
        duration_ms=duration_ms,
        cover_uri=cover_uri,
        explicit=explicit,
    )


def test_to_track_maps_fields():
    t = catalog.to_track(_track())
    assert t.id == "123"
    assert t.title == "Song"
    assert t.artists[0].name == "Artist"
    assert t.album.title == "Album"
    assert t.album.coverUrl == "https://avatars.yandex.net/get-music-content/abc/400x400"
    assert t.durationMs == 200000


def test_to_track_handles_missing_album_and_cover():
    t = catalog.to_track(_track(albums=[], cover_uri=None))
    assert t.album is None
    assert t.coverUrl is None


def test_to_track_liked_defaults_unset_but_can_be_forced_true():
    # yandex_music's Track has no liked attribute of its own — list_liked()
    # passes liked=True explicitly since every track it returns came from
    # users_likes_tracks() (see catalog.py's to_track docstring).
    assert catalog.to_track(_track()).liked is None
    assert catalog.to_track(_track(), liked=True).liked is True


def _likes_client(liked_ids, disliked_ids):
    return SimpleNamespace(
        users_likes_tracks=lambda: SimpleNamespace(tracks_ids=liked_ids),
        users_dislikes_tracks=lambda: SimpleNamespace(tracks_ids=disliked_ids),
    )


def test_to_track_annotates_liked_and_disliked_from_the_account_cache():
    # Lists carry "trackId:albumId"; a Track's own id may be bare.
    catalog.likes.load(_likes_client(["123:10"], ["456:11"]))
    liked = catalog.to_track(_track(track_id="123"))
    disliked = catalog.to_track(_track(track_id="456:11"))
    neither = catalog.to_track(_track(track_id="789"))
    assert (liked.liked, liked.disliked) == (True, False)
    assert (disliked.liked, disliked.disliked) == (False, True)
    assert (neither.liked, neither.disliked) == (False, False)


def test_like_cache_feedback_updates_cross_clear():
    catalog.likes.load(_likes_client([], ["123"]))
    catalog.likes.set_liked("123", True)
    t = catalog.to_track(_track(track_id="123"))
    assert (t.liked, t.disliked) == (True, False)
    catalog.likes.set_disliked("123", True)
    t = catalog.to_track(_track(track_id="123"))
    assert (t.liked, t.disliked) == (False, True)


def test_like_cache_survives_a_failing_dislikes_fetch():
    def broken():
        raise RuntimeError("nope")

    client = SimpleNamespace(users_likes_tracks=lambda: SimpleNamespace(tracks_ids=["1"]), users_dislikes_tracks=broken)
    catalog.likes.load(client)
    assert catalog.likes.liked == {"1"} and catalog.likes.disliked == set()


def test_to_playlist_maps_fields():
    p = catalog.to_playlist(SimpleNamespace(playlist_id="1:3", title="My Playlist", track_count=42))
    d = p.to_dict()
    # The account's own playlists are editable (docs/protocol.md §7.6).
    assert d == {"id": "1:3", "title": "My Playlist", "trackCount": 42, "kind": "playlist", "editable": True}


def test_to_playlist_falls_back_to_untitled():
    p = catalog.to_playlist(SimpleNamespace(playlist_id="1:3", title=None, track_count=0))
    assert p.title == "(untitled)"


def test_to_playlist_cover_prefers_the_playlists_own_picture():
    cover = SimpleNamespace(uri="img/own/%%", items_uri=["img/first-album/%%"])
    p = SimpleNamespace(playlist_id="1:3", title="T", track_count=1, cover=cover, og_image="img/og/%%")
    assert catalog.to_playlist(p).coverUrl == "https://img/own/400x400"


def test_to_playlist_cover_falls_back_to_the_mosaics_first_album():
    cover = SimpleNamespace(uri=None, items_uri=["img/first-album/%%"])
    p = SimpleNamespace(playlist_id="1:3", title="T", track_count=1, cover=cover, og_image="")
    assert catalog.to_playlist(p).coverUrl == "https://img/first-album/400x400"


def _generated(type_, title, playlist_id, ready=True):
    data = SimpleNamespace(playlist_id=playlist_id, title=title, track_count=20, description="Для вас")
    return SimpleNamespace(type=type_, ready=ready, data=data)


def test_personal_playlists_are_read_only_and_only_the_daily_one_is_featured():
    feed = SimpleNamespace(generated_playlists=[
        _generated("playlistOfTheDay", "Плейлист дня", "503:26"),
        _generated("neverHeard", "Дежавю", "692:29"),
        _generated("missedLikes", "Тайник", "460:10", ready=False),
    ])
    playlists = catalog._personal_playlists(feed)
    assert [(p.id, p.featured, p.editable) for p in playlists] == [("503:26", True, False), ("692:29", None, False)]


def _station(type_, tag, name, full_image_url="img/full/%%"):
    station = SimpleNamespace(id=SimpleNamespace(type=type_, tag=tag), name=name,
                              full_image_url=full_image_url, icon=None)
    return SimpleNamespace(station=station)


def test_stations_carry_their_image():
    dashboard = SimpleNamespace(stations=[_station("genre", "pop", "Поп")])
    stations = catalog._stations(dashboard)
    assert [s.to_dict() for s in stations] == [{
        "id": "genre:pop",
        "title": "Поп",
        "coverUrl": "https://img/full/400x400",
        "trackCount": 0,
        "kind": "radioStation",
    }]


class _ListClient:
    def users_playlists_list(self):
        return [SimpleNamespace(playlist_id="1:3", title="Mine", track_count=1)]

    def users_likes_tracks(self):
        return SimpleNamespace(tracks_ids=["1:2"])

    def users_dislikes_tracks(self):
        return SimpleNamespace(tracks_ids=[])

    def rotor_stations_dashboard(self):
        return SimpleNamespace(stations=[
            _station("user", "onyourwave", "Моя волна", full_image_url="img/wave/%%"),
            _station("genre", "pop", "Поп"),
        ])

    def users_playlists(self, kind, user_id=None):
        assert kind == catalog.LIKES_PLAYLIST_KIND
        return SimpleNamespace(cover=SimpleNamespace(uri="img/likes/%%", items_uri=None), og_image=None)

    def feed(self):
        return SimpleNamespace(generated_playlists=[_generated("playlistOfTheDay", "Плейлист дня", "503:26")])


@pytest.mark.asyncio
async def test_list_playlists_orders_wave_liked_stations_personal_then_own():
    playlists = (await catalog.list_playlists(_ListClient()))["playlists"]
    assert [p["id"] for p in playlists] == [catalog.WAVE_STATION_ID, catalog.LIKED_PLAYLIST_ID, "genre:pop", "503:26", "1:3"]
    assert [p["id"] for p in playlists if p.get("featured")] == [catalog.WAVE_STATION_ID, catalog.LIKED_PLAYLIST_ID, "503:26"]


@pytest.mark.asyncio
async def test_list_playlists_wave_and_liked_get_yandexs_own_covers():
    playlists = (await catalog.list_playlists(_ListClient()))["playlists"]
    assert playlists[0]["coverUrl"] == "https://img/wave/400x400"
    assert playlists[1]["coverUrl"] == "https://img/likes/400x400"


@pytest.mark.asyncio
async def test_list_playlists_survives_failing_stations_and_feed():
    class _Failing(_ListClient):
        def rotor_stations_dashboard(self):
            raise RuntimeError("blip")

        def feed(self):
            raise RuntimeError("blip")

        def users_playlists(self, kind, user_id=None):
            raise RuntimeError("blip")

    playlists = (await catalog.list_playlists(_Failing()))["playlists"]
    assert [p["id"] for p in playlists] == [catalog.WAVE_STATION_ID, catalog.LIKED_PLAYLIST_ID, "1:3"]
    assert "coverUrl" not in playlists[0] and "coverUrl" not in playlists[1]


# --- editing playlists ---


class _EditClient:
    """Fake yandex_music client: two own playlists, insert/delete recorded."""

    def __init__(self):
        self.playlists = {
            3: SimpleNamespace(playlist_id="1:3", kind=3, revision=7, track_count=2,
                               tracks=[SimpleNamespace(id="10"), SimpleNamespace(id="20")]),
            5: SimpleNamespace(playlist_id="1:5", kind=5, revision=2, track_count=1,
                               tracks=[SimpleNamespace(id="20")]),
        }
        self.inserted = []
        self.deleted = []

    def users_playlists_list(self):
        return list(self.playlists.values())

    def users_playlists(self, kind, user_id=None):
        if isinstance(kind, list):
            return [self.playlists[k] for k in kind]
        return self.playlists[int(kind)]

    def tracks(self, ids):
        return [SimpleNamespace(albums=[SimpleNamespace(id=99)])]

    def users_playlists_insert_track(self, kind, track_id, album_id, at=0, revision=1):
        self.inserted.append((kind, track_id, album_id, at, revision))
        return SimpleNamespace(track_count=self.playlists[kind].track_count + 1)

    def users_playlists_delete_track(self, kind, from_, to, revision=1):
        self.deleted.append((kind, from_, to, revision))
        return SimpleNamespace(track_count=self.playlists[kind].track_count - 1)


@pytest.mark.asyncio
async def test_get_track_playlists_lists_own_playlists_containing_the_track():
    client = _EditClient()
    assert (await catalog.get_track_playlists(client, "20:777"))["playlistIds"] == ["1:3", "1:5"]
    assert (await catalog.get_track_playlists(client, "10"))["playlistIds"] == ["1:3"]
    assert (await catalog.get_track_playlists(client, "30"))["playlistIds"] == []


@pytest.mark.asyncio
async def test_add_to_playlist_appends_at_current_revision_and_updates_membership():
    client = _EditClient()
    await catalog.get_track_playlists(client, "30")  # loads the cache
    result = await catalog.add_to_playlist(client, "1:5", "30:444")
    assert client.inserted == [(5, "30", "444", 1, 2)]  # at=track_count, revision
    assert result == {"trackCount": 2}
    assert (await catalog.get_track_playlists(client, "30"))["playlistIds"] == ["1:5"]


@pytest.mark.asyncio
async def test_add_to_playlist_looks_up_the_album_when_the_id_has_none():
    client = _EditClient()
    await catalog.add_to_playlist(client, "1:3", "30")
    assert client.inserted[0][2] == "99"


@pytest.mark.asyncio
async def test_remove_from_playlist_deletes_its_first_occurrence():
    client = _EditClient()
    await catalog.get_track_playlists(client, "20")
    result = await catalog.remove_from_playlist(client, "1:3", "20:777")
    assert client.deleted == [(3, 1, 2, 7)]  # [index, index + 1) at revision 7
    assert result == {"trackCount": 1}
    assert (await catalog.get_track_playlists(client, "20"))["playlistIds"] == ["1:5"]


@pytest.mark.asyncio
async def test_remove_from_playlist_raises_for_a_track_not_in_it():
    with pytest.raises(LookupError):
        await catalog.remove_from_playlist(_EditClient(), "1:5", "10")


# --- an artist's popular tracks and an album (docs/protocol.md §7.1) ---


def _full_album(id=10, title="Album", **overrides):
    # Everything to_album() and the album branch of list_tracks() read.
    album = SimpleNamespace(
        id=id,
        title=title,
        version=None,
        year=2020,
        original_release_year=None,
        type="album",
        track_count=99,  # the metadata count can lag behind the volumes
        description=None,
        short_description=None,
        cover_uri="img/album/%%",
        og_image=None,
        artists=[_artist()],
        error=None,
        volumes=[],
    )
    for key, value in overrides.items():
        setattr(album, key, value)
    return album


class _TrackSourcesClient:
    """Fake yandex_music client answering artists_tracks and albums_with_tracks."""

    def __init__(self, artist_tracks=None, album=None):
        self.artist_tracks = artist_tracks
        self.album = album

    def artists_tracks(self, artist_id, page=0, page_size=20):
        return SimpleNamespace(tracks=self.artist_tracks)

    def albums_with_tracks(self, album_id):
        return self.album

    def users_likes_tracks(self):
        return SimpleNamespace(tracks_ids=[])

    def users_dislikes_tracks(self):
        return SimpleNamespace(tracks_ids=[])


@pytest.mark.asyncio
async def test_list_tracks_serves_an_artists_popular_tracks():
    client = _TrackSourcesClient(artist_tracks=[_track(track_id="123")])
    result = await catalog.list_tracks(client, "artist:1")
    assert [t["id"] for t in result["tracks"]] == ["123"]
    assert "playlist" not in result


@pytest.mark.asyncio
async def test_list_tracks_artist_id_must_be_numeric():
    with pytest.raises(LookupError):
        await catalog.list_tracks(_TrackSourcesClient(), "artist:playlistish")


@pytest.mark.asyncio
async def test_list_tracks_serves_an_album_with_its_volumes_flattened():
    disc_one = _track(track_id="101", title="One", albums=[])
    disc_two = _track(track_id="102", title="Two", albums=[])
    album = _full_album(
        version="Deluxe",
        year=2021,
        type="single",
        description="Deluxe description",
        volumes=[[disc_one], [disc_two]],
    )
    client = _TrackSourcesClient(album=album)

    result = await catalog.list_tracks(client, "10")

    assert [t["title"] for t in result["tracks"]] == ["One", "Two"]
    # Tracks the album's own list doesn't name the album on still get it —
    # to_track() builds the track's album and web url from it.
    assert all(t["album"]["id"] == "10" for t in result["tracks"])
    # What is actually listed, not album.track_count.
    assert result["playlist"] == {
        "id": "10",
        "title": "Album (Deluxe)",
        "description": "Deluxe description",
        "coverUrl": "https://img/album/400x400",
        "largeCoverUrl": "https://img/album/1000x1000",
        "trackCount": 2,
        "kind": "album",
        "coverIcon": "album",
        "artists": [{"id": "1", "name": "Artist"}],
        "year": 2021,
        "releaseType": "single",
    }


@pytest.mark.asyncio
async def test_list_tracks_album_uses_original_release_year_when_no_year():
    album = _full_album(year=None, original_release_year=1999, type=None, artists=[])
    result = await catalog.list_tracks(_TrackSourcesClient(album=album), "10")
    assert result["playlist"]["year"] == 1999
    assert result["playlist"]["releaseType"] == "album"
    assert "artists" not in result["playlist"]


@pytest.mark.asyncio
async def test_list_tracks_unknown_album():
    with pytest.raises(LookupError):
        await catalog.list_tracks(_TrackSourcesClient(album=None), "10")
    with pytest.raises(LookupError):
        await catalog.list_tracks(_TrackSourcesClient(album=_full_album(error="not-found")), "10")


@pytest.mark.asyncio
async def test_list_tracks_a_bare_non_numeric_id_is_not_a_playlist():
    # A bare id is an album's; only "<uid>:<kind>" is a playlist now.
    with pytest.raises(LookupError):
        await catalog.list_tracks(_TrackSourcesClient(), "playlistish")


# --- saved artists and albums (docs/protocol.md §7.1) ---


def _saved_artist(id=1, name="Artist", error=None):
    # Everything _photo() and list_saved() read off a liked artist.
    return SimpleNamespace(
        id=id,
        name=name,
        error=error,
        cover=SimpleNamespace(uri="img/artist/%%"),
        og_image=None,
        op_image=None,
    )


def _like(timestamp=None, artist=None, album=None):
    return SimpleNamespace(timestamp=timestamp, artist=artist, album=album)


class _SavedClient:
    """Fake yandex_music client answering the two likes lists."""

    def __init__(self, artist_likes=(), album_likes=()):
        self.artist_likes = list(artist_likes)
        self.album_likes = list(album_likes)

    def users_likes_artists(self):
        return self.artist_likes

    def users_likes_albums(self, rich=True):
        assert rich  # without it the likes carry ids only, no payloads
        return self.album_likes


@pytest.mark.asyncio
async def test_list_saved_maps_artists_and_albums():
    result = await catalog.list_saved(
        _SavedClient(
            artist_likes=[_like(timestamp="2024-01-02T03:04:05+00:00", artist=_saved_artist())],
            album_likes=[_like(timestamp="2024-01-02T03:04:05+00:00", album=_full_album())],
        )
    )
    # The shapes the front hands to its models.
    artists = [SavedArtist.from_dict(a) for a in result["artists"]]
    albums = [Playlist.from_dict(a) for a in result["albums"]]
    assert [(a.id, a.name, a.coverUrl) for a in artists] == [
        ("1", "Artist", "https://img/artist/400x400")
    ]
    assert [(p.id, p.title, p.kind) for p in albums] == [("10", "Album", "album")]
    assert albums[0].coverUrl == "https://img/album/400x400"
    assert albums[0].largeCoverUrl == "https://img/album/1000x1000"


@pytest.mark.asyncio
async def test_list_saved_orders_by_timestamp_latest_first():
    # The API answers in whatever order it likes; the likes themselves
    # say when each was saved.
    likes = [
        _like(timestamp="2023-05-05T10:00:00+00:00", artist=_saved_artist(id=1)),
        _like(timestamp="2024-01-02T03:04:05+00:00", artist=_saved_artist(id=2)),
        _like(artist=_saved_artist(id=3)),  # no timestamp — last, API order
        _like(timestamp="not a date", artist=_saved_artist(id=4)),  # unreadable — likewise
        _like(timestamp="2023-05-05T10:00:00+00:00", artist=_saved_artist(id=5)),  # a tie: API order
    ]
    result = await catalog.list_saved(_SavedClient(artist_likes=likes))
    assert [a["id"] for a in result["artists"]] == ["2", "1", "5", "3", "4"]


@pytest.mark.asyncio
async def test_list_saved_skips_empty_and_error_likes():
    result = await catalog.list_saved(
        _SavedClient(
            artist_likes=[
                _like(artist=None),  # the payload didn't come
                _like(artist=_saved_artist(error="not-found")),  # the artist is gone
                _like(artist=_saved_artist(id=None)),
                _like(artist=_saved_artist(id=7)),
            ],
            album_likes=[
                _like(album=None),
                _like(album=_full_album(error="not-found")),
                _like(album=_full_album(id=11)),
            ],
        )
    )
    assert [a["id"] for a in result["artists"]] == ["7"]
    assert [a["id"] for a in result["albums"]] == ["11"]


@pytest.mark.asyncio
async def test_list_saved_one_request_failing_fails_the_whole_method():
    # A partial list would pass for the complete one, and the front would
    # drop what it kept of the kind that failed.

    class _FailingAlbums(_SavedClient):
        def users_likes_albums(self, rich=True):
            raise RuntimeError("blip")

    class _FailingArtists(_SavedClient):
        def users_likes_artists(self):
            raise RuntimeError("blip")

    for client in (_FailingAlbums(artist_likes=[_like(artist=_saved_artist())]),
                   _FailingArtists(album_likes=[_like(album=_full_album())])):
        with pytest.raises(RuntimeError):
            await catalog.list_saved(client)


class _SetSavedClient:
    """Fake yandex_music client: the four like actions, recorded."""

    def __init__(self, result=True):
        self.result = result
        self.calls = []

    def users_likes_artists_add(self, ids, user_id=None):
        self.calls.append(("artists_add", ids))
        return self.result

    def users_likes_artists_remove(self, ids, user_id=None):
        self.calls.append(("artists_remove", ids))
        return self.result

    def users_likes_albums_add(self, ids, user_id=None):
        self.calls.append(("albums_add", ids))
        return self.result

    def users_likes_albums_remove(self, ids, user_id=None):
        self.calls.append(("albums_remove", ids))
        return self.result


@pytest.mark.asyncio
@pytest.mark.parametrize(
    "kind,saved,expected",
    [
        ("artist", True, ("artists_add", "5")),
        ("artist", False, ("artists_remove", "5")),
        ("album", True, ("albums_add", "5")),
        ("album", False, ("albums_remove", "5")),
    ],
)
async def test_set_saved_calls_the_matching_like_action(kind, saved, expected):
    client = _SetSavedClient()
    assert await catalog.set_saved(client, kind, "5", saved) == {}
    assert client.calls == [expected]


@pytest.mark.asyncio
async def test_set_saved_rejects_a_non_numeric_id():
    with pytest.raises(LookupError):
        await catalog.set_saved(_SetSavedClient(), "artist", "artist:1", True)


@pytest.mark.asyncio
async def test_set_saved_a_refused_change_is_an_error_not_silence():
    # The API answered but didn't do it — the front must not be left
    # believing its save took.
    with pytest.raises(RuntimeError):
        await catalog.set_saved(_SetSavedClient(result=False), "album", "5", True)


def test_playlists_and_albums_carry_a_large_cover():
    p = catalog.to_playlist(
        SimpleNamespace(
            playlist_id="1:3",
            title="T",
            track_count=1,
            cover=SimpleNamespace(uri="img/own/%%", items_uri=None),
            og_image=None,
        )
    )
    assert p.coverUrl == "https://img/own/400x400"
    assert p.largeCoverUrl == "https://img/own/1000x1000"
    # No picture of its own: the mosaic's first album stands in, large too.
    p = catalog.to_playlist(
        SimpleNamespace(
            playlist_id="1:3",
            title="T",
            track_count=1,
            cover=SimpleNamespace(uri=None, items_uri=["img/first-album/%%"]),
            og_image="",
        )
    )
    assert (p.coverUrl, p.largeCoverUrl) == (
        "https://img/first-album/400x400",
        "https://img/first-album/1000x1000",
    )

