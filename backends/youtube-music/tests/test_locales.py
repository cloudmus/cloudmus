"""Every string this backend's server exposes has an entry in
each language's dictionary (a missing one would silently show English)."""
import pytest
from rpc_common.locales import CATALOGS as COMMON

from cloudmus_backend_ytmusic import config, server
from cloudmus_backend_ytmusic.i18n import translator
from cloudmus_backend_ytmusic.locales import CATALOGS


def _settings_strings():
    store = config.settings_store()
    for g in store.groups:
        yield g.title
    for f in store.fields:
        for text in (f.label, f.description):
            if text:
                yield text
        for _, label in f.options:
            yield label


@pytest.mark.parametrize("lang", sorted(CATALOGS))
def test_dictionary_covers_description_and_titles(lang):
    built = server.build_server()
    expected = [built.source_description, "Liked Songs", "Wikipedia", *_settings_strings()]
    missing = [text for text in expected if text not in CATALOGS[lang] and text not in COMMON[lang]]
    assert missing == []


def test_nothing_rpc_common_has_already():
    assert [text for text in CATALOGS["ru"] if text in COMMON["ru"]] == []


def test_languages_have_the_same_entries():
    assert {lang: set(c) for lang, c in CATALOGS.items()} == {
        lang: set(CATALOGS["ru"]) for lang in CATALOGS
    }
    assert sorted(CATALOGS) == ["be", "de", "es", "fr", "it", "pt", "ru"]


def test_server_switches_language():
    built = server.build_server()
    handler = built._handlers["localization.setLanguage"]
    assert handler({"locale": "ru"}, 1)["locale"] == "ru"
    assert built.translator is translator
    assert translator.tr("unknown setting") == COMMON["ru"]["unknown setting"]
    handler({"locale": "en"}, 2)
