import pytest
import requests
from ytmusicapi import YTMusic

from rpc_common.generated.models import ArtistDetails

from cloudmus_backend_ytmusic import artists, catalog

CHANNEL = "UCa"


def _artist_page(**overrides):
    artist = {
        "name": "Artist",
        "description": "A biography with a plain https://en.wikipedia.org/wiki/Artist url in it",
        "descriptionRuns": [
            {"text": "A biography"},
            {"text": "with a plain ", "url": "https://en.wikipedia.org/wiki/Artist"},
        ],
        "monthlyListeners": "29.1M",
        "subscribers": "3.86M",
        "thumbnails": [{"url": "https://img/artist-600"}],
        "songs": {"browseId": "VLa", "results": [{"videoId": "v1", "title": "Hit"}]},
        "albums": {"browseId": CHANNEL, "params": "p-albums", "results": []},
        "singles": {"browseId": CHANNEL, "params": "p-singles", "results": []},
        "related": {"results": [{"browseId": "UCb", "title": "Other", "thumbnails": [{"url": "https://img/other-600"}]}]},
    }
    artist.update(overrides)
    return artist


class _ArtistClient:
    """Fake YTMusic: one artist page, and the full albums/singles lists
    get_artist_albums() answers with."""

    def __init__(self, artist, full_albums=None, full_singles=None):
        self._artist = artist
        self.full_albums = full_albums if full_albums is not None else []
        self.full_singles = full_singles if full_singles is not None else []

    def get_artist(self, channel_id):
        return self._artist

    def get_artist_albums(self, channel_id, params, limit=100):
        if params == "p-albums":
            return self.full_albums
        assert params == "p-singles"
        return self.full_singles


def _album_item(browseId, title, **overrides):
    item = {"browseId": browseId, "title": title, "thumbnails": [{"url": f"https://img/{browseId}-600"}]}
    item.update(overrides)
    return item


@pytest.mark.asyncio
async def test_get_artist_maps_fields():
    client = _ArtistClient(
        _artist_page(),
        full_albums=[
            _album_item("MPREb_1", "Album", year="2020"),
            _album_item("MPREb_2", "Older", year="1999"),
        ],
        full_singles=[_album_item("MPREb_3", "Song", type="Single", year="2021")],
    )
    result = await artists.get_artist(client, CHANNEL)
    ArtistDetails.from_dict(result)  # the shape the front hands to its model

    assert result["id"] == CHANNEL
    assert result["name"] == "Artist"
    assert result["coverUrl"] == "https://img/artist-600"
    assert result["description"] == _artist_page()["description"]
    assert result["listeners"] == "29.1M"
    assert result["webUrl"] == f"https://music.youtube.com/channel/{CHANNEL}"
    # The discography: both sections' full lists, the latest first.
    assert [(a["id"], a["year"]) for a in result["albums"]] == [("MPREb_3", 2021), ("MPREb_1", 2020), ("MPREb_2", 1999)]
    assert all(a["kind"] == "album" and a["coverIcon"] == "album" for a in result["albums"])
    # The page's artist is whose album each one is.
    assert result["albums"][0]["artists"] == [{"id": CHANNEL, "name": "Artist"}]
    # The popular-tracks playlist: the artist's own name (it becomes the
    # active playlist's title), the songs shelf's id, the shelf's size.
    assert result["popular"] == {
        "id": "VLa",
        "title": "Artist",
        "trackCount": 1,
        "kind": "artistTracks",
        "coverUrl": "https://img/artist-600",
    }
    assert result["similar"] == [{"id": "UCb", "name": "Other", "coverUrl": "https://img/other-600"}]


@pytest.mark.asyncio
async def test_get_artist_links_classified_deduped_and_only_http():
    page = _artist_page(
        descriptionRuns=[
            {"text": "Their "},
            {"text": "site", "url": "https://artist.example"},
            {"text": "site again", "url": "https://artist.example"},  # duplicate url
            {"text": "wikipedia", "url": "https://en.wikipedia.org/wiki/Artist"},
            {"text": "bad", "url": "javascript:alert(1)"},
            {"text": "" , "url": "https://social.example"},  # no anchor text: the host stands in
        ],
        description="A biography without a wikipedia url in it",
    )
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    assert result["links"] == [
        {"title": "site", "url": "https://artist.example", "kind": "other"},
        {"title": "Wikipedia", "url": "https://en.wikipedia.org/wiki/Artist", "kind": "wikipedia"},
        {"title": "social.example", "url": "https://social.example", "kind": "other"},
    ]


@pytest.mark.asyncio
async def test_get_artist_wikipedia_link_dug_out_of_the_description_text():
    # Runs carry no links at all: the biography's plain-text wikipedia url
    # is the one link worth having anyway.
    page = _artist_page(
        description="A biography naming https://ru.wikipedia.org/wiki/Artist",
        descriptionRuns=[{"text": "A biography naming a url"}],
    )
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    assert result["links"] == [
        {"title": "Wikipedia", "url": "https://ru.wikipedia.org/wiki/Artist", "kind": "wikipedia"}
    ]


@pytest.mark.asyncio
async def test_get_artist_minimal_page():
    page = _artist_page(
        description=None,
        descriptionRuns=[],
        monthlyListeners=None,
        subscribers=None,
        songs={},
        albums=None,
        singles=None,
        related=None,
    )
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    ArtistDetails.from_dict(result)
    assert result["name"] == "Artist"
    assert "description" not in result
    assert "listeners" not in result
    assert result["albums"] == []
    assert result["similar"] == []
    assert result["links"] == []  # no wikipedia url in a missing description
    assert "popular" not in result


@pytest.mark.asyncio
async def test_get_artist_photo_is_no_larger_than_needed():
    sizes = [(540, 225), (1060, 441), (2880, 1200)]
    page = _artist_page(thumbnails=[{"url": f"https://img/{w}", "width": w, "height": h} for w, h in sizes])
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    assert result["coverUrl"] == "https://img/1060"


@pytest.mark.asyncio
async def test_get_artist_wikipedia_credit():
    page = _artist_page(
        description="A band. From Wikipedia (https://en.wikipedia.org/wiki/Oasis_(band)) under a licence",
        descriptionRuns=[{"text": "CC", "url": "https://creativecommons.org/licenses/by-sa/3.0/"}],
    )
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    assert [link["url"] for link in result["links"]] == ["https://en.wikipedia.org/wiki/Oasis_(band)"]


@pytest.mark.asyncio
async def test_get_artist_popular_falls_back_to_the_artist_id():
    # A songs shelf without a playlist of its own: "artist:<id>" serves it,
    # and catalog.list_tracks() answers that id.
    page = _artist_page(songs={"browseId": None, "results": [{"videoId": "v1", "title": "Hit"}]})
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    assert result["popular"]["id"] == f"artist:{CHANNEL}"
    served = await catalog.list_tracks(_ArtistClient(page), result["popular"]["id"])
    assert [t["title"] for t in served["tracks"]] == ["Hit"]


@pytest.mark.asyncio
async def test_get_artist_a_songs_section_with_only_a_playlist_id():
    # The API sometimes returns no results, only the shelf's playlist id.
    page = _artist_page(songs={"browseId": "VLa"})
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    assert result["popular"] == {
        "id": "VLa",
        "title": "Artist",
        "trackCount": 0,
        "kind": "artistTracks",
        "coverUrl": "https://img/artist-600",
    }


@pytest.mark.asyncio
async def test_get_artist_singles_release_types():
    # YouTube labels a release "Single" or "EP"; an unlabeled one in the
    # Singles & EPs section is still a single.
    client = _ArtistClient(
        _artist_page(),
        full_singles=[
            _album_item("MPREb_1", "Labeled", type="Single", year="2020"),
            _album_item("MPREb_2", "Unlabeled", year="2019"),
            _album_item("MPREb_3", "EP", type="EP", year="2018"),
        ],
    )
    result = await artists.get_artist(client, CHANNEL)
    assert {a["id"]: a["releaseType"] for a in result["albums"]} == {
        "MPREb_1": "single",
        "MPREb_2": "single",
        "MPREb_3": "album",
    }


@pytest.mark.asyncio
async def test_get_artist_falls_back_to_a_sections_own_items():
    class _Failing(_ArtistClient):
        def get_artist_albums(self, channel_id, params, limit=100):
            raise RuntimeError("blip")

    page = _artist_page(
        albums={"browseId": CHANNEL, "params": "p-albums", "results": [_album_item("MPREb_1", "Album", year="2020")]},
        singles=None,
    )
    result = await artists.get_artist(_Failing(page), CHANNEL)
    assert [a["id"] for a in result["albums"]] == ["MPREb_1"]


@pytest.mark.asyncio
async def test_get_artist_skips_items_without_a_browse_id_and_dedupes():
    client = _ArtistClient(
        _artist_page(),
        full_albums=[
            {"title": "No id", "year": "2020"},  # not navigable — skipped
            _album_item("MPREb_1", "Album", year="2020"),
        ],
        full_singles=[_album_item("MPREb_1", "Album again", year="2020")],  # the same album in both sections
    )
    result = await artists.get_artist(client, CHANNEL)
    assert [a["id"] for a in result["albums"]] == ["MPREb_1"]
    assert result["albums"][0]["title"] == "Album"


def _thumbnails(*sizes):
    thumbnails = [{"url": f"https://yt3.googleusercontent.com/x=w{w}-h{h}-p-l90-rj", "width": w, "height": h} for w, h in sizes]
    return {"musicThumbnailRenderer": {"thumbnail": {"thumbnails": thumbnails}}}


def _video(video_id):
    # A video of a channel's shelf, as YouTube sends it.
    return {
        "musicTwoRowItemRenderer": {
            "title": {"runs": [{"text": f"Video {video_id}"}]},
            "subtitle": {"runs": [{"text": "Uploader"}, {"text": " • "}, {"text": "82 views"}]},
            "navigationEndpoint": {"watchEndpoint": {"videoId": video_id}},
        }
    }


class _ChannelClient(YTMusic):
    """The real ytmusicapi over a plain channel's page, requests aside."""

    def __init__(self, sections, **header):
        super().__init__()
        header = {"title": {"runs": [{"text": "Uploader "}]}, **header}
        contents = {"tabs": [{"tabRenderer": {"content": {"sectionListRenderer": {"contents": sections}}}}]}
        self._page = {
            "header": {"musicVisualHeaderRenderer": header},
            "contents": {"singleColumnBrowseResultsRenderer": contents},
        }

    def _send_request(self, endpoint, body, additionalParams=""):
        assert (endpoint, body) == ("browse", {"browseId": CHANNEL})
        return self._page


def _videos_shelf(*video_ids):
    title = {"runs": [{"text": "Videos"}]}
    return {
        "musicCarouselShelfRenderer": {
            "header": {"musicCarouselShelfBasicHeaderRenderer": {"title": title}},
            "contents": [_video(v) for v in video_ids],
        }
    }


@pytest.mark.asyncio
async def test_get_artist_serves_a_plain_channel():
    # The uploader of a track, no artist of YouTube Music's: the page is of
    # another shape, and get_artist() falls over it.
    client = _ChannelClient(
        [_videos_shelf("v1", "v2")],
        thumbnail=_thumbnails((540, 225), (1440, 600)),
        foregroundThumbnail=_thumbnails((120, 120)),
    )
    result = await artists.get_artist(client, CHANNEL)
    ArtistDetails.from_dict(result)
    assert result["name"] == "Uploader"
    assert result["coverUrl"].endswith("=w1440-h600-p-l90-rj")
    assert result["albums"] == [] and result["similar"] == [] and result["links"] == []
    assert result["popular"]["id"] == f"artist:{CHANNEL}"
    assert result["popular"]["trackCount"] == 2
    tracks = await catalog.list_tracks(client, result["popular"]["id"])
    assert [t["id"] for t in tracks["tracks"]] == ["v1", "v2"]


@pytest.mark.asyncio
async def test_get_artist_plain_channel_without_videos_or_a_wide_picture():
    result = await artists.get_artist(_ChannelClient([], foregroundThumbnail=_thumbnails((120, 120))), CHANNEL)
    assert result.get("popular") is None
    assert result["coverUrl"]


@pytest.mark.asyncio
async def test_get_artist_unknown_artist():
    class _Missing:
        def get_artist(self, channel_id):
            raise KeyError("no such page")  # ytmusicapi's not-found shape

        def _send_request(self, endpoint, body):
            return {"responseContext": {}, "microformat": {}}  # YouTube's: a page with nothing on it

    with pytest.raises(LookupError):
        await artists.get_artist(_Missing(), CHANNEL)


@pytest.mark.asyncio
async def test_get_artist_empty_id_is_not_asked_from_youtube():
    class _NoCalls:
        def __getattr__(self, name):
            raise AssertionError(f"YTMusic client asked for {name}")

    with pytest.raises(LookupError):
        await artists.get_artist(_NoCalls(), "")


@pytest.mark.asyncio
async def test_get_artist_a_network_error_is_not_no_such_artist():
    class _Offline:
        def get_artist(self, channel_id):
            raise requests.ConnectionError("no network")

    with pytest.raises(requests.ConnectionError):
        await artists.get_artist(_Offline(), CHANNEL)


# --- large covers (largeCoverUrl, 2.4+) ---


@pytest.mark.asyncio
async def test_get_artist_photo_large_is_the_biggest_no_wider_than_1600():
    # A photo (unlike square album art) is not square: a whole-screen
    # copy keeps its w/h and caps the width, not the square covers use.
    sizes = [(540, 225), (1060, 441), (2880, 1200)]
    page = _artist_page(
        thumbnails=[
            {"url": f"https://yt3.googleusercontent.com/a=w{w}-h{h}", "width": w, "height": h} for w, h in sizes
        ]
    )
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    ArtistDetails.from_dict(result)  # the shape the front hands to its model
    assert result["largeCoverUrl"] == "https://yt3.googleusercontent.com/a=w1600-h667"
    assert result["popular"]["largeCoverUrl"] == result["largeCoverUrl"]


@pytest.mark.asyncio
async def test_get_artist_photo_large_when_the_biggest_fits_already():
    page = _artist_page(
        thumbnails=[{"url": "https://yt3.googleusercontent.com/a=w1060-h441", "width": 1060, "height": 441}]
    )
    result = await artists.get_artist(_ArtistClient(page), CHANNEL)
    assert result["largeCoverUrl"] == "https://yt3.googleusercontent.com/a=w1060-h441"


@pytest.mark.asyncio
async def test_get_artist_photo_on_another_host_has_no_large_copy():
    # The photo _artist_page() carries is on such a host: only Google's
    # image host can be asked for a size.
    result = await artists.get_artist(_ArtistClient(_artist_page()), CHANNEL)
    assert "largeCoverUrl" not in result
    assert "largeCoverUrl" not in result["popular"]
