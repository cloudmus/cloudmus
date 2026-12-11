import pytest
import requests
from ytmusicapi import LikeStatus

from rpc_common.generated.models import Playlist, SavedArtist

from cloudmus_backend_ytmusic import catalog, server


def test_saved_browsing_is_declared():
    # The front calls catalog.listSaved / setSaved only once it sees these.
    assert server.CAPABILITIES["browse"]["savedArtists"] is True
    assert server.CAPABILITIES["browse"]["savedAlbums"] is True


def _song(
    videoId="abc",
    title="Song",
    artists=None,
    album=None,
    duration_seconds=200,
    thumbnails=None,
    isExplicit=False,
    likeStatus=None,
    isAvailable=True,
):
    song = {
        "videoId": videoId,
        "title": title,
        "artists": artists if artists is not None else [{"id": "a1", "name": "Artist"}],
        "album": album if album is not None else {"id": "al1", "name": "Album"},
        "duration_seconds": duration_seconds,
        "thumbnails": thumbnails if thumbnails is not None else [{"url": "https://img/low.jpg"}, {"url": "https://img/high.jpg"}],
        "isExplicit": isExplicit,
        "isAvailable": isAvailable,
    }
    if likeStatus is not None:
        song["likeStatus"] = likeStatus
    return song


def test_to_track_maps_fields():
    t = catalog.to_track(_song())
    assert t.id == "abc"
    assert t.title == "Song"
    assert t.artists[0].name == "Artist"
    assert t.album.title == "Album"
    assert t.coverUrl == "https://img/high.jpg"
    assert t.durationMs == 200000
    assert t.webUrl == "https://music.youtube.com/watch?v=abc"


def test_small_album_art_is_asked_for_at_a_larger_size():
    def cover(url):
        return catalog.to_track(_song(thumbnails=[{"url": "https://img/low.jpg"}, {"url": url}])).coverUrl

    art = "https://yt3.googleusercontent.com/AbC-dEf_123"
    assert cover(f"{art}=w120-h120-l90-rj") == f"{art}=w544-h544-l90-rj"
    assert cover("https://lh3.googleusercontent.com/x=w60-h60") == "https://lh3.googleusercontent.com/x=w544-h544"
    # Large enough already, or not a URL that names its size: as it came.
    assert cover(f"{art}=w1200-h1200-l90-rj") == f"{art}=w1200-h1200-l90-rj"
    video = "https://i.ytimg.com/vi/abc/hqdefault.jpg?sqp=-oaymwEW&rs=AMzJL3m"
    assert cover(video) == video
    assert cover("https://music.youtube.com/image/mixart?r=ENgE=w120-h120") == (
        "https://music.youtube.com/image/mixart?r=ENgE=w120-h120"
    )


def test_to_track_handles_missing_album_and_cover():
    t = catalog.to_track(_song(album={}, thumbnails=[]))
    assert t.album is None or t.album.title == ""
    assert t.coverUrl is None


def test_to_track_maps_like_status():
    liked = catalog.to_track(_song(likeStatus="LIKE"))
    assert liked.liked is True
    disliked = catalog.to_track(_song(likeStatus="DISLIKE"))
    assert disliked.liked is False
    unknown = catalog.to_track(_song())
    assert unknown.liked is None


def test_to_playlist_maps_fields():
    p = catalog.to_playlist({"playlistId": "PL1", "title": "My Playlist", "count": 42})
    d = p.to_dict()
    # No "owned" in the entry: not the user's own, so not editable.
    assert d == {"id": "PL1", "title": "My Playlist", "trackCount": 42, "kind": "playlist", "editable": False}


def test_to_playlist_falls_back_to_untitled():
    p = catalog.to_playlist({"playlistId": "PL1", "title": None, "count": 0})
    assert p.title == "(untitled)"


def test_to_playlist_coerces_string_count():
    # get_library_playlists() returns "count" as a numeric-looking string
    # for regular playlists in practice — confirmed against a live account.
    # trackCount must stay a real int (protocol.Playlist.trackCount) or the
    # whole listPlaylists response fails to parse on the Qt side.
    p = catalog.to_playlist({"playlistId": "PL1", "title": "Test", "count": "28"})
    assert p.trackCount == 28
    assert isinstance(p.trackCount, int)


def test_to_playlist_handles_unparseable_count():
    p = catalog.to_playlist({"playlistId": "PL1", "title": "Test", "count": "unknown"})
    assert p.trackCount == 0


def test_to_track_coerces_string_duration():
    t = catalog.to_track(_song(duration_seconds="225"))
    assert t.durationMs == 225000
    assert isinstance(t.durationMs, int)


def test_available_tracks_filters_unavailable_and_missing_video_id():
    songs = [_song(videoId="a"), _song(videoId="b", isAvailable=False), {"title": "no id"}]
    result = catalog._available_tracks(songs)
    assert [s["videoId"] for s in result] == ["a"]


SUPERMIX = "RDTMAK5uy_supermix"
MIX1 = "RDTMAK5uy_mix1"
DISCOVER = "RDTMAK5uy_discover"


def _mix(title, playlist_id, description="A, B, C"):
    return {
        "title": title,
        "playlistId": playlist_id,
        "description": description,
        "thumbnails": [{"url": f"https://img/{playlist_id}-200"}, {"url": f"https://img/{playlist_id}-600"}],
    }


def test_find_mixes_collects_every_personal_mix_across_shelves_once():
    # Confirmed live: the mixes are spread over several shelves, and the
    # same mix can appear on more than one of them.
    home = [
        {"title": "Listen again", "contents": [_mix("My Supermix", SUPERMIX), {"title": "Song", "playlistId": "RDAMVMxyz"}]},
        {"title": "Mixed for you", "contents": [_mix("My Mix 1", MIX1), _mix("My Supermix", SUPERMIX)]},
        {"title": "Fresh finds, old favorites", "contents": [_mix("Discover Mix", DISCOVER)]},
    ]
    assert [m["playlistId"] for m in catalog._find_mixes(home)] == [SUPERMIX, MIX1, DISCOVER]


def test_find_mixes_skips_editorial_playlists_radios_and_non_playlists():
    home = [
        {
            "title": "Party music",
            "contents": [
                {"title": "'80s Pop", "playlistId": "RDCLAK5uy_k1Wu8Q"},
                {"title": "Electronic Mix", "playlistId": "RDATgi"},
                {"title": "Some Artist", "browseId": "UCxyz"},
                None,
            ],
        }
    ]
    assert catalog._find_mixes(home) == []


def test_mix_playlist_shape():
    d = catalog._mix_playlist(_mix("My Mix 1", MIX1, "ABBA, a-ha")).to_dict()
    assert d == {
        "id": MIX1,
        "title": "My Mix 1",
        "description": "ABBA, a-ha",
        "coverUrl": f"https://img/{MIX1}-600",
        "trackCount": 0,
        "kind": "radioStation",
    }


def test_only_supermix_is_featured():
    assert catalog._mix_playlist(_mix("My Supermix", SUPERMIX)).featured is True
    assert catalog._mix_playlist(_mix("My Mix 1", MIX1)).featured is None


class _FakeClient:
    def __init__(self, home, library_playlists, liked_tracks):
        self._home = home
        self._library_playlists = library_playlists
        self._liked_tracks = liked_tracks

    def get_home(self, limit=3):
        return self._home

    def get_library_playlists(self, limit=25):
        return self._library_playlists[:limit]

    def get_liked_songs(self, limit=100):
        return {"tracks": self._liked_tracks[:limit], "trackCount": len(self._liked_tracks)}

    def get_playlist(self, playlist_id, limit=100):
        return {"tracks": self._liked_tracks[:limit]}


@pytest.mark.asyncio
async def test_list_playlists_includes_every_mix_after_liked():
    client = _FakeClient(
        home=[{"title": "Mixed for you", "contents": [_mix("My Mix 1", MIX1), _mix("My Supermix", SUPERMIX)]}],
        library_playlists=[{"playlistId": "PL1", "title": "My Playlist", "count": 1}],
        liked_tracks=[],
    )
    result = await catalog.list_playlists(client)
    assert [(p["id"], p["kind"]) for p in result["playlists"]] == [
        (catalog.LIKED_PLAYLIST_ID, "liked"),
        (MIX1, "radioStation"),
        (SUPERMIX, "radioStation"),
        ("PL1", "playlist"),
    ]


@pytest.mark.asyncio
async def test_list_playlists_liked_takes_youtubes_liked_music_cover_and_replaces_it():
    client = _FakeClient(
        home=[],
        library_playlists=[
            {"playlistId": "LM", "title": "Liked Music", "thumbnails": [{"url": "https://img/liked-576.png"}]},
            {"playlistId": "PL1", "title": "My Playlist", "count": 1},
        ],
        liked_tracks=[],
    )
    playlists = (await catalog.list_playlists(client))["playlists"]
    assert [p["id"] for p in playlists] == [catalog.LIKED_PLAYLIST_ID, "PL1"]
    assert playlists[0]["coverUrl"] == "https://img/liked-576.png"
    assert playlists[0]["featured"] is True


@pytest.mark.asyncio
async def test_list_playlists_omits_mixes_when_get_home_fails():
    class _FailingHomeClient(_FakeClient):
        def get_home(self, limit=3):
            raise RuntimeError("network blip")

    client = _FailingHomeClient(home=None, library_playlists=[], liked_tracks=[])
    result = await catalog.list_playlists(client)  # must not raise
    assert all(p["kind"] != "radioStation" for p in result["playlists"])


@pytest.mark.asyncio
async def test_long_lists_are_whole():
    client = _FakeClient(
        home=[],
        library_playlists=[{"playlistId": f"PL{i}", "title": "t", "count": 1} for i in range(40)],
        liked_tracks=[_song(videoId=f"v{i}") for i in range(575)],
    )
    assert len((await catalog.list_tracks(client, "PL1"))["tracks"]) == 575
    assert len((await catalog.list_liked(client))["tracks"]) == 575
    playlists = (await catalog.list_playlists(client))["playlists"]
    assert len(playlists) == 41
    assert playlists[0]["trackCount"] == 575


@pytest.mark.asyncio
async def test_generated_lists_are_limited():
    client = _FakeClient(home=[], library_playlists=[], liked_tracks=[_song(videoId=f"v{i}") for i in range(575)])
    for playlist_id in (MIX1, "RDAMVMxyz"):
        assert len((await catalog.list_tracks(client, playlist_id))["tracks"]) == catalog.RADIO_TRACKS


# --- editing playlists ---


class _EditClient:
    """Fake YTMusic: one owned and one saved playlist; edits recorded."""

    def __init__(self):
        self.contents = {
            "PLmine": [{"videoId": "a", "setVideoId": "s-a"}, {"videoId": "b", "setVideoId": "s-b"}],
            "PLsaved": [{"videoId": "b"}],
        }
        self.added = []
        self.removed = []

    def get_library_playlists(self, limit=25):
        return [{"playlistId": "PLmine", "owned": True}, {"playlistId": "PLsaved", "owned": False}]

    def get_playlist(self, playlist_id, limit=100):
        tracks = self.contents[playlist_id]
        return {"tracks": list(tracks), "trackCount": len(tracks)}

    def add_playlist_items(self, playlist_id, video_ids, duplicates=False):
        self.added.append((playlist_id, video_ids))
        self.contents[playlist_id] = self.contents[playlist_id] + [{"videoId": v, "setVideoId": "s-" + v} for v in video_ids]
        return {"status": "STATUS_SUCCEEDED"}

    def remove_playlist_items(self, playlist_id, videos):
        self.removed.append((playlist_id, videos))
        return "STATUS_SUCCEEDED"


@pytest.fixture(autouse=True)
def _fresh_membership(monkeypatch):
    monkeypatch.setattr(catalog, "membership", catalog.PlaylistMembership())


def test_only_owned_playlists_are_editable():
    assert catalog.to_playlist({"playlistId": "p", "title": "t", "owned": True}).editable is True
    assert catalog.to_playlist({"playlistId": "p", "title": "t", "owned": False}).editable is False


@pytest.mark.asyncio
async def test_get_track_playlists_only_considers_owned_playlists():
    client = _EditClient()
    assert (await catalog.get_track_playlists(client, "b"))["playlistIds"] == ["PLmine"]
    assert (await catalog.get_track_playlists(client, "z"))["playlistIds"] == []


@pytest.mark.asyncio
async def test_add_then_membership_includes_it():
    client = _EditClient()
    await catalog.get_track_playlists(client, "c")  # loads the cache
    result = await catalog.add_to_playlist(client, "PLmine", "c")
    assert client.added == [("PLmine", ["c"])]
    assert result == {"trackCount": 3}
    assert (await catalog.get_track_playlists(client, "c"))["playlistIds"] == ["PLmine"]


@pytest.mark.asyncio
async def test_remove_uses_the_entrys_set_video_id():
    client = _EditClient()
    result = await catalog.remove_from_playlist(client, "PLmine", "b")
    assert client.removed == [("PLmine", [{"videoId": "b", "setVideoId": "s-b"}])]
    assert result == {"trackCount": 1}


@pytest.mark.asyncio
async def test_remove_raises_for_a_video_not_in_the_playlist():
    with pytest.raises(LookupError):
        await catalog.remove_from_playlist(_EditClient(), "PLmine", "z")


# --- an artist's popular tracks and an album (docs/protocol.md §7.1) ---


MPRE = "MPREb_album"


def _album_track(videoId, title, artists=None, thumbnails=None, isAvailable=True):
    # get_album()'s tracks: the album only as a bare title string, no art
    # of their own (thumbnails null), some without a videoId.
    return {
        "videoId": videoId,
        "title": title,
        "artists": artists if artists is not None else [{"id": "UCa", "name": "Artist"}],
        "album": "Album",
        "thumbnails": thumbnails,
        "isAvailable": isAvailable,
        "duration_seconds": 200,
    }


class _AlbumClient:
    """Fake YTMusic answering get_album; the songs shelf of get_artist."""

    def __init__(self, album=None, songs=None):
        self._album = album
        self._songs = songs

    def get_album(self, browseId):
        return self._album

    def get_artist(self, channel_id):
        return {"songs": {"browseId": None, "results": self._songs}}


@pytest.mark.asyncio
async def test_list_tracks_serves_an_album():
    album = {
        "title": "Album",
        "type": "Album",
        "year": "2017",
        "trackCount": 99,  # the header count can disagree with the tracks
        "description": "The album's description",
        "thumbnails": [{"url": "https://img/album-600"}],
        "artists": [{"id": "UCa", "name": "Artist"}, {"name": "No channel"}],
        "tracks": [
            _album_track("v1", "One"),
            _album_track(None, "No video id"),
            _album_track("v2", "Two", isAvailable=False),
        ],
    }
    client = _AlbumClient(album=album)

    result = await catalog.list_tracks(client, MPRE)

    assert [t["title"] for t in result["tracks"]] == ["One"]
    # Each track carries the album as its own — id and art included, which
    # get_album()'s tracks don't name on their own.
    t = result["tracks"][0]
    assert t["album"] == {"id": MPRE, "title": "Album"}
    assert t["coverUrl"] == "https://img/album-600"
    # What is actually listed, not the header's trackCount.
    assert result["playlist"] == {
        "id": MPRE,
        "title": "Album",
        "description": "The album's description",
        "coverUrl": "https://img/album-600",
        "trackCount": 1,
        "kind": "album",
        "coverIcon": "album",
        "artists": [{"id": "UCa", "name": "Artist"}, {"id": "", "name": "No channel"}],
        "year": 2017,
        "releaseType": "album",
    }


@pytest.mark.asyncio
async def test_list_tracks_album_single_and_dated():
    client = _AlbumClient(album={"title": "Song", "type": "Single", "year": "2019", "tracks": []})
    result = await catalog.list_tracks(client, MPRE)
    assert result["playlist"]["releaseType"] == "single"
    assert result["playlist"]["year"] == 2019


@pytest.mark.asyncio
async def test_list_tracks_album_year_only_when_four_digits():
    client = _AlbumClient(album={"title": "Album", "type": "Album", "year": "2010s", "tracks": []})
    result = await catalog.list_tracks(client, MPRE)
    assert "year" not in result["playlist"]


@pytest.mark.asyncio
async def test_list_tracks_unknown_album():
    class _Missing:
        def get_album(self, browseId):
            raise KeyError("no such album")

    with pytest.raises(LookupError):
        await catalog.list_tracks(_Missing(), MPRE)


@pytest.mark.asyncio
async def test_list_tracks_serves_an_artists_popular_tracks():
    # "artist:<id>" is the popular id get_artist() names when the songs
    # shelf has no playlist of its own.
    songs = [{"videoId": "v1", "title": "Hit", "artists": [{"id": "UCa", "name": "Artist"}], "duration_seconds": 100}]
    result = await catalog.list_tracks(_AlbumClient(songs=songs), "artist:UCa")
    assert [t["id"] for t in result["tracks"]] == ["v1"]
    assert "playlist" not in result


@pytest.mark.asyncio
async def test_list_tracks_empty_artist_id_has_nowhere_to_go():
    with pytest.raises(LookupError):
        await catalog.list_tracks(_AlbumClient(), "artist:")


# --- saved artists and albums (docs/protocol.md §7.1) ---


def _saved_album_item(browseId="MPREb_1", **overrides):
    # get_library_albums()' shape (parse_albums): the album in short.
    item = {
        "browseId": browseId,
        "playlistId": "OLAK5uy_short",
        "title": "Album",
        "type": "Album",
        "year": "2020",
        "artists": [{"id": "UCa", "name": "Artist"}],
        "thumbnails": [{"url": "https://yt3.googleusercontent.com/AbC-dEf_123=w120-h120-l90-rj"}],
    }
    item.update(overrides)
    return item


class _SavedClient:
    """Fake YTMusic answering the two library lists; calls recorded."""

    def __init__(self, library_albums=(), subscriptions=()):
        self._library_albums = list(library_albums)
        self._subscriptions = list(subscriptions)
        self.calls = []

    def get_library_albums(self, limit=25, order=None):
        self.calls.append(("albums", limit, order))
        return list(self._library_albums)

    def get_library_subscriptions(self, limit=25, order=None):
        self.calls.append(("subscriptions", limit, order))
        return list(self._subscriptions)


@pytest.mark.asyncio
async def test_list_saved_asks_for_the_whole_recently_added_lists():
    client = _SavedClient(
        library_albums=[_saved_album_item()],
        subscriptions=[{"browseId": "UCa", "artist": "Artist", "thumbnails": [{"url": "https://img/a-600"}]}],
    )
    result = await catalog.list_saved(client)
    # The library's own "recently added" order is the latest saved first.
    assert client.calls == [
        ("albums", None, "recently_added"),
        ("subscriptions", None, "recently_added"),
    ]
    # The shapes the front hands to its models.
    albums = [Playlist.from_dict(a) for a in result["albums"]]
    artists = [SavedArtist.from_dict(a) for a in result["artists"]]
    assert [(p.id, p.title, p.kind) for p in albums] == [("MPREb_1", "Album", "album")]
    assert albums[0].coverUrl == "https://yt3.googleusercontent.com/AbC-dEf_123=w544-h544-l90-rj"
    assert [(a.id, a.name, a.coverUrl) for a in artists] == [("UCa", "Artist", "https://img/a-600")]


@pytest.mark.asyncio
async def test_list_saved_keeps_the_libraries_own_order_and_strips_mpla():
    # The library answers already ordered; an "MPLA"-prefixed browseId is
    # the same channel a track's artists[] know without the prefix.
    client = _SavedClient(
        subscriptions=[
            {"browseId": "UCa", "artist": "A"},
            {"browseId": "MPLAUCb", "artist": "B"},
            {"artist": "No id"},  # not addressable — skipped
            {"browseId": "UCc", "artist": "C"},
        ]
    )
    result = await catalog.list_saved(client)
    assert [(a["id"], a["name"]) for a in result["artists"]] == [("UCa", "A"), ("UCb", "B"), ("UCc", "C")]


@pytest.mark.asyncio
async def test_list_saved_one_request_failing_fails_the_whole_method():
    # A partial list would pass for the complete one, and the front would
    # drop what it kept of the kind that failed.

    class _FailingAlbums(_SavedClient):
        def get_library_albums(self, limit=25, order=None):
            raise RuntimeError("blip")

    class _FailingSubscriptions(_SavedClient):
        def get_library_subscriptions(self, limit=25, order=None):
            raise RuntimeError("blip")

    for client in (_FailingAlbums(subscriptions=[{"browseId": "UCa", "artist": "A"}]),
                   _FailingSubscriptions(library_albums=[_saved_album_item()])):
        with pytest.raises(RuntimeError):
            await catalog.list_saved(client)


class _SetSavedClient:
    """Fake YTMusic: an artist page and an album page; edits recorded."""

    def __init__(self, artist=None, album=None):
        self._artist = artist if artist is not None else {"channelId": "UCreal"}
        self._album = album
        self.asked_artist = []
        self.asked_album = []
        self.subscribed = None
        self.unsubscribed = None
        self.rated = None

    def get_artist(self, channel_id):
        self.asked_artist.append(channel_id)
        return self._artist

    def get_album(self, browse_id):
        self.asked_album.append(browse_id)
        return self._album

    def subscribe_artist(self, channel_id):
        self.subscribed = channel_id

    def unsubscribe_artists(self, channel_ids):
        self.unsubscribed = channel_ids

    def rate_playlist(self, playlist_id, rating=LikeStatus.INDIFFERENT):
        self.rated = (playlist_id, rating)


@pytest.mark.asyncio
@pytest.mark.parametrize("saved", [True, False])
async def test_set_saved_artist_subscribes_by_the_pages_channel_id(saved):
    # The subscription endpoints take the channelId the artist page
    # answers, not the id the rest of the API knows the artist by.
    client = _SetSavedClient(artist={"channelId": "UCreal"})
    await catalog.set_saved(client, "artist", "UCa", saved)
    assert client.asked_artist == ["UCa"]
    if saved:
        assert client.subscribed == "UCreal"
        assert client.unsubscribed is None
    else:
        assert client.unsubscribed == ["UCreal"]
        assert client.subscribed is None


@pytest.mark.asyncio
@pytest.mark.parametrize(
    "saved,rating",
    [(True, LikeStatus.LIKE), (False, LikeStatus.INDIFFERENT)],
)
async def test_set_saved_album_rates_the_audio_playlist(saved, rating):
    client = _SetSavedClient(album={"audioPlaylistId": "OLAK5uy_x"})
    await catalog.set_saved(client, "album", "MPREb_1", saved)
    assert client.asked_album == ["MPREb_1"]
    assert client.rated == ("OLAK5uy_x", rating)


@pytest.mark.asyncio
async def test_set_saved_album_without_an_audio_playlist_id_is_not_found():
    client = _SetSavedClient(album={"title": "Album"})
    with pytest.raises(LookupError):
        await catalog.set_saved(client, "album", "MPREb_1", True)


@pytest.mark.asyncio
async def test_set_saved_unknown_artist_is_not_found():
    class _Missing:
        def get_artist(self, channel_id):
            raise KeyError("no such page")  # ytmusicapi's not-found shape

    with pytest.raises(LookupError):
        await catalog.set_saved(_Missing(), "artist", "UCgone", True)


@pytest.mark.asyncio
async def test_set_saved_empty_id_is_not_asked_from_youtube():
    class _NoCalls:
        def __getattr__(self, name):
            raise AssertionError(f"YTMusic client asked for {name}")

    with pytest.raises(LookupError):
        await catalog.set_saved(_NoCalls(), "artist", "", True)


@pytest.mark.asyncio
async def test_set_saved_a_network_error_is_not_no_such_thing():
    class _Offline:
        def get_artist(self, channel_id):
            raise requests.ConnectionError("no network")

    with pytest.raises(requests.ConnectionError):
        await catalog.set_saved(_Offline(), "artist", "UCa", True)


# --- large covers (largeCoverUrl, 2.4+) ---


def test_large_covers_rewrite_googles_sized_urls():
    art = "https://yt3.googleusercontent.com/AbC-dEf_123"
    # Square and wide alike: the whole-screen size is square.
    assert catalog._large_cover_url([{"url": f"{art}=w120-h120-l90-rj"}]) == f"{art}=w1200-h1200-l90-rj"
    assert catalog._large_cover_url([{"url": f"{art}=w1200-h675-l90-rj"}]) == f"{art}=w1200-h1200-l90-rj"
    # Another host can't be asked for a size, nor can a missing list.
    assert catalog._large_cover_url([{"url": "https://i.ytimg.com/vi/abc/hqdefault.jpg"}]) is None
    assert catalog._large_cover_url([]) is None
    assert catalog._large_cover_url(None) is None


def test_playlists_and_albums_carry_a_large_cover():
    art = "https://lh3.googleusercontent.com/x"
    album = catalog.to_album("MPREb_1", {"title": "Album", "thumbnails": [{"url": f"{art}=w120-h120"}]}, None)
    assert album.coverUrl == f"{art}=w544-h544"
    assert album.largeCoverUrl == f"{art}=w1200-h1200"

    playlist = catalog.to_playlist({"playlistId": "PL1", "title": "P", "thumbnails": [{"url": f"{art}=w120-h120"}]})
    assert playlist.largeCoverUrl == f"{art}=w1200-h1200"

    # A cover on another host gets no large sibling.
    plain = catalog.to_playlist({"playlistId": "PL1", "title": "P", "thumbnails": [{"url": "https://img/600"}]})
    assert plain.largeCoverUrl is None
