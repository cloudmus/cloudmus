# Developing for Windows

Everything Windows-specific is built and tried out from Linux: a Docker image
cross-builds the app with the official Qt MinGW toolchain (Windows CMake
under Wine) and libmpv with Ubuntu MinGW on Linux,
and the host's Wine runs the result. Neither replaces a real Windows machine
for how things look (see [What Wine can't tell](#what-wine-cant-tell)).

Windows-only code sits behind `Q_OS_WIN`, or in `*Win.cpp` files listed under
`if(WIN32)` in `fronts/desktop/CMakeLists.txt`. A Linux build doesn't compile any
of it, so passing Linux tests says nothing about it: build for Windows too.

## Building

The full installer, once and for packaging changes (slow: it also bundles
Python and the backends):

```bash
./build-windows.sh     # -> dist/CloudMus-<version>-x86_64-Setup.exe, dist/windows-stage/
```

Set `CLOUDMUS_WINDOWS_IMAGE` to use a separate builder image tag for a
worktree (default `cloudmus-windows-builder`). The Qt download layers precede
the dependency build tools in the Dockerfile and stay cached.

The build calls `packaging/mpv/build-deps.sh --target windows build-windows-deps`
before CMake. This prefix is cached in CI by `packaging/mpv/**`; delete it to
force a clean dependency rebuild after changing options locally. It contains
`bin/libmpv-2.dll`, `lib/libmpv.dll.a` and `include/mpv/`. Static dependencies
come from `packaging/mpv/sources.txt`: FFmpeg keeps its native decoders and
whole lavfi, plus dav1d. mpv enables WASAPI and OpenGL's render API
(`plain-gl`, with the caller supplying the context), without its own GL
windows, Vulkan, D3D11 or Lua. The YouTube backend resolves stream URLs with
the bundled `yt_dlp` Python library; no mpv script hook is needed.

FFmpeg uses schannel and Windows' certificate store, so mpv needs no certifi
CA path. Compiler runtimes are linked into libmpv, independently of Qt's
MinGW runtime DLLs. Both Ubuntu MinGW and Qt's MinGW 13.1 use `msvcrt.dll`;
no CRT override is needed. The boundary remains libmpv's C API, with
`mpv_free` releasing memory allocated by libmpv.

After that, to check that a change compiles and links for Windows, rebuild
just the exe, incrementally, in the same image:

```bash
docker run --rm -v "$PWD":/workspace:z -w /workspace \
    cloudmus-windows-builder bash packaging/windows/build-exe-in-docker.sh
# -> build-windows/bin/cloudmus-qt.exe
```

- `build-windows/` and `dist/windows-stage/` belong to root (made inside the
  container). Don't write into them from the host; put your own scripts and
  scratch files elsewhere.
- Only one build at a time: both commands share `build-windows/`. Don't start
  one while someone else's `./build-windows.sh` is running.
- Don't edit sources while a build runs: Ninja can pick up a half-applied
  change, and the link fails with confusing undefined references.

## Running under Wine

```bash
packaging/windows/run-in-wine.sh                  # a window on your display
packaging/windows/run-in-wine.sh --shot out.png   # headless: Xvfb, one screenshot
```

It runs a copy of `dist/windows-stage/`, with `build-windows/bin/cloudmus-qt.exe`
laid over it when that one is newer. The Wine prefix is its own
(`$CLOUDMUS_WINE_DIR`, default `/tmp/cloudmus-wine`), so `~/.wine` isn't
touched. The debug log is on. Headless mode waits `SHOT_DELAY` seconds (default
25) before the screenshot, and then kills Wine and Xvfb.

Under Wine the app really works: the online backends start from the bundled Python,
the Rust local-folder backend sees `~/Music`, and the sign-in flows start. Keep
that in mind: a run can start OAuth device flows against real services.

Windows settings the app reads come from the prefix's registry, set with
`WINEPREFIX=… wine reg add …` before a run (or by editing
`$CLOUDMUS_WINE_DIR/prefix/user.reg`). For example, ClearType, which the app
follows for text smoothing:

```bash
for kv in "FontSmoothing REG_SZ 2" "FontSmoothingType REG_DWORD 2" \
          "FontSmoothingOrientation REG_DWORD 1"; do
    set -- $kv
    WINEPREFIX=/tmp/cloudmus-wine/prefix wine reg add 'HKCU\Control Panel\Desktop' \
        /v "$1" /t "$2" /d "$3" /f
done
```

With it on, zoomed-in glyph edges in a screenshot show color fringes; with
`FontSmoothingType` 1 (grayscale) they don't.

## What Wine can't tell

Wine checks that the Windows build starts, runs and lays out correctly. It
doesn't reproduce Windows' own rendering and shell, so check these on a real
Windows 10/11 and say so when handing a change over:

- how fonts look: DirectWrite and FreeType look the same under Wine
  (whether ClearType is on does show, see above);
- DWM: glass (acrylic, blur), window cloaking, the dark title bar;
- tray icons, tray balloons and their sound, the taskbar's color scheme;
- signing in to a source in a window (WebView2);
- fractional display scaling (125%, 150%);
- WASAPI on real audio devices, schannel HTTPS with Windows' certificate
  store, and startup on systems without a GPU driver.

For a packaged backend check, run `packaging/windows/smoke.py` with the
bundled `python/python.exe` under Wine, passing the stage directory as a
Windows path. Use a separate `CLOUDMUS_WINE_DIR` for each review. Local
format playback and lavfi can also be tested through libmpv's C API with
`ctypes` in that interpreter and `ao=null`; this does not check WASAPI.
