"""User-owned paths for the terminal front."""

import sys
from pathlib import Path


def config_dir() -> Path:
    if sys.platform == "darwin":
        from rpc_common.platform_paths import config_home

        return config_home() / "cloudmus"

    # Keep using the existing TUI configuration directory on other platforms.
    return Path.home() / ".config" / "cloudmus"
