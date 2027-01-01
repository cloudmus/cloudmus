import pytest
import requests

from cloudmus_backend_ytmusic import config, playback


@pytest.fixture(autouse=True)
def _own_files(tmp_path, monkeypatch):
    """Nobody's real settings, sign-in or cache."""
    monkeypatch.setattr(config, "CONFIG_DIR", tmp_path / "config")
    monkeypatch.setattr(config, "SETTINGS_FILE", tmp_path / "config" / "config.json")
    monkeypatch.setattr(config, "BROWSER_HEADERS_FILE", tmp_path / "config" / "browser_headers.json")
    monkeypatch.setattr(playback, "CACHE_ROOT", tmp_path / "cache")
    monkeypatch.setattr(playback, "_ydl", None)
    monkeypatch.setattr(playback, "_engine_ydl", None)
    monkeypatch.setattr(playback, "_progressive_ydls", {})
    monkeypatch.setattr(playback, "_guest", playback.GuestState())
    monkeypatch.setattr(playback, "_ask_engine_first", set())
    monkeypatch.setattr(playback, "_streams", playback.OrderedDict())


@pytest.fixture(autouse=True)
def _no_service_requests(monkeypatch):
    def unexpected(*args, **kwargs):
        pytest.fail("unexpected network request")

    monkeypatch.setattr(requests.Session, "request", unexpected)
    monkeypatch.setattr(playback.yt_dlp.YoutubeDL, "urlopen", unexpected)
