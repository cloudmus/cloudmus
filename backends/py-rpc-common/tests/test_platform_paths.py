from pathlib import Path
from types import SimpleNamespace

import pytest

from rpc_common import platform_paths


@pytest.mark.parametrize(
    "platform, config, cache",
    [
        ("darwin", "Library/Application Support", "Library/Caches"),
        ("linux", ".config", ".cache"),
    ],
)
@pytest.mark.parametrize("xdg", ["unset", "empty", "set"])
def test_posix_storage_paths(monkeypatch, tmp_path, platform, config, cache, xdg):
    env = {}
    if xdg == "empty":
        env = {"XDG_CONFIG_HOME": "", "XDG_CACHE_HOME": ""}
    elif xdg == "set":
        config, cache = "custom-config", "custom-cache"
        env = {
            "XDG_CONFIG_HOME": str(tmp_path / config),
            "XDG_CACHE_HOME": str(tmp_path / cache),
        }

    monkeypatch.setattr(platform_paths, "os", SimpleNamespace(name="posix", environ=env))
    monkeypatch.setattr(platform_paths, "sys", SimpleNamespace(platform=platform))
    monkeypatch.setattr(Path, "home", lambda: tmp_path)

    assert platform_paths.config_home() == tmp_path / config
    assert platform_paths.cache_home() == tmp_path / cache
