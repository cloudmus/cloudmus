# Developing CloudMus

## Architecture

The UI (**front**) and each music service (**backend**) are separate
processes. A front spawns one child process per backend and talks to it
over JSON-RPC 2.0 via stdin/stdout, framed as NDJSON (one JSON object per
line). The protocol is the only stable contract; everything else is an
implementation detail of the process on either side.

```
      ┌─────────────────────┐      ┌─────────────────────┐
      │    TUI (Textual)    │      │ Qt6 Desktop (C++20) │
      └─────────────────────┘      └─────────────────────┘
                 │                            │
                 └─────────────┴──────────────┘
                               │   JSON-RPC 2.0 / NDJSON over stdin/stdout
                               │   one child process per backend
         ┌─────────────────────┴─────────────────────┐
         │                     │                     │
┌─────────────────┐   ┌─────────────────┐   ┌─────────────────┐
│  Yandex Music   │   │  Local Folder   │   │  YouTube Music  │
│     backend     │   │     backend     │   │     backend     │
└─────────────────┘   └─────────────────┘   └─────────────────┘
```

- **Front and backend don't have to share a language.** Today there's
  Python (the TUI, every backend) and C++/Qt (the desktop app); a front in
  Rust or a backend in Go would work just as well.
- **Each backend decides how audio plays.** Either it hands the front a
  stream URL (`providesStream`) and one shared mpv instance on the front
  side plays it — the same volume/seek UX for every source — or it plays
  audio itself (`selfPlayback`), for services with no usable direct stream.
- **Capabilities are negotiated at startup.** A backend declares what it
  supports (playlists, likes, radio, downloads, its auth flow) and the
  front adapts its UI to that instead of branching on the backend's name.
- A network transport (the same JSON-RPC over a socket) is possible but not
  implemented — stdio covers every current use case.

### Backend discovery and supervision

On startup a front reads backend manifests (`manifest.json`: `id`, `name`,
`argv`, `protocolVersion`, optional `icon` and `logo`, and `name[<language>]`
for the name in other languages, as in a KDE `.desktop` file; `name` is the English fallback) from
`backends.d/*.json` under its CloudMus configuration directory. See the
[default file locations](../README.md#file-locations) for the desktop front.
The TUI uses the macOS location on macOS, and `~/.config/cloudmus/` on Linux
and Windows. With `CLOUDMUS_DEV_BACKENDS=1`, a front can also read
`backends/*/manifest.json` in this checkout (run with its `.venv`).
It spawns each backend, performs the `initialize` handshake, and restarts a
crashed backend after 2 s, 5 s, then 10 s; after three failed attempts the
backend is treated as gone.

## Components

| Backend | Service | Sign-in methods | Playlists / likes | Radio | Download |
|---|---|---|---|---|---|
| `backends/yandex-music` | Yandex Music | `code` (OAuth device flow) | yes | My Wave, stations | yes |
| `backends/youtube-music` | YouTube Music | `browser`, `form` (pasted request headers, see its [README](../backends/youtube-music/README.md)) | yes | mixes, from a track | yes |
| `backends/local-folder` | A local music folder (subfolders → playlists) | none | playlists | Wave of all of it | — |

`backends/py-rpc-common` is the shared Python NDJSON/JSON-RPC transport and
the conformance suite.

| Front | Description | Stack |
|---|---|---|
| `core` | Shared C++ library (`cloudmus-core`) of both Qt fronts — see [`core/AGENTS.md`](../core/AGENTS.md) | C++20, Qt 6.7+, libmpv, CMake |
| `fronts/desktop` | Desktop app, shipped as the AppImage | C++20, Qt 6, libmpv, CMake — see [`fronts/desktop/AGENTS.md`](../fronts/desktop/AGENTS.md) |
| `fronts/tui` | Terminal player | Python 3.11+, Textual, python-mpv |

## Building from source

Requirements:

- Python ≥ 3.11
- `libmpv` (the Qt front also needs its development package and `pkg-config`)
- `jinja2`, `pyyaml` (protocol code generation)
- Qt front: Qt 6 (Core, Widgets, Network, DBus, Svg), CMake ≥ 3.21, a C++20
  compiler; `clang-format` to format generated code (optional)

```bash
python3 -m venv .venv && source .venv/bin/activate

# Typed protocol stubs (gitignored; regenerate after any change under protocol/)
pip install jinja2 pyyaml
python protocol/codegen/generate.py --lang python cpp

# Shared transport, the Python backends, and the TUI front
pip install -e backends/py-rpc-common -e backends/yandex-music \
    -e backends/youtube-music -e fronts/tui
# YouTube Music also wants a JavaScript engine on PATH: deno, Node 22+ or
# QuickJS (the packages carry their own).

# Rust backend, used by both fronts in dev mode
cargo build --locked --manifest-path backends/local-folder/Cargo.toml
```

Run the TUI:

```bash
CLOUDMUS_DEV_BACKENDS=1 cloudmus      # or: python -m cloudmus_tui
```

Build and run the Qt front (CMake regenerates the C++ stubs itself):

```bash
cmake -S fronts/desktop -B fronts/desktop/build
cmake --build fronts/desktop/build
CLOUDMUS_DEV_BACKENDS=1 ./fronts/desktop/build/bin/cloudmus-qt
```

From December 20 to January 31 it snows on the playing track's cover and the
logo wears a hat (`core/src/Holiday/`). `CLOUDMUS_HOLIDAY=1` brings that out at
any time of the year, `CLOUDMUS_HOLIDAY=0` keeps it away.

The build is faster with `ccache` and `mold` (or `lld`) installed: CMake uses
them when it finds them, with no flags. The Qt and standard headers are
precompiled either way. Each can be switched off with
`-DCLOUDMUS_CCACHE=OFF`, `-DCLOUDMUS_FAST_LINKER=OFF` or `-DCLOUDMUS_PCH=OFF`.
ccache keys on the build directory's path, so a clean rebuild in the same
directory is almost free, while a new directory starts cold (set
`CCACHE_BASEDIR` to the checkout's parent to share between directories).
`./build-appimage.sh` and `./build-windows.sh` (a Windows ccache, under Wine)
keep their caches in `.ccache/` (gitignored). CI restores a compiler cache
between runs on every platform but Nix.
The Docker images the AppImage and Windows builds run in are kept in GHCR,
tagged by their Dockerfile's hash (`packaging/builder-image.sh`): a changed
Dockerfile is built anew, and saved by the next develop build.

To try the updater, run with `--update-from=0.0.1`: it then checks (at startup
too) as if that version were running, and offers the latest GitHub release.
Installing works only from an AppImage (Linux), an installed copy
(Windows) or `CloudMus.app` outside the DMG (macOS); from a build directory
the dialog offers the release page instead.
To test the Linux install itself, copy an old AppImage somewhere writable and
run it with that flag: `CloudMus-0.2.0-x86_64.AppImage --update-from=0.0.1`.
`--update-feed=<url>` takes the releases from another URL, in the format of
GitHub's `GET /repos/{owner}/{repo}/releases` (without it:
`https://cloudmus.github.io/cloudmus/releases.json`, and the latest release's
copy if that fails) — a file of one's own served
locally offers a package that isn't released yet (on macOS, a DMG from
`packaging/macos/build-app.sh`). `--highlights-feed=<url>` overrides the
release highlights index URL (`https://cloudmus.github.io/cloudmus/highlights/v1/index.json`).

The GitHub star prompt normally shows once, on the third day the player is
used. To try it, run with `--star-prompt`: it opens a couple of seconds after
the window, and nothing is saved, so it comes back on every such run.

Build the AppImage (needs only Docker; the Debian 11 build container in
`packaging/appimage/` sets the glibc 2.31 floor):

```bash
./build-appimage.sh   # -> dist/CloudMus-<version>-x86_64.AppImage
```

The AppImage's entry point (`AppRun`) is a static Rust program,
`packaging/appimage/apprun/`, built by that script in an
`rust:alpine` container (musl, so nothing it needs can be missing on the
host). Its tests, which run it against a fake AppDir and a local stand-in for
Sentry:

```bash
docker run --rm --user "$(id -u):$(id -g)" -e CARGO_HOME=/workspace/build-apprun/cargo-home \
    -e CARGO_TARGET_DIR=/workspace/build-apprun/target -v "$PWD":/workspace:z \
    -w /workspace/packaging/appimage/apprun rust:1.98.0-alpine cargo test --locked
```
(or plain `cargo test` in that directory with a local Rust).

Build the Windows x64 NSIS installer from Linux with Docker:

```bash
./build-windows.sh    # -> dist/CloudMus-<version>-x86_64-Setup.exe
```

The Windows builder in `packaging/windows/` installs the official Qt MinGW
toolchain and runs Windows CMake under Wine. Its first run downloads several
large archives; subsequent runs reuse Docker layers. It also bundles a
Windows Python runtime and the three backends. `build-windows/` and
`dist/windows-stage/` are generated and can be deleted. libmpv is cross-built
on Linux from `packaging/mpv/` into the cached `build-windows-deps/` prefix,
with WASAPI, OpenGL render API and schannel TLS. Set
`CLOUDMUS_WINDOWS_IMAGE` to isolate the Docker image tag for a worktree.
A release tag supplies the installer and About-dialog version. `CLOUDMUS_GA4_MEASUREMENT_ID` is
forwarded to either Docker build when set.

Quick Windows compile checks, running the build under Wine and what that
can't tell: [`docs/windows.md`](windows.md).

The AppImage builds its own libmpv with
`packaging/mpv/build-deps.sh --target linux build-appimage-deps` inside the
Debian 11 builder. The prefix, source cache and build stamps persist between
runs. Remove `build-appimage-deps` after changing source pins or build options
(CI keys the cache on `packaging/mpv/**`). FFmpeg uses the bundled OpenSSL 3,
keeps native codecs and lavfi filters, and links dav1d statically; mpv keeps
PulseAudio/ALSA and the OpenGL render API. No system libmpv is bundled.

### macOS

No Homebrew or MacPorts: whatever goes into the app bundle has to target an
older macOS than the build machine's, so everything comes from pinned
sources, the same here and in CI. Needs Xcode's Command Line Tools and the
repo's `.venv` (above):

```bash
pip install cmake ninja meson pkgconf aqtinstall
aqt install-qt mac desktop 6.9.3 clang_64 -O ~/Qt     # the Qt the other builds use
packaging/mpv/build-deps.sh --target macos \
    packaging/macos/deps/$(uname -m)                  # libmpv, once (~20 min)
PKG_CONFIG_PATH=$PWD/packaging/macos/deps/$(uname -m)/lib/pkgconfig \
    cmake -S fronts/desktop -B fronts/desktop/build -G Ninja -DCMAKE_PREFIX_PATH=$HOME/Qt/6.9.3/macos
cmake --build fronts/desktop/build
CLOUDMUS_DEV_BACKENDS=1 ./fronts/desktop/build/bin/CloudMus.app/Contents/MacOS/CloudMus
```

The app is built as `CloudMus.app` (signed ad hoc on every build): macOS
takes the name the Dock and the menu bar show, the icon of Finder and the
notifications (`AppIcon.icns`, drawn from the logo at build time by
`tools/MakeIconset.cpp`), and Now Playing and notifications the app's
identity, from the bundle. Notification Center caches the icon; after
changing it, `lsregister -f` the bundle (in
`/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/`).

`build-deps.sh` builds libmpv 0.41 (LGPL, Core Audio only) and its
dependencies from tarballs checked against their sha256, for
`MACOSX_DEPLOYMENT_TARGET` 12.0, into `packaging/macos/deps/<arch>/`. Only
`libmpv.2.dylib` is shared; the rest is linked into it. A rerun skips what's
built. To change a version, edit `packaging/mpv/sources.txt` and delete that
directory.
mpv gets the fixes in `packaging/mpv/patches/macos/` first, taken from its
later releases; after changing them, delete `.built-mpv-*` there.
The TUI's python-mpv finds that libmpv with
`DYLD_FALLBACK_LIBRARY_PATH=$PWD/packaging/macos/deps/$(uname -m)/lib`.

The build scripts (`build-android.sh`, `build-appimage.sh`, `build-windows.sh`,
`packaging/macos/build-app.sh`) read `.env.local` from the repository's root
if it exists (`packaging/load-env.sh`): the GA4 ID, the Sentry DSNs and the
Android release key of a production build, one `KEY=VALUE` per line. It is not
committed. An empty value leaves that part out of the build, and a variable
already set in the shell wins over the file. CI takes the same names from
GitHub secrets.

`packaging/macos/build-app.sh` builds what a release ships,
`dist/CloudMus-<version>-<arch>.dmg` (this machine's arch, `x86_64` or
`arm64`): `CloudMus.app` with Qt (`macdeployqt`), libmpv, CPython 3.13
from python-build-standalone in `Contents/Resources/python` with the
backends installed into it, and their manifests in
`Contents/Resources/backends/` (found there by `Rpc::BackendManifest`). It
checks that nothing in the bundle links outside it or needs a newer macOS
than 12, and signs it ad hoc. Without a Developer ID, the first start of
a downloaded copy is blocked: System Settings → Privacy & Security → Open
Anyway (or `xattr -dr com.apple.quarantine /Applications/CloudMus.app`).

On macOS, Now Playing (`NowPlayingCenterMac.mm`, MediaPlayer.framework)
stands in for MPRIS: Control Center, the media keys, AirPods, the Touch Bar
and the lock screen. The Dock's menu has the playing track and its controls,
and Settings → Startup and tray can put its cover on the Dock icon (`DockTileMac.cpp`).
Track notifications go through UserNotifications
(`NotificationToastMac.mm`), which needs the bundle signed: the build signs
it ad hoc. Launch at login is a launchd agent,
`~/Library/LaunchAgents/io.github.cloudmus.CloudMus.autostart.plist`
(`AutostartMac.mm`); it starts the executable with `--autostart`, which
SMAppService's login items can't pass. Self-update (`InstallerMac.cpp`)
downloads the release's DMG of the running arch, copies `CloudMus.app` out
of it next to the running one, and once the app has quit swaps the two and
opens the new one; it works for an app outside the DMG in a folder the user
can write to (`/Applications` for an admin). Crash reports go to Sentry as
on Linux and Windows; the symbols are a dSYM (`dist/symbols/CloudMus.dSYM`)
and the bundled Qt's unstripped binaries beside it.
The Linux D-Bus integrations (MPRIS, the portal) aren't built there.
While the window is in the tray (the menu bar), the app stays in the Dock
and Cmd+Tab, cover and all, as music players do; a click on its Dock icon
(a reopen event, `DockIconMac.mm`) brings the window back. A click on the
menu bar icon opens its
menu, as on macOS; Settings → Startup and tray can make it show the window instead.

## Tests

```bash
pytest backends/                               # Python backends, from the repo root
cargo test --locked --manifest-path backends/local-folder/Cargo.toml
(cd fronts/tui && python -m pytest tests/ -q)   # TUI
ctest --test-dir fronts/desktop/build -j$(nproc)     # Desktop front, with the core's tests

# Conformance suite: drives a real backend over the wire, validates against the schemas
python -m rpc_common.testing.conformance python3 -m cloudmus_backend_yandex
python -m rpc_common.testing.conformance backends/local-folder/target/debug/cloudmus-backend-local-folder
python -m rpc_common.testing.conformance python3 -m cloudmus_backend_ytmusic
```

`ctest -j` runs the Qt tests side by side, a class at a time, the longest
classes in parts; each process has a throwaway home (`core/tests/TestRunner.h`),
so they don't share settings. One class, or one test of it, by hand:

```bash
fronts/desktop/build/bin/cloudmus-core-tests --only SearchTest [function[:row]]
```

Without arguments a test binary runs everything it has, one after another.
A new `XTest.cpp` needs its class `XTest` in the binary's `main.cpp`; ctest
takes it from the file's name. Tests that wait for something watch for it
(`QTRY_…`) rather than sleep; a pause for a screenshot belongs under the check
for `CLOUDMUS_MOBILE_SHOTS`.

The root `pyproject.toml` isn't a package: it only sets pytest's
`--import-mode=importlib`, so same-named test files in different backends
(e.g. two `test_catalog.py`) don't collide under `pytest backends/`.

### Download speed

The Qt front downloads tracks and updates in ranges over several
connections at once (`Net::ParallelDownload`): updates over 5
(`CLOUDMUS_UPDATE_CONNECTIONS` to try another number), a source's
tracks over as many as its `StreamDescriptor.maxConnections` says, unless
the user set a number on the source's settings page. To see what more
connections are worth on a line, time a real file:

```bash
cmake --build fronts/desktop/build --target cloudmus-download-bench
U=https://github.com/cloudmus/cloudmus/releases/download/0.6.3/CloudMus-0.6.3-x86_64.AppImage
fronts/desktop/build/bin/cloudmus-download-bench $U 1 --direct --seconds 30
fronts/desktop/build/bin/cloudmus-download-bench $U 5 --direct --seconds 30
```

Without `--direct` it goes through the proxy the app would use
(`HTTPS_PROXY` & co.); `--verbose` prints each range asked for and done.
Speeds swing a lot from one run to the next; take a
few, or whole files. With `CLOUDMUS_QT_DEBUG=1` the app logs each finished
download's speed under `cloudmus.net.download`.

## Protocol

- [`docs/protocol.md`](protocol.md) — the normative spec (wins over
  `protocol/` if they disagree); [`docs/protocol-changelog.md`](protocol-changelog.md)
  — version history.
- `protocol/schema/*.yaml` — types (Track, Playlist, PlaybackState, …);
  `protocol/methods.yaml` — methods, notifications, error codes;
  `protocol/codegen/` — the Python/C++ stub generator. See
  [`protocol/README.md`](../protocol/README.md).

## Signing in in a browser window

The desktop front carries out a source's `browser` sign-in (`protocol.md`
§10.2) in a window of its own: `SignIn::Session` (`fronts/desktop/src/SignIn/`)
decides when it's through, a `SignIn::Engine` is the platform's browser. Its
session is thrown away afterwards, and it connects as the source does, through
`Net::ProxyTunnel` where that's a proxy.

On Windows the engine is the system's WebView2 (`EngineWin.cpp`; the build
needs its SDK, `CLOUDMUS_WEBVIEW2_ROOT`), on macOS WKWebView (`EngineMac.mm`).
Both show a native window, which the app's modal dialogs don't block.

On Linux it is `cloudmus-signin-webkit`
(`fronts/desktop/signin-webkit/`), a separate process that loads the system's
WebKitGTK (4.1, 6.0 or 4.0) at run time. Where there's none, the sign-in card
names the package to install. Not Qt WebEngine: Google refuses to sign in in it
("This browser or app may not be secure"), whatever its User-Agent.

## Adding a new backend

1. Create `backends/<service-name>/`.
2. Write a `manifest.json` (`id`, `name`, `argv`, `protocolVersion`, and
   optionally `name[<language>]` (translated names, e.g. `"name[ru]"`; the
   front shows the one for its language, else `name`), `icon`: a monochrome 24×24 SVG, path relative to the manifest
   — the Qt front tints it to its theme; and `logo`: the service's
   full-color square SVG logo, shown as is on the source's page). Installed
   fronts, the AppImage included, pick up manifests from `backends.d/` in
   their [configuration directory](#backend-discovery-and-supervision), so a
   backend of your own works with a release build too.
3. Implement the protocol methods (`initialize`, `catalog.*`, `playback.*`,
   …) on top of `backends/py-rpc-common`.
4. Make it pass the conformance suite.
5. Translate what it sends to the front (docs/protocol.md §7.8). Each
   backend has its own dictionaries, `<package>/locales/<lang>.py`
   (`STRINGS = {english text: translation}`, for ru, fr, es, de, it, be, pt),
   collected into a `Translator` (`<package>/i18n.py`) that is passed to
   `BackendServer`. Wrap user-visible text in `tr("English text")`; settings
   labels, groups and option labels are looked up in the dictionary by the
   settings store. What more than one backend says, and `rpc_common`'s own
   messages, are in `backends/py-rpc-common/rpc_common/locales/` already. A
   missing entry shows English.

## Translations

The languages are ru, fr, es, de, it, pt and be, besides English (the source
language). The language follows the system or the Language setting, and
reaches the backends too (docs/protocol.md §7.8).

- **Qt fronts and the core**: texts are `tr("…")` in the code, `qsTr("…")` in
  QML; both fronts share one catalog per language,
  `core/translations/cloudmus_<lang>.ts`, compiled into the apps by the build. A
  text is in it once: an English text has one translation wherever it's shown.
  A word that needs two is told apart in the code, the same way in both fronts:
  `tr("Next", "introduction")`. After adding or changing a text, run
  `python3 core/tools/update-translations.py` (needs Qt's `lupdate`; or
  `cmake --build fronts/desktop/build --target update_translations`) and
  translate the entries it names (`linguist`, or edit the `.ts`). Text built
  once in a constructor is fine: a language change replaces the main window; but never
  cache a translated string in a `static`.
- **Backends**: each has its own dictionaries over the common ones
  (`rpc_common/locales/`), see *Adding a new backend*.

## Environment variables

| Variable | Effect |
|---|---|
| `CLOUDMUS_DEV_BACKENDS=1` | Discover backends from this checkout |
| `CLOUDMUS_QT_DEBUG=1` | Write `debug.log` in the [desktop log directory](../README.md#file-locations), same as `--debug` |
| `CLOUDMUS_CALIBRATION_DIR=<dir>` | Keep what the microphone records while the speakers are adjusted, as raw 32-bit float mono; the log tells what was found in each window of it. Also what the check under the music heard, see below |
| `CLOUDMUS_UPDATE_CONNECTIONS=N` | Qt front: download an update over N connections at once (1–6) instead of 5 |
| `CLOUDMUS_HOTKEYS_BACKEND=kglobalaccel\|portal\|x11\|none` | Qt front: use one global-hotkeys mechanism whatever the desktop (to try the portal on KDE, say) |
| `CLOUDMUS_TUI_DEBUG=1` | TUI debug log, `./cloudmus-tui-debug.log` |
| `CLOUDMUS_LOCAL_FOLDER_MUSIC_DIR` | Overrides the local-folder backend's music folder |

## Looking into the check under the music

With `CLOUDMUS_CALIBRATION_DIR` set, the desktop keeps the last 30 windows of
*Keep in step by the microphone while the music plays* in its `sync` folder, one
folder each: `recording.f32` (the microphone, 48 kHz mono), `music.s16` (the
track's part), `window.json` (what was played when, and the settings) and
`result.json`. The log tells the same under `cloudmus.synccheck`.

`sync/tuning.json` is read before every window, so the running player can be tuned
without a build: `levelDb` (the code against the music), `seconds`, `everySeconds`,
`sure` and the rest of `SyncTuning`; `window.json` has them all with their values. `"correct": false` measures without changing
anything.

`cloudmus-sync-lab` (built with `CLOUDMUS_BUILD_CORE_TESTS`) finds the speakers in
what was kept anew, by the player's own code, with other settings if asked:

```bash
build/bin/cloudmus-sync-lab "$CLOUDMUS_CALIBRATION_DIR/sync"
build/bin/cloudmus-sync-lab "$CLOUDMUS_CALIBRATION_DIR/sync/20261230-024500" sure=7 echoSeconds=0.15
```

The recordings are of the room, voices included: delete them when done.

## Crash reports

When the Qt front crashes, it writes `crash-<unix time>.txt` in `crashes/`
under the [desktop log directory](../README.md#file-locations). On macOS and
Linux, an absolute `XDG_STATE_HOME` sets the root for `cloudmus/fronts/qt/`.
The first start after upgrading also moves any logs and crash reports kept
inside the old configuration directory (`Config::migrateLegacyState`). The
report holds the reason, the stack and the last 40 log lines, whether or not
debug logging is on. On Windows a minidump (`.dmp`) is written next to it.
The next start logs the report's path and renames it to `*.reported.txt`, and
only the newest ten are kept.

This local report is written whether or not Sentry is on. A build made with
`CLOUDMUS_SENTRY_DSN` also sends the crash to Sentry (sentry-native, inproc
backend: the event is stored in `crashes/sentry/` and sent at the next
start); the setting and what is sent are in `docs/analytics.md`. Set the
variable when configuring CMake to try it; the tests that need it
(`aCrashWithSentryOnStillLeavesTheLocalReport`, ...) skip in a build without.

In the AppImage, `AppRun` also covers what the app can't: it runs
`cloudmus-qt` as a child and, when that dies before it has installed its crash
reporter (the dynamic linker missing a library, Qt's platform plugin, a
library's constructor), sends one event right away: exit code or signal,
the host's OS, glibc and session, the libraries the linker can't find, and the
start of stdout and stderr as attachments. The app tells it how far it got by
removing the file named in `CLOUDMUS_STARTUP_MARKER`. After an ordinary crash
`AppRun` uploads the event sentry-native stored, so it doesn't wait for the
next start. Both respect the same setting and need a build with
`CLOUDMUS_SENTRY_DSN` (`AppDir/usr/share/cloudmus/sentry-dsn`). To try the
first: `DISPLAY=:99 QT_QPA_PLATFORM=xcb ./CloudMus-….AppImage`. A start that
fails for what the machine lacks is explained in the terminal and not reported
(`environment_failure()` in `report.rs`): no display at all, a
`QT_QPA_PLATFORM` the AppImage doesn't have, the system's libraries on NixOS.

To try crash reporting on a release build (an AppImage, an installed
Windows build), press **Ctrl+Shift+Alt+F12 five times** within three
seconds in any window of the app: it crashes on purpose with a real
segmentation fault. Start the app again and the event goes to Sentry; the
local report is in `crashes/`. A desktop that takes the combination for
itself never delivers it to the app.

Stack frames read `module+offset`. To resolve one of the app's own frames,
pass `addr2line` the offset plus the module's image base, from the build
that shipped (build-windows/bin/ keeps the unstripped Windows exe):

```bash
base=$(x86_64-w64-mingw32-objdump -p build-windows/bin/cloudmus-qt.exe | awk '/^ImageBase/ {print $2}')
x86_64-w64-mingw32-addr2line -f -C -e build-windows/bin/cloudmus-qt.exe $(printf '0x%x' $((0x$base + 0x1a2b3c)))
```

## Branches and git flow

The repository follows [git flow](https://nvie.com/posts/a-successful-git-branching-model/):

| Branch | What |
|---|---|
| `master` | Released versions only: each of its commits is a release, tagged `x.y.z`. Never commit to it directly |
| `develop` | Where work comes together; the default branch on GitHub. Every push to it gets test builds (`.github/workflows/develop.yml`) |
| `feature/<name>` | A new feature, from `develop` |
| `bugfix/<name>` | A fix for something not released yet, from `develop` |
| `release/<x.y.z>` | Preparing a release (changelog), from `develop` |
| `hotfix/<x.y.z>` | An urgent fix to the released version, from `master` |

Tags have no prefix (`0.7.0`, not `v0.7.0`): pushing one publishes a release
(`docs/releasing.md`), and the app's version comes from `git describe`.

The [`git flow`](https://github.com/nvie/gitflow) tool is optional — each
step below is a couple of plain git commands. To set it up after cloning
(the defaults are what this repository uses):

```bash
git flow init -d
```

### A feature

```bash
git flow feature start my-feature      # = git checkout -b feature/my-feature develop
# ... commits ...
```

Then either open a pull request into `develop` (it gets test builds of its
own, see `docs/releasing.md`):

```bash
git flow feature publish my-feature    # = git push -u origin feature/my-feature
```

or merge it yourself:

```bash
git rebase develop                     # catch up first, keeps history readable
git flow feature finish my-feature     # = git checkout develop && git merge --no-ff feature/my-feature
git push origin develop
```

A small, self-contained change can go straight to `develop` as a commit.

### A bug fix for the next release

The same as a feature, on a `bugfix/<name>` branch. `git flow bugfix` exists
only in the git-flow-avh fork; with the original tool use plain git
(`git checkout -b bugfix/<name> develop`, then a pull request or
`git merge --no-ff` into `develop`). A bug that's already in a released
version and can't wait for the next release is a hotfix instead.

### A release

On an up-to-date `develop`: update and tidy up the changelog, move it to a
`release/<x.y.z>` branch as the `Release <x.y.z>` commit, tag that commit,
`git flow release finish -n <x.y.z>` (merges into `master` and `develop`),
and push `master`, `develop` and the tag. The steps and the changelog rules:
`docs/releasing.md`, "Making a release".

### A hotfix

An urgent fix to the released version, made on top of `master` without
whatever is on `develop`. Its version is the next patch: `0.6.3` → `0.6.4`.

```bash
git fetch --tags --force origin
git checkout master && git pull
git flow hotfix start 0.6.4            # = git checkout -b hotfix/0.6.4 master
# ... fix commits (a Sentry crash fix names it: AGENTS.md, "Commits") ...
```

Then release it from the hotfix branch: changelog, `Release 0.6.4` commit,
annotated tag on it, and:

```bash
git flow hotfix finish -n 0.6.4        # merges into master and develop
git push origin master develop 0.6.4
```

The steps: `docs/releasing.md`, "Making a hotfix". If `develop` has moved
on, the merge into it may conflict — resolve it there; the fix must not get
lost from the next release.

`finish` runs with `-n` (no tag) and we tag ourselves, for two reasons: the
tag message (the release notes) comes from a file, which `git flow` can't
take, and a tag on the branch's own `Release` commit is reachable from both
`master` and `develop`, so `git describe` on `develop` counts from the new
version.

## Repository layout

```
protocol/            Protocol schemas (schema/, methods.yaml) + codegen/
backends/            py-rpc-common/ and one folder per service
fronts/              tui/ (Python, Textual), qt/ (C++20, Qt 6)
packaging/appimage/  AppImage build (Dockerfile, build script, apprun/: the Rust AppRun)
packaging/windows/   Windows NSIS build (Dockerfile, build script, installer)
.github/workflows/   Release, develop and pull request builds (build.yml is shared)
docs/                Protocol spec, this guide, Android, Windows, releasing, analytics
docs/plans/          Plans and open work, not how things are now
art/                 Logo and screenshots
```

Releases and the changelog: [`docs/releasing.md`](releasing.md).
