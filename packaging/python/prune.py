#!/usr/bin/env python3
"""Prune the Python runtime shared by all four CloudMus packages.

The backends use the same modules on every platform, so keep their removal
list here to prevent platform builds from silently shipping different runtimes.
Native libraries outside stdlib, headers and scripts remain platform-specific.
"""

import argparse
import shutil
from pathlib import Path


STDLIB = (
    "test", "idlelib", "tkinter", "turtledemo", "ensurepip", "pydoc_data",
    "__phello__", "lib2to3",
    # No backend or shipped dependency imports these; yt-dlp's minicurses is
    # its own terminal helper and does not use stdlib curses.
    "distutils", "curses",
    "lib-dynload/_tkinter*", "lib-dynload/_test*",
    "lib-dynload/_ctypes_test*", "lib-dynload/xx*", "lib-dynload/_curses*",
    "config-*",
)
SITE_PACKAGES = (
    "pip", "pip-*.dist-info", "setuptools", "setuptools-*.dist-info",
    "_distutils_hack", "distutils-precedence.pth",
)


def prune(root: Path, patterns: tuple) -> None:
    for pattern in patterns:
        for path in sorted(root.glob(pattern)):
            if path.is_symlink() or not path.is_dir():
                path.unlink()
            else:
                shutil.rmtree(path)


def directory(value: str) -> Path:
    path = Path(value)
    if not path.is_dir():
        raise argparse.ArgumentTypeError(f"not a directory: {value}")
    return path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stdlib", type=directory)
    parser.add_argument("--site-packages", type=directory)
    args = parser.parse_args()
    if args.stdlib is None and args.site_packages is None:
        parser.error("provide --stdlib and/or --site-packages")
    if args.stdlib is not None:
        prune(args.stdlib, STDLIB)
    if args.site_packages is not None:
        prune(args.site_packages, SITE_PACKAGES)


if __name__ == "__main__":
    main()
