FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive \
    WINEARCH=win64 \
    WINEPREFIX=/opt/cloudmus-wine \
    WINEDEBUG=-all

# The proxy (build-windows.sh passes it as --build-arg) is one of Docker's
# predefined build arguments, deliberately not declared: every RUN sees it,
# while the image and its layer cache don't (see the AppImage's Dockerfile).

RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates curl git python3 python3-venv python3-pip \
        p7zip-full unzip wine wine64 xvfb xauth nsis file \
    && rm -rf /var/lib/apt/lists/*

RUN python3 -m venv /opt/build-python && \
    /opt/build-python/bin/pip install --no-cache-dir \
        aqtinstall==3.3.0 jinja2 pyyaml build wheel
ENV PATH=/opt/build-python/bin:$PATH

# The Windows Qt tools (moc, windeployqt) and compiler run under Wine,
# alongside Windows CMake and Ninja. This keeps one ABI throughout.
ARG QT_VERSION=6.9.3
RUN aqt install-qt windows desktop "${QT_VERSION}" win64_mingw --outputdir /opt/qt
RUN aqt install-tool windows desktop tools_mingw1310 qt.tools.win64_mingw1310 --outputdir /opt/qt

ARG CMAKE_VERSION=3.31.6
RUN curl -fL --retry 3 -o /tmp/cmake.zip \
        "https://github.com/Kitware/CMake/releases/download/v${CMAKE_VERSION}/cmake-${CMAKE_VERSION}-windows-x86_64.zip" \
    && unzip -q /tmp/cmake.zip -d /opt \
    && mv "/opt/cmake-${CMAKE_VERSION}-windows-x86_64" /opt/windows-cmake \
    && rm /tmp/cmake.zip

ARG NINJA_VERSION=1.12.1
RUN mkdir -p /opt/windows-ninja && \
    curl -fL --retry 3 -o /tmp/ninja.zip \
        "https://github.com/ninja-build/ninja/releases/download/v${NINJA_VERSION}/ninja-win.zip" \
    && unzip -q /tmp/ninja.zip -d /opt/windows-ninja \
    && rm /tmp/ninja.zip

ARG PYTHON_VERSION=3.13.7
RUN curl -fL --retry 3 -o /opt/python-embed.zip \
    "https://www.python.org/ftp/python/${PYTHON_VERSION}/python-${PYTHON_VERSION}-embed-amd64.zip"

# QuickJS-ng: the JavaScript engine the bundled yt-dlp runs YouTube's
# challenges in.
ARG QUICKJS_VERSION=0.18.0
ARG QUICKJS_SHA256=ff03398d74ea6e6bd3a8e58058f7003225abcac229d7d57775b7aaae812a49c7
RUN curl -fL --retry 3 -o /opt/qjs.exe \
        "https://github.com/quickjs-ng/quickjs/releases/download/v${QUICKJS_VERSION}/qjs-windows-x86_64.exe" \
    && echo "${QUICKJS_SHA256}  /opt/qjs.exe" | sha256sum -c -

RUN mkdir -p "${WINEPREFIX}" && xvfb-run -a wineboot --init && wineserver -w

# sentry-native for crash reports, here rather than fetched by CMake: under
# Wine its downloader would need the proxy too. The release archive has the
# submodules in it.
ARG SENTRY_NATIVE_VERSION=0.9.1
RUN curl -fL --retry 3 -o /tmp/sentry-native.zip \
        "https://github.com/getsentry/sentry-native/releases/download/${SENTRY_NATIVE_VERSION}/sentry-native.zip" \
    && mkdir -p /opt/sentry-native \
    && unzip -q /tmp/sentry-native.zip -d /opt/sentry-native \
    && rm /tmp/sentry-native.zip

# The installer's banners, rendered from SVG (make-installer-bitmaps.sh).
# Last, so adding it didn't invalidate the layers above.
RUN apt-get update && apt-get install -y --no-install-recommends \
        librsvg2-bin imagemagick \
    && rm -rf /var/lib/apt/lists/*

# TagLib, which writes the tags and cover of a saved track — here for the
# same reason as sentry-native above: under Wine CMake's own downloader
# would need the proxy too. The release archive has utfcpp in it. Last, so
# adding it didn't invalidate the layers above.
ARG TAGLIB_VERSION=2.3.2
ARG TAGLIB_SHA256=3ca2d8afaa7f1cf7f6ed10e511ebc368bfacd6dcaa3dbfa690b89e502e8963dc
RUN curl -fL --retry 3 -o /tmp/taglib.tar.gz \
        "https://github.com/taglib/taglib/releases/download/v${TAGLIB_VERSION}/taglib-${TAGLIB_VERSION}.tar.gz" \
    && echo "${TAGLIB_SHA256}  /tmp/taglib.tar.gz" | sha256sum -c - \
    && mkdir -p /opt/taglib \
    && tar -xzf /tmp/taglib.tar.gz -C /opt/taglib --strip-components=1 \
    && rm /tmp/taglib.tar.gz

# Rust builds the native local-folder backend with the Windows GNU ABI.
ARG RUST_VERSION=1.98.0
ENV RUSTUP_HOME=/opt/rustup CARGO_HOME=/opt/cargo
ENV PATH=/opt/cargo/bin:$PATH
RUN apt-get update && apt-get install -y --no-install-recommends gcc-mingw-w64-x86-64 \
    && rm -rf /var/lib/apt/lists/* \
    && curl -fsSL --retry 3 https://sh.rustup.rs -o /tmp/rustup.sh \
    && sh /tmp/rustup.sh -y --profile minimal --no-modify-path --default-toolchain "${RUST_VERSION}" \
        --target x86_64-pc-windows-gnu \
    && rm /tmp/rustup.sh
# Cargo's procedural macros link for the Linux host even during a cross-build.
RUN apt-get update && apt-get install -y --no-install-recommends gcc libc6-dev \
    && rm -rf /var/lib/apt/lists/*

# libmpv is cross-built on Linux, outside Wine. Keep this after Qt so
# changing the dependency build never downloads the Qt toolchain again.
RUN apt-get update && apt-get install -y --no-install-recommends \
        g++-mingw-w64-x86-64 make cmake ninja-build pkg-config nasm xz-utils \
    && rm -rf /var/lib/apt/lists/* \
    && pip install --no-cache-dir meson glad2

# ccache for the Windows compiler, run under Wine like the rest of the
# toolchain: build-in-docker.sh puts it on the PATH, fronts/desktop's CMake finds it there.
ARG CCACHE_VERSION=4.14.4
ARG CCACHE_SHA256=e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e
RUN curl -fL --retry 3 -o /tmp/ccache.zip \
        "https://github.com/ccache/ccache/releases/download/v${CCACHE_VERSION}/ccache-${CCACHE_VERSION}-windows-x86_64.zip" \
    && echo "${CCACHE_SHA256}  /tmp/ccache.zip" | sha256sum -c - \
    && unzip -q /tmp/ccache.zip -d /tmp/ccache \
    && mkdir -p /opt/windows-ccache \
    && find /tmp/ccache -name '*.exe' -exec mv {} /opt/windows-ccache/ \; \
    && rm -rf /tmp/ccache /tmp/ccache.zip

# WebView2's SDK, for the sign-in window: its header and the loader that ships
# with the app. The browser itself is the system's.
ARG WEBVIEW2_VERSION=1.0.4370.26
ARG WEBVIEW2_SHA256=1c0dacac84b70109b3fd42f90c53a0ba942abc3a87590d7a4e0ccd86e4a06cf4
RUN curl -fL --retry 3 -o /tmp/webview2.zip \
        "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${WEBVIEW2_VERSION}/microsoft.web.webview2.${WEBVIEW2_VERSION}.nupkg" \
    && echo "${WEBVIEW2_SHA256}  /tmp/webview2.zip" | sha256sum -c - \
    && unzip -q /tmp/webview2.zip -d /opt/webview2 \
    && rm /tmp/webview2.zip
