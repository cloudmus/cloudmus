import pytest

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
    monkeypatch.setattr(playback, "_ask_engine_first", set())
    monkeypatch.setattr(playback, "_streams", playback.OrderedDict())
