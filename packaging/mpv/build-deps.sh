#!/usr/bin/env bash
# Builds pinned, static dependencies and one shared libmpv. macOS also
# builds the QuickJS executable bundled with yt-dlp. Requires cmake, meson,
# ninja and pkg-config; Linux additionally needs nasm and platform headers.
# Usage: packaging/mpv/build-deps.sh --target macos|linux|windows|android-<abi> PREFIX
# Keep compatible with macOS's bash 3.2, including empty arrays under set -u.

set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
if [[ $# != 3 || $1 != --target ]]; then
    echo "usage: $0 --target macos|linux|windows|android-<abi> PREFIX" >&2
    exit 2
fi
target=$2
mkdir -p "$3"
prefix=$(cd "$3" && pwd)

arch=$(uname -m)
cache=$prefix/.cache
work=$cache/build-$target-$arch
ffmpeg_target=()
mpv_target=()
libass_target=()
placebo_target=()
# Cross/native files belong to the target branch, shared by all Meson builds.
meson_target=()
asm=()
pkg_config_extra=
case $target in
    macos)
        export MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-12.0}
        jobs=$(sysctl -n hw.ncpu)
        skip_sources=" dav1d mbedtls zlib "
        checksum=(shasum -a 256)
        # Preserve the original audio-only macOS build: no nasm, Objective-C
        # video filters or GPU APIs; TLS uses the system trust store.
        [[ $arch == x86_64 ]] && asm=(--disable-x86asm)
        ffmpeg_target=(--disable-coreimage --disable-appkit --disable-metal --disable-avfoundation
            --enable-securetransport ${asm[@]+"${asm[@]}"}
            --extra-cflags="-mmacosx-version-min=$MACOSX_DEPLOYMENT_TARGET"
            --extra-ldflags="-mmacosx-version-min=$MACOSX_DEPLOYMENT_TARGET")
        libass_target=(-Dcoretext=enabled -Dasm=disabled)
        placebo_target=(-Dopengl=disabled)
        mpv_target=(-Dgl=disabled -Dcoreaudio=enabled -Dc_link_args=-lc++)
        ;;
    linux)
        jobs=$(getconf _NPROCESSORS_ONLN)
        skip_sources=" quickjs mbedtls zlib "
        checksum=(sha256sum)
        pkg_config_extra=${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}
        # OpenSSL 3 is shared with Qt in the AppImage. No ambient codec,
        # TLS or window-system libraries may enter through autodetection.
        ffmpeg_target=(--disable-autodetect --enable-libdav1d --enable-openssl --enable-zlib)
        libass_target=(-Dcoretext=disabled -Dasm=enabled -Drequire-system-font-provider=false)
        placebo_target=(-Dopengl=enabled)
        # The caller supplies the GL context through the render API; mpv
        # needs plain-gl without an X11/Wayland window backend. libplacebo's
        # .pc omits C++. The static libraries inside stay private: libmpv
        # loads before Qt's libraries, and its FreeType (without PNG) took the
        # place of the host's in Qt, which then drew no color emoji.
        mpv_target=(-Dpulse=enabled -Dalsa=enabled -Dgl=enabled -Dplain-gl=enabled
            "-Dc_link_args=['-lstdc++','-Wl,--exclude-libs,ALL']")
        ;;
    windows)
        jobs=$(getconf _NPROCESSORS_ONLN)
        checksum=(sha256sum)
        skip_sources=" quickjs mbedtls "
        mingw=x86_64-w64-mingw32
        # The POSIX variant supplies C++ threading for libplacebo. Keep all
        # compiler runtimes static so Qt's different MinGW cannot supply them.
        export CC=$mingw-gcc-posix CXX=$mingw-g++-posix
        export AR=$mingw-ar RANLIB=$mingw-ranlib STRIP=$mingw-strip
        export PKG_CONFIG_LIBDIR=$prefix/lib/pkgconfig
        mkdir -p "$work"
        cat > "$work/windows.cross" <<EOF
[binaries]
c = '$CC'
cpp = '$CXX'
ar = '$AR'
strip = '$STRIP'
windres = '$mingw-windres'
dlltool = '$mingw-dlltool'
pkg-config = 'pkg-config'

[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'

[properties]
needs_exe_wrapper = true

[built-in options]
c_link_args = ['-static', '-static-libgcc']
cpp_link_args = ['-static', '-static-libgcc', '-static-libstdc++']
EOF
        meson_target=(--cross-file "$work/windows.cross")
        ffmpeg_target=(--disable-autodetect --target-os=mingw32 --arch=x86_64
            --cross-prefix="$mingw-" --enable-cross-compile --cc="$CC" --cxx="$CXX"
            --pkg-config=pkg-config --pkg-config-flags=--static
            --extra-cflags="-I$prefix/include" --extra-ldflags="-L$prefix/lib -static -static-libgcc"
            --enable-libdav1d --enable-schannel --enable-zlib)
        libass_target=(-Dcoretext=disabled -Dasm=enabled -Drequire-system-font-provider=false)
        placebo_target=(-Dopengl=enabled)
        # Qt supplies the GL context: plain-gl enables the render API without
        # gl-win32's own window. mpv links as C, including libplacebo's C++.
        mpv_target=(-Dwasapi=enabled -Dwin32-threads=enabled -Dgl=enabled -Dplain-gl=enabled
            "-Dc_link_args=['-static','-static-libgcc','-static-libstdc++','-lstdc++','-lwinpthread']" -Dstrip=true)
        ;;
    android-arm64-v8a|android-x86_64)
        : "${ANDROID_NDK_ROOT:?Set ANDROID_NDK_ROOT to NDK r26b}"
        android_abi=${target#android-}
        android_api=26
        case $android_abi in
            arm64-v8a) android_triple=aarch64-linux-android; android_cpu=aarch64 ;;
            x86_64) android_triple=x86_64-linux-android; android_cpu=x86_64 ;;
        esac
        case $(uname -s) in
            Linux) ndk_host=linux-x86_64; jobs=$(getconf _NPROCESSORS_ONLN); checksum=(sha256sum) ;;
            Darwin) ndk_host=darwin-x86_64; jobs=$(sysctl -n hw.ncpu); checksum=(shasum -a 256) ;;
            *) echo "build-deps: unsupported Android build host" >&2; exit 2 ;;
        esac
        ndk_bin=$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/$ndk_host/bin
        export CC=$ndk_bin/$android_triple$android_api-clang
        export CXX=$ndk_bin/$android_triple$android_api-clang++
        export AR=$ndk_bin/llvm-ar RANLIB=$ndk_bin/llvm-ranlib STRIP=$ndk_bin/llvm-strip
        export PATH=$repo/.venv/bin:$ndk_bin:$PATH
        # Host .pc files must never leak into the cross-build.
        export PKG_CONFIG_LIBDIR=$prefix/lib/pkgconfig
        skip_sources=" quickjs zlib "
        mkdir -p "$work"
        cat > "$work/android.cross" <<EOF
[binaries]
c = '$CC'
cpp = '$CXX'
ar = '$AR'
strip = '$STRIP'
pkg-config = 'pkg-config'

[host_machine]
system = 'android'
cpu_family = '$android_cpu'
cpu = '$android_cpu'
endian = 'little'

[properties]
needs_exe_wrapper = true
EOF
        meson_target=(--cross-file "$work/android.cross")
        # Apache-2.0 mbedTLS requires LGPLv3 in FFmpeg, without GPL/nonfree.
        # CloudMus registers content:// through mpv's stream callback API;
        # FFmpeg's built-in protocol would reserve the name and reject it.
        ffmpeg_target=(--disable-autodetect --target-os=android --enable-cross-compile
            --arch="$android_cpu" --cc="$CC" --cxx="$CXX" --ar="$AR" --ranlib="$RANLIB"
            --strip="$STRIP" --nm="$ndk_bin/llvm-nm" --pkg-config=pkg-config --pkg-config-flags=--static
            --extra-cflags="-I$prefix/include" --extra-ldflags="-L$prefix/lib"
            --enable-libdav1d --enable-mbedtls --enable-version3 --enable-zlib
            --enable-jni --enable-mediacodec --disable-protocol=android_content)
        libass_target=(-Dcoretext=disabled -Dasm=enabled -Drequire-system-font-provider=false)
        placebo_target=(-Dopengl=enabled)
        # Qt already packages c++_shared; every native library uses that copy.
        mpv_target=(-Daudiotrack=enabled -Dopensles=enabled -Dandroid-media-ndk=enabled
            -Dgl=enabled -Degl-android=enabled -Dplain-gl=enabled -Dc_link_args=-lc++_shared)
        ;;
    *) echo "build-deps: unsupported target: $target" >&2; exit 2 ;;
esac
if [[ $target == macos && -d $repo/.venv/bin ]]; then
    export PATH=$repo/.venv/bin:$PATH
fi
export PKG_CONFIG_PATH=$prefix/lib/pkgconfig$pkg_config_extra
for tool in cmake meson ninja pkg-config; do
    command -v "$tool" >/dev/null || { echo "build-deps: $tool not found" >&2; exit 1; }
done

# Downloads and unpacks one source into $work/<name>-<version>, prints the path.
fetch() {
    # Command substitution disables errexit in bash 3.2: propagate failures
    # explicitly so a failed download or checksum never reaches the build.
    local name=$1 version=$2 url=$3 sha=$4
    local archive=$cache/$name-$version.tar.${url##*.tar.}
    if [[ ! -f $archive ]]; then
        # A mirror may go silent mid-file, and curl alone waits forever: give
        # up on it after 30 s below 1 KB/s, which --retry takes as a timeout.
        curl -fL --retry 3 --connect-timeout 30 --speed-limit 1000 --speed-time 30 \
            -o "$archive.part" "$url" >&2 || return
        mv "$archive.part" "$archive" || return
    fi
    echo "$sha  $archive" | "${checksum[@]}" -c - >&2 || return
    local dir=$work/$name-$version
    rm -rf "$dir" || return
    mkdir -p "$dir" || return
    tar xf "$archive" -C "$dir" --strip-components=1 || return
    echo "$dir"
}

stamp() { echo "$prefix/.built-$1-$2"; }

# meson for all but ffmpeg: static, position-independent (it ends up inside
# libmpv), release, into $prefix.
meson_build() {
    local src=$1
    shift
    meson setup "$src/_build" "$src" --prefix="$prefix" --libdir=lib --buildtype=release \
        -Ddefault_library=static -Db_staticpic=true -Dprefer_static=true ${meson_target[@]+"${meson_target[@]}"} "$@"
    meson compile -C "$src/_build"
    meson install -C "$src/_build"
}

build_ffmpeg() {
    # LGPL only: keep native decoders, demuxers, protocols and lavfi whole
    # for local formats, equalizers, the level analyzer and future video.
    (cd "$1" && ./configure --prefix="$prefix" --enable-static --disable-shared --enable-pic \
        --disable-programs --disable-doc --disable-debug --disable-avdevice \
        --disable-encoders --disable-muxers --disable-indevs --disable-outdevs \
        --disable-sdl2 --disable-xlib --disable-libxcb --disable-vulkan \
        "${ffmpeg_target[@]}" \
        && make -j"$jobs" && make install)
}

# Windows has no system zlib development package in the cross sysroot.
build_zlib() {
    (cd "$1" && ./configure --static --prefix="$prefix" \
        && make -j"$jobs" && make install)
}

build_dav1d() {
    meson_build "$1" -Denable_tools=false -Denable_tests=false
}

build_mbedtls() {
    cmake -S "$1" -B "$1/_build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$android_abi" -DANDROID_PLATFORM="android-$android_api" -DANDROID_STL=c++_shared \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DUSE_SHARED_MBEDTLS_LIBRARY=OFF \
        -DUSE_STATIC_MBEDTLS_LIBRARY=ON -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF
    cmake --build "$1/_build" --parallel "$jobs"
    cmake --install "$1/_build"
}

build_freetype() {
    meson_build "$1" -Dbrotli=disabled -Dbzip2=disabled -Dharfbuzz=disabled -Dpng=disabled -Dzlib=system
}

build_fribidi() {
    meson_build "$1" -Ddocs=false -Dbin=false -Dtests=false
}

build_harfbuzz() {
    meson_build "$1" -Dfreetype=enabled -Dglib=disabled -Dgobject=disabled -Dcairo=disabled \
        -Dicu=disabled -Dcoretext=disabled -Dtests=disabled -Ddocs=disabled -Dutilities=disabled
}

build_libass() {
    # No fontconfig: CloudMus needs lavfi audio, and future subtitles can
    # supply fonts explicitly. macOS retains its Core Text provider.
    meson_build "$1" -Dfontconfig=disabled "${libass_target[@]}" -Ddirectwrite=disabled \
        -Dlibunibreak=disabled -Dtest=disabled -Dcompare=disabled \
        -Dprofile=disabled -Dfuzz=disabled -Dcheckasm=disabled
}

# Header-only, both libplacebo's git submodules, which its tarball lacks.
# It compiles its Vulkan stubs even with Vulkan off.
build_vulkan_headers() {
    mkdir -p "$prefix/include"
    cp -R "$1/include/vulkan" "$1/include/vk_video" "$prefix/include/"
}

build_fast_float() {
    mkdir -p "$prefix/include"
    cp -R "$1/include/fast_float" "$prefix/include/"
}

build_libplacebo() {
    # Linux keeps OpenGL for mpv's render API; macOS stays audio-only.
    meson_build "$1" -Dc_args="-I$prefix/include" -Dcpp_args="-I$prefix/include" -Dvulkan=disabled "${placebo_target[@]}" -Dd3d11=disabled -Ddemos=false \
        -Dtests=false -Dlcms=disabled -Dlibdovi=disabled -Dxxhash=disabled -Dshaderc=disabled \
        -Dglslang=disabled -Dunwind=disabled
}

build_mpv() {
    local fix
    if [[ $target == android-* ]]; then
        for fix in "$here"/patches/android/*.patch; do
            patch -d "$1" -p1 -i "$fix"
        done
    fi
    if [[ $target == macos ]]; then
        # Core Audio calls utils-mac.c, normally built only with Cocoa,
        # which would pull in Swift and video output. Keep the original fix.
        sed -i '' "s|'audio/out/ao_coreaudio_utils.c')|'audio/out/ao_coreaudio_utils.c', 'osdep/utils-mac.c')|" \
            "$1/meson.build"
        grep -q "'osdep/utils-mac.c')" "$1/meson.build"
        # From mpv 0.42.0: an output that failed to open left its device
        # listener behind, and the next device change crashed in it. Drop
        # them when mpv is updated.
        for fix in "$here"/patches/macos/*.patch; do
            patch -d "$1" -p1 -i "$fix"
        done
    fi
    # libplacebo is C++, but its .pc doesn't say so, and mpv links as C.
    meson setup "$1/_build" "$1" --prefix="$prefix" --libdir=lib --buildtype=release \
        -Ddefault_library=shared -Dprefer_static=true -Dauto_features=disabled \
        -Dlibmpv=true -Dcplayer=false -Dgpl=false -Dtests=false -Dbuild-date=false \
        -Dzlib=enabled "${mpv_target[@]}" ${meson_target[@]+"${meson_target[@]}"}
    meson compile -C "$1/_build"
    meson install -C "$1/_build"
    if [[ $target == linux ]]; then
        local leaked
        leaked=$(nm -D --defined-only "$prefix/lib/libmpv.so.2" | awk '$3 !~ /^mpv_/ {print $3}')
        if [[ -n $leaked ]]; then
            echo "build-deps: libmpv exports more than its API:" >&2
            echo "$leaked" | head -20 >&2
            exit 1
        fi
    fi
    [[ $target == macos ]] || return 0
    # meson names it by its absolute path; the app finds it through its rpath
    # (the build directory's link path, the bundle's Frameworks/).
    local lib=$prefix/lib/libmpv.2.dylib
    install_name_tool -id @rpath/libmpv.2.dylib "$lib"
    # A symbol none of its libraries defines links fine and is looked up only
    # when first called, so a missing one surfaces as a crash mid-playback.
    local missing
    missing=$(nm -mu "$lib" | grep "dynamically looked up" || true)
    if [[ -n $missing ]]; then
        echo "build-deps: libmpv has unresolved symbols:" >&2
        echo "$missing" >&2
        # What a fix needs to know: who refers to them, what libmpv links,
        # how it was linked, with which tools.
        local symbol
        for symbol in $(echo "$missing" | awk '{print $3}'); do
            echo "build-deps: referring to $symbol:" >&2
            nm -A "$prefix"/lib/*.a "$1"/_build/libmpv.2.dylib.p/*.o 2>/dev/null |
                awk -v s="$symbol" '$(NF-1) == "U" && $NF == s {print "  " $1}' | sort -u >&2
        done
        echo "build-deps: libmpv links:" >&2
        otool -L "$lib" >&2
        echo "build-deps: link command:" >&2
        grep -A3 "^build libmpv.2.dylib:" "$1/_build/build.ninja" >&2 || true
        ld -v 2>&1 | head -1 >&2
        cc --version | head -1 >&2
        exit 1
    fi
}

# Not a part of libmpv: the JavaScript engine the YouTube backend's yt-dlp
# runs, which build-app.sh puts beside the bundled interpreter. From source,
# for the deployment target.
build_quickjs() {
    cmake -S "$1" -B "$1/_build" -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build "$1/_build" --target qjs_exe
    mkdir -p "$prefix/bin"
    cp "$1/_build/qjs" "$prefix/bin/qjs"
}

mkdir -p "$cache" "$work" "$prefix"
# The list comes in on fd 3: configure, make and meson inherit stdin, and one
# that read it would silently skip the rest of the list.
while read -r name version url sha <&3; do
    [[ -n $name && $name != \#* ]] || continue
    # macOS's codec set is unchanged; QuickJS is already bundled separately
    # on Linux. Keep the source list shared, selection target-specific.
    [[ $skip_sources != *" $name "* ]] || continue
    if [[ -f $(stamp "$name" "$version") ]]; then
        echo "build-deps: $name $version already built"
        continue
    fi
    echo "build-deps: building $name $version for $target/$arch"
    src=$(fetch "$name" "$version" "$url" "$sha")
    "build_$name" "$src"
    # Everything needed is in $prefix now. CI caches the whole prefix: the
    # trees would make up most of it, and FFmpeg's has files only their owner
    # reads (root, in the Docker builds), which fails saving the cache.
    rm -rf "$src"
    touch "$(stamp "$name" "$version")"
done 3< "$here/sources.txt"
echo "build-deps: done, PKG_CONFIG_PATH=$prefix/lib/pkgconfig"
