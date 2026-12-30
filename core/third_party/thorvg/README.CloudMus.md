# ThorVG 0.15.16

[Upstream release](https://github.com/thorvg/thorvg/releases/tag/v0.15.16)
at commit `e15069de7afcc5e853edf1561e69d9b8383e2c6c`.
The GitHub tag archive has SHA-256
`a7fc0aaf9e1aa5c1bc8f4f2035571ce87136a3c65fd9b3019eb25f9c58fba83c`.

The sources are unchanged. CloudMus builds the software renderer and Lottie
loader with no file I/O, worker threads, expressions or external image loaders.
The raw buffer loader is a dependency of ThorVG's renderer. ARM64 enables NEON,
which is part of the ARM64 baseline. The About logo comes from
`res/logo/thorvg-icon-clear.svg` in the same release.

To update, unpack a new tagged release and replace `inc/thorvg.h` and the
headers and sources in `src/common`, `src/renderer`, `src/renderer/sw_engine`,
`src/loaders/raw`, `src/loaders/lottie` and the headers reached from its bundled
`rapidjson/document.h`.
Review the corresponding upstream Meson source lists and feature macros, then
update our CMake configuration, version, upstream license files and packaging
notices. Check the network-input validation against the new parser, run the
animation tests, and remeasure the app binaries and phone performance. When
updating to 1.x, check the global allocation operators in `tvgInitializer.cpp`
before linking the release into the app.
