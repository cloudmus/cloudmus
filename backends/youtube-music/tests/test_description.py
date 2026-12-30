"""An album's description and links out of get_album()'s descriptionRuns, as
YouTube Music sent them in each language."""
import asyncio
import threading

import pytest

from cloudmus_backend_ytmusic import catalog, client as client_module
from cloudmus_backend_ytmusic.description import album_about
from cloudmus_backend_ytmusic.i18n import translator

LICENSE = {"text": "https://creativecommons.org/licenses/...", "url": "https://creativecommons.org/licenses/by-sa/3.0/legalcode"}


@pytest.fixture(autouse=True)
def _english():
    yield
    translator.set_locale("en")


def _album(*runs):
    return {
        "title": "Album",
        "type": "Album",
        "description": "".join(run["text"] for run in runs) or None,
        "descriptionRuns": list(runs) or None,
        "tracks": [],
    }


def _english_album():
    return _album(
        {"text": "The eighth album.\n\nFrom Wikipedia ("},
        {"text": "https://en.wikipedia.org/wiki/The_Dar...", "url": "https://en.wikipedia.org/wiki/The_Dark_Side_of_the_Moon"},
        {"text": ") under Creative Commons Attribution CC-BY-SA 3.0 ("},
        LICENSE,
        {"text": ")"},
    )


def _russian_album():
    # The bracket closing the address is taken into it.
    return _album(
        {"text": "Третий альбом.\n\nИсточник: Wikipedia ("},
        {"text": "https://ru.wikipedia.org/wiki/Mutter_...", "url": "https://ru.wikipedia.org/wiki/Mutter_(альбом))"},
        {"text": ". Используется по лицензии Creative Commons Attribution CC-BY-SA 3.0 ("},
        {"text": LICENSE["text"], "url": LICENSE["url"] + ")"},
        {"text": "."},
    )


def test_from_wikipedia():
    about = album_about(_english_album())
    assert about.description == (
        "The eighth album.\n\nFrom Wikipedia under Creative Commons Attribution CC-BY-SA 3.0"
    )
    assert [link.to_dict() for link in about.links] == [
        {"title": "Wikipedia", "url": "https://en.wikipedia.org/wiki/The_Dark_Side_of_the_Moon", "kind": "wikipedia"}
    ]


def test_from_wikipedia_in_russian():
    translator.set_locale("ru")
    about = album_about(_russian_album())
    assert about.description == (
        "Третий альбом.\n\nИсточник: Wikipedia. Используется по лицензии Creative Commons Attribution CC-BY-SA 3.0."
    )
    assert [link.to_dict() for link in about.links] == [
        {"title": "Википедия", "url": "https://ru.wikipedia.org/wiki/Mutter_(альбом)", "kind": "wikipedia"}
    ]


def test_an_address_short_enough_to_be_whole_takes_the_bracket_too():
    about = album_about(
        _album(
            {"text": "Das dritte Album.\n\nQuelle: Wikipedia ("},
            {"text": "https://de.wikipedia.org/wiki/Starboy)", "url": "https://de.wikipedia.org/wiki/Starboy)"},
            {"text": ", lizenziert unter Creative Commons Attribution CC-BY-SA 3.0 ("},
            LICENSE,
            {"text": ")"},
        )
    )
    assert about.description == (
        "Das dritte Album.\n\nQuelle: Wikipedia, lizenziert unter Creative Commons Attribution CC-BY-SA 3.0"
    )
    assert [link.url for link in about.links] == ["https://de.wikipedia.org/wiki/Starboy"]


@pytest.mark.parametrize("page", ["R.E.M.", "Mutter_(album)", "Группа_крови_(альбом)"])
def test_an_address_keeps_the_punctuation_of_its_own(page):
    url = f"https://en.wikipedia.org/wiki/{page}"
    about = album_about(_album({"text": "Text ("}, {"text": "https://en.wiki...", "url": url}, {"text": ")"}))
    assert [link.url for link in about.links] == [url]


def test_without_wikipedia():
    about = album_about(_album({"text": "The label's own text (in one run)."}))
    assert about.description == "The label's own text (in one run)."
    assert about.links == []


def test_an_address_in_a_sentence_is_written_whole():
    about = album_about(
        _album({"text": "More at "}, {"text": "https://label.exam...", "url": "https://label.example/album"}, {"text": "."})
    )
    assert about.description == "More at https://label.example/album."
    assert [link.to_dict() for link in about.links] == [
        {"title": "label.example", "url": "https://label.example/album", "kind": "other"}
    ]


@pytest.mark.parametrize("album", [_album(), {}, {"description": "", "descriptionRuns": []}])
def test_without_a_description(album):
    about = album_about(album)
    assert about.description is None
    assert about.links == []


class _Client:
    def __init__(self, album):
        self._album = album

    def get_album(self, album_id):
        if isinstance(self._album, Exception):
            raise self._album
        return self._album


async def _opened(localized):
    return (await catalog.list_tracks(_Client(_english_album()), "MPREb_1", lambda: localized))["playlist"]


@pytest.mark.asyncio
async def test_an_opened_album_is_described_in_the_users_language():
    russian = _russian_album() | {"title": "Другое название", "type": "Альбом"}
    playlist = await _opened(_Client(russian))
    assert playlist["description"].startswith("Третий альбом.")
    assert [link["url"] for link in playlist["links"]] == ["https://ru.wikipedia.org/wiki/Mutter_(альбом)"]
    # All else is the English answer's.
    assert (playlist["title"], playlist["releaseType"]) == ("Album", "album")


@pytest.mark.asyncio
@pytest.mark.parametrize("localized", [None, _Client(_album()), _Client(KeyError("refused"))])
async def test_an_opened_album_falls_back_to_english(localized):
    playlist = await _opened(localized)
    assert playlist["description"].startswith("The eighth album.")
    assert [link["url"] for link in playlist["links"]] == ["https://en.wikipedia.org/wiki/The_Dark_Side_of_the_Moon"]


@pytest.mark.asyncio
async def test_a_late_translation_does_not_hold_the_album(monkeypatch):
    monkeypatch.setattr(catalog, "LOCALIZED_WAIT", 0.01)
    release = threading.Event()

    class _Late(_Client):
        def get_album(self, album_id):
            release.wait(5)
            return super().get_album(album_id)

    try:
        playlist = await asyncio.wait_for(_opened(_Late(_russian_album())), 2)
    finally:
        release.set()
    assert playlist["description"].startswith("The eighth album.")


def test_the_localized_client_follows_the_language(monkeypatch):
    made = []
    monkeypatch.setattr(client_module, "YTMusic", lambda **kwargs: made.append(kwargs["language"]) or object())
    monkeypatch.setattr(client_module.config, "has_browser_auth", lambda: True)
    client_module.reset_client()

    assert client_module.get_localized_client() is None  # English is get_client()'s own
    translator.set_locale("be")
    assert client_module.get_localized_client() is None  # not one of YouTube Music's
    translator.set_locale("ru")
    russian = client_module.get_localized_client()
    assert russian is not None and client_module.get_localized_client() is russian
    translator.set_locale("de")
    assert client_module.get_localized_client() is not russian
    assert made == ["ru", "de"]

    client_module.reset_client()
    client_module.get_localized_client()
    assert made == ["ru", "de", "de"]
    client_module.reset_client()
