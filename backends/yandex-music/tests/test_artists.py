from types import SimpleNamespace

import pytest

from rpc_common.generated.models import ArtistDetails

from cloudmus_backend_yandex import artists


def _y_artist(**overrides):
    artist = SimpleNamespace(
        id=1,
        error=None,
        name="Artist",
        cover=SimpleNamespace(uri="img/artist/%%"),
        genres=["pop", "rock", "unnamed"],
        og_image=None,
        op_image=None,
        counts=SimpleNamespace(tracks=42),
        links=[SimpleNamespace(title="Official", href="https://artist.example", type="official", social_network=None)],
        description=SimpleNamespace(text="Short text", uri=None),
        countries=["Russia"],
        en_wikipedia_link=None,
    )
    for key, value in overrides.items():
        setattr(artist, key, value)
    return artist


def _y_album(id=10, title="Album", **overrides):
    album = SimpleNamespace(
        id=id,
        title=title,
        version=None,
        year=2020,
        original_release_year=None,
        type="album",
        track_count=12,
        description=None,
        short_description=None,
        cover_uri="img/album/%%",
        og_image=None,
        artists=[SimpleNamespace(id=1, name="Artist")],
        error=None,
    )
    for key, value in overrides.items():
        setattr(album, key, value)
    return album


def _brief(artist=None, **overrides):
    brief = SimpleNamespace(
        artist=artist if artist is not None else _y_artist(),
        albums=[_y_album()],
        similar_artists=[SimpleNamespace(id=2, name="Other", cover=SimpleNamespace(uri=None),
                                         og_image="img/other/%%", op_image=None)],
        stats=SimpleNamespace(last_month_listeners=1234567),
        links=[SimpleNamespace(title="Site", subtitle=None, url="https://artist.example", img_url=None)],
    )
    for key, value in overrides.items():
        setattr(brief, key, value)
    return brief


class _ArtistClient:
    """Fake yandex_music client: brief-info always answers, about and the
    paged discography answer what the test gives them."""

    def __init__(self, brief, about=None, paged_albums=None):
        self.brief = brief
        self.about = about
        self.paged_albums = paged_albums
        self.album_pages_asked = 0

    def artists_brief_info(self, artist_id):
        return self.brief

    def genres(self):
        rock = SimpleNamespace(id="rock", title="Рок", sub_genres=None)
        return [SimpleNamespace(id="pop", title="Поп", sub_genres=[rock])]

    def artists_about(self, artist_id):
        if isinstance(self.about, Exception):
            raise self.about
        return self.about

    def artists_direct_albums(self, artist_id, page=0, page_size=100, sort_by="year"):
        self.album_pages_asked += 1
        if isinstance(self.paged_albums, Exception):
            raise self.paged_albums
        return SimpleNamespace(albums=self.paged_albums, pager=SimpleNamespace(total=len(self.paged_albums)))


@pytest.mark.asyncio
async def test_get_artist_maps_fields():
    about = SimpleNamespace(
        description="Full biography text",
        stats=None,
        links=[SimpleNamespace(title="Social", url="https://social.example", img_url=None, subtitle=None)],
    )
    result = await artists.get_artist(_ArtistClient(_brief(), about, paged_albums=[_y_album(id=11, year=2015)]), "1")
    ArtistDetails.from_dict(result)  # the shape the front hands to its model

    assert result["id"] == "1"
    assert result["name"] == "Artist"
    assert result["coverUrl"] == "https://img/artist/400x400"
    assert result["largeCoverUrl"] == "https://img/artist/1000x1000"
    assert result["description"] == "Full biography text"
    assert result["genres"] == ["Поп", "Рок"]
    assert result["countries"] == ["Russia"]
    assert result["listeners"] == "1 234 567"
    assert result["webUrl"] == "https://music.yandex.ru/artist/1"
    # The discography: the paged one, newest first (brief's own short album
    # list is only the fallback when paging fails, not an addition).
    assert [a["id"] for a in result["albums"]] == ["11"]
    assert result["albums"][0]["year"] == 2015
    # The popular-tracks playlist: the artist's own name (it becomes the
    # active playlist's title), the artist's photo for a cover.
    assert result["popular"] == {
        "id": "artist:1",
        "title": "Artist",
        "trackCount": 42,
        "kind": "artistTracks",
        "coverUrl": "https://img/artist/400x400",
        "largeCoverUrl": "https://img/artist/1000x1000",
    }
    assert result["similar"] == [{"id": "2", "name": "Other", "coverUrl": "https://img/other/400x400"}]


@pytest.mark.asyncio
async def test_get_artist_links_are_classified_deduped_and_only_http():
    artist = _y_artist(
        links=[
            # A typed official link, duplicated in brief (same url, no title there).
            SimpleNamespace(title="Official", href="https://artist.example", type="official", social_network=None),
            # An untyped (social-network) link typed as social by Yandex.
            SimpleNamespace(title="Twitter", href="https://twitter.com/artist", type="social", social_network=None),
            # A link Yandex types differently: classified by its domain.
            SimpleNamespace(title=None, href="https://ru.wikipedia.org/wiki/Artist", type=None, social_network=None),
            # Not a web link at all.
            SimpleNamespace(title="Bad", href="javascript:alert(1)", type="official", social_network=None),
        ],
        description=SimpleNamespace(text="Text", uri="https://en.wikipedia.org/wiki/Artist"),
        en_wikipedia_link="https://en.wikipedia.org/wiki/Artist2",
    )
    brief = _brief(artist=artist, links=[SimpleNamespace(title=None, url="https://artist.example", img_url=None)])
    about = SimpleNamespace(
        description=None,
        stats=None,
        links=[SimpleNamespace(title="Social", url="https://social.example", img_url=None, subtitle=None)],
    )
    result = await artists.get_artist(_ArtistClient(brief, about), "1")
    ArtistDetails.from_dict(result)

    assert result["links"] == [
        {"title": "Official", "url": "https://artist.example", "kind": "official"},
        {"title": "Twitter", "url": "https://twitter.com/artist", "kind": "social"},
        # Wikipedia goes by its language.
        {"title": "Wikipedia (ru)", "url": "https://ru.wikipedia.org/wiki/Artist", "kind": "wikipedia"},
        # From about's untyped links, classified by domain.
        {"title": "Social", "url": "https://social.example", "kind": "other"},
        # Yandex's own wikipedia fields: the English page, and the
        # description's source — both wikipedia by their domain.
        {"title": "Wikipedia (en)", "url": "https://en.wikipedia.org/wiki/Artist2", "kind": "wikipedia"},
        {"title": "Wikipedia (en)", "url": "https://en.wikipedia.org/wiki/Artist", "kind": "wikipedia"},
    ]


@pytest.mark.asyncio
async def test_get_artist_survives_failing_about_and_discography():
    # Both extras fail: the page falls back to brief's own album list.
    client = _ArtistClient(_brief(), about=RuntimeError("blip"), paged_albums=RuntimeError("blip"))
    result = await artists.get_artist(client, "1")
    ArtistDetails.from_dict(result)
    assert result["description"] == "Short text"  # brief's artist.description
    assert [a["id"] for a in result["albums"]] == ["10"]
    assert client.album_pages_asked == 1


@pytest.mark.asyncio
async def test_get_artist_minimal_artist_page():
    artist = _y_artist(
        error=None, name="", cover=None, genres=None, counts=None, links=None, description=None, countries=None
    )
    brief = _brief(artist=artist, albums=None, similar_artists=None, stats=None, links=None)
    result = await artists.get_artist(_ArtistClient(brief, paged_albums=[]), "1")
    ArtistDetails.from_dict(result)
    assert result["name"] == ""
    assert "coverUrl" not in result
    assert "largeCoverUrl" not in result
    assert "description" not in result
    assert "listeners" not in result
    assert result["albums"] == []
    assert result["similar"] == []
    assert result["links"] == []
    assert result["popular"] == {
        "id": "artist:1",
        "title": "",
        "trackCount": 0,
        "kind": "artistTracks",
    }


@pytest.mark.asyncio
async def test_get_artist_unknown_artist():
    # Yandex's way of saying "no such artist" is an error on the artist.
    client = _ArtistClient(_brief(artist=_y_artist(error="not-found")))
    with pytest.raises(LookupError):
        await artists.get_artist(client, "1")


@pytest.mark.asyncio
async def test_get_artist_rejects_a_non_numeric_id_without_asking_yandex():
    class _NoCalls:
        def __getattr__(self, name):
            raise AssertionError(f"yandex_music client asked for {name}")

    with pytest.raises(LookupError):
        await artists.get_artist(_NoCalls(), "artist:1")  # a playlist-style id, not an artist id


@pytest.mark.asyncio
async def test_get_artist_albums_are_deduped_and_dated():
    albums = [
        _y_album(id=10, year=2015),
        _y_album(id=10, year=2015),  # the same album twice in the sources
        _y_album(id=11, year=None, original_release_year=1999),
        _y_album(id=12, year=None, original_release_year=None),  # undated — last
    ]
    result = await artists.get_artist(_ArtistClient(_brief(albums=[]), paged_albums=albums), "1")
    # Newest first: 2015, 1999 (only as the original release year), then the
    # undated one; the duplicate 10 counted once.
    assert [a["id"] for a in result["albums"]] == ["10", "11", "12"]
    assert result["albums"][1]["year"] == 1999
    assert "year" not in result["albums"][2]


@pytest.mark.asyncio
async def test_get_artist_paginates_the_discography():
    # A pager that reports 101 albums over two pages of 100.
    pages = [[_y_album(id=100 + i) for i in range(100)], [_y_album(id=200)]]

    class _Paged:
        asked = 0

        def artists_brief_info(self, artist_id):
            return _brief(albums=[])

        def artists_about(self, artist_id):
            return None

        def artists_direct_albums(self, artist_id, page=0, page_size=100, sort_by="year"):
            self.asked += 1
            return SimpleNamespace(albums=pages[page], pager=SimpleNamespace(total=101))

    client = _Paged()
    result = await artists.get_artist(client, "1")
    assert client.asked == 2
    assert len(result["albums"]) == 101
    assert result["albums"][-1]["id"] == "200"
