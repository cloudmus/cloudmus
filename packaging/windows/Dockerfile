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

# This archive has the headers, MinGW import library and standard x64 DLL.
# It is the non-v3 Windows build linked from mpv.io/installation/
# (shinchiro/mpv-winbuild-cmake), mirrored in our own "build-deps" release:
# that project keeps its nightly builds for about 40 days only, and a pinned
# one went missing. A newer one goes there too, by hand (gh release upload).
ARG MPV_ARCHIVE=mpv-dev-x86_64-20261111-git-bcde6b93cc.7z
ARG MPV_SHA256=273c079b11ea5575822f972756f4c9a71149a5c10130353abeb8586738938452
RUN curl -fL --retry 3 -o /tmp/mpv.7z \
        "https://github.com/cloudmus/cloudmus/releases/download/build-deps/${MPV_ARCHIVE}" \
    && echo "${MPV_SHA256}  /tmp/mpv.7z" | sha256sum -c - \
    && mkdir -p /opt/mpv/lib \
    && 7z x -y /tmp/mpv.7z -o/opt/mpv >/dev/null \
    && mv /opt/mpv/libmpv.dll.a /opt/mpv/lib/ \
    && rm /tmp/mpv.7z

# libmpv imports vulkan-1.dll directly, and Windows ships it only with a
# GPU driver — without one (a VM, say) libmpv doesn't load at all. The
# Khronos loader alone is enough: with no Vulkan driver it just finds no
# devices, and audio playback never needs one.
ARG VULKAN_RT_VERSION=1.4.357.0
ARG VULKAN_RT_SHA256=a14672efed15aafc7f5a16572d35cd3a3416eadf670aeee3cdf50ee32d5fbf83
RUN curl -fL --retry 3 -o /tmp/vulkan-rt.zip \
        "https://sdk.lunarg.com/sdk/download/${VULKAN_RT_VERSION}/windows/VulkanRT-X64-${VULKAN_RT_VERSION}-Components.zip" \
    && echo "${VULKAN_RT_SHA256}  /tmp/vulkan-rt.zip" | sha256sum -c - \
    && mkdir -p /opt/vulkan-rt \
    && unzip -j -q /tmp/vulkan-rt.zip '*/x64/vulkan-1.dll' '*/VulkanRT-License.txt' -d /opt/vulkan-rt \
    && rm /tmp/vulkan-rt.zip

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
