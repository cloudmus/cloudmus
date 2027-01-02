# cloudmus-core: everything below the view — backends, playback, state,
# settings, view models — with no Qt Widgets (see core/AGENTS.md). Shared
# by the desktop front and the mobile one (fronts/mobile), which add this
# directory; so what only the desktop needs (hotkeys, installing updates,
# crash reports) is in cloudmus-desktop-core instead, and paths are absolute.
#
# Expects from the including project: C++20, AUTOMOC, the Qt6 Core, Gui and
# Network targets, and a cloudmus-mpv target.

if(NOT CLOUDMUS_REPO_ROOT)
    get_filename_component(CLOUDMUS_REPO_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/.. ABSOLUTE)
endif()

# --- protocol/codegen: regenerate core/generated/ whenever the schema
# or methods change, before anything tries to #include it. Requires Python +
# jinja2/pyyaml at configure/build time — see protocol/README.md and the
# plan's "Generated code: gitignored" note for why this tradeoff was made.
# Prefer the repo's own .venv (where the rest of the project already
# installs jinja2/pyyaml, see backends/py-rpc-common) over a bare system
# python3 that likely doesn't have them — but only as a default: guarded
# by `if(NOT PYTHON3_EXECUTABLE)` so an explicit `-DPYTHON3_EXECUTABLE=`
# on the cmake command line wins instead. Needed for the AppImage Docker
# build (see packaging/appimage/build-in-docker.sh): the host repo's own
# .venv gets bind-mounted into the container along with everything else,
# so `EXISTS .venv/bin/python3` is still true in there, but that venv was
# created against the host's Python and doesn't resolve its packages
# correctly under the container's different Python/filesystem — it
# "exists" but can't actually see jinja2, unlike the container's own
# system python3 which build-in-docker.sh installs jinja2/pyyaml into.

option(CLOUDMUS_PREGENERATED_PROTOCOL "Use generated protocol sources already present in the checkout" OFF)
# Python is only needed to generate the protocol sources; a build that uses
# the pregenerated ones (the Windows one, under Wine's CMake with no Python
# at all) must not require it.
if(NOT CLOUDMUS_PREGENERATED_PROTOCOL)
    if(NOT PYTHON3_EXECUTABLE)
        if(EXISTS ${CLOUDMUS_REPO_ROOT}/.venv/bin/python3)
            set(PYTHON3_EXECUTABLE ${CLOUDMUS_REPO_ROOT}/.venv/bin/python3)
        else()
            find_program(PYTHON3_EXECUTABLE NAMES python3 python REQUIRED)
        endif()
    endif()
endif()
set(GENERATED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/generated)
set(GENERATED_CPP_STAMP ${CMAKE_CURRENT_BINARY_DIR}/generated_cpp.stamp)

file(GLOB_RECURSE PROTOCOL_SCHEMA_FILES ${CLOUDMUS_REPO_ROOT}/protocol/schema/*.yaml)

# The generated sources are listed as outputs, not just the stamp: on a
# fresh checkout they don't exist yet (gitignored), and CMake refuses to
# configure with a missing source file unless it knows a rule produces it.
if(NOT CLOUDMUS_PREGENERATED_PROTOCOL)
add_custom_command(
    OUTPUT ${GENERATED_CPP_STAMP}
           ${GENERATED_DIR}/Models.h
           ${GENERATED_DIR}/RpcMethods.h
           ${GENERATED_DIR}/RpcMethods.cpp
    COMMAND ${PYTHON3_EXECUTABLE} ${CLOUDMUS_REPO_ROOT}/protocol/codegen/generate.py --lang cpp
    COMMAND ${CMAKE_COMMAND} -E touch ${GENERATED_CPP_STAMP}
    WORKING_DIRECTORY ${CLOUDMUS_REPO_ROOT}
    DEPENDS ${CLOUDMUS_REPO_ROOT}/protocol/methods.yaml
            ${PROTOCOL_SCHEMA_FILES}
            ${CLOUDMUS_REPO_ROOT}/protocol/codegen/generate.py
            ${CLOUDMUS_REPO_ROOT}/protocol/codegen/schema_ir.py
            ${CLOUDMUS_REPO_ROOT}/protocol/codegen/cpprender.py
    COMMENT "Regenerating core/generated/ from protocol/"
    VERBATIM
)
add_custom_target(protocol_codegen_cpp DEPENDS ${GENERATED_CPP_STAMP})
else()
    foreach(source Models.h RpcMethods.h RpcMethods.cpp)
        if(NOT EXISTS "${GENERATED_DIR}/${source}")
            message(FATAL_ERROR "Missing pregenerated protocol file: ${GENERATED_DIR}/${source}")
        endif()
    endforeach()
    add_custom_target(protocol_codegen_cpp)
endif()

# cloudmus-common (Qt Core/Gui alone: the language, the About data, the
# cover aura) is a directory of its own, so the mobile front's UI process,
# which links none of cloudmus-core, can add it by itself.
if(NOT TARGET cloudmus-common)
    add_subdirectory(common)
endif()

add_library(cloudmus-core STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Rpc/NdjsonTransport.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Rpc/BackendManifest.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Rpc/RpcClient.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Rpc/SourceManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Rpc/HostMedia.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Rpc/AuthStates.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/AudioPlayer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/AudioFileProbe.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/SideStream.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/WaveFile.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/PcmDecoder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/SoundTimeline.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/StreamRelay.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/DiskSpace.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/NetworkPool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/StreamDownload.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/TrackCache.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/Preloader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/PlaybackController.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/BeatDetector.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/LevelFeed.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback/CuePlayer.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/Config/Paths.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Config/Settings.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Net/ProxyRouting.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Net/NetworkErrors.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Net/ParallelDownload.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Net/ProxyTunnel.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/History/PlaybackHistory.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Library/SavedItems.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Library/TrackStates.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Library/DownloadPaths.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Library/TrackFile.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/Covers/CoverArtCache.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/Core.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/Analytics.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/SourceSession.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/PlaylistEditing.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/TrackDeletion.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/TrackFetch.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/ListeningTime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/Connectivity.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App/Outbox.cpp


    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/AudioPulse.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/LogoSound.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/RemoteControl.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/ConnectionStatus.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/Messages.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/NowPlaying.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/SidebarModel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/Sources.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/ActivePlaylist.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/ActiveTracks.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/AlbumAbout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/AlbumAbout.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/OpenArtist.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/Search.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/OpenPlaylist.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/TrackActions.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/TrackFilterModel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/SourcePage.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/SourceSettings.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/Downloads.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/Preload.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/Caching.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/TrackListModel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/UpdateScreen.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel/HighlightsScreen.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/Highlights/Feed.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Highlights/Rules.cpp


    ${CMAKE_CURRENT_SOURCE_DIR}/src/Timing/Debounce.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Timing/Throttle.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/Update/ReleaseFeed.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Update/UpdateChecker.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Update/UpdateDownloader.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/CalibrationCode.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/CalibrationSignal.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/CalibrationTuning.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Fourier.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/MusicFrames.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/HiddenCode.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/HiddenCodeSearch.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/PlayedPace.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/SyncWindow.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/SyncCheck.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/DeliveryLoad.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/MicrophoneCapture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Addresses.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Api.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Guests.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/SoundEncoder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Speakers.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Handles.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/HttpServer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Key.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Texts.cpp

    ${GENERATED_DIR}/RpcMethods.cpp
)
add_dependencies(cloudmus-core protocol_codegen_cpp)

# The work on the sound itself is some fifteen times slower unoptimized: the
# check under the music can't keep up in a debug build, nor can its tests.
if(NOT MSVC)
    set_source_files_properties(
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/CalibrationCode.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/CalibrationSignal.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/Fourier.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/HiddenCode.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/HiddenCodeSearch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/MusicFrames.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/PlayedPace.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote/SyncWindow.cpp
        PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>" SKIP_PRECOMPILE_HEADERS ON)
endif()

# GCC 10 miscompiles our coroutines: a braced temporary inside a co_await
# expression (`co_await f(Params { a, b })`) is destroyed twice, which
# over-releases the QStrings in it and corrupts the heap much later, far
# from the cause. Builds fine and passes most tests, so refuse it outright.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 11)
    message(FATAL_ERROR "GCC ${CMAKE_CXX_COMPILER_VERSION} miscompiles C++20 coroutines; "
        "use GCC 11+ or Clang (the AppImage build uses clang-19, see packaging/appimage/Dockerfile)")
endif()

# GCC needs this explicitly for C++20 coroutines (Rpc::Task<T>,
# co_await/co_return in RpcClient/PlaybackController/etc.) on older
# versions — a no-op on toolchains where coroutines are already enabled
# unconditionally under -std=c++20. PUBLIC: every user of Rpc::Task needs
# it too.
target_compile_options(cloudmus-core PUBLIC
    $<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fcoroutines>
)

target_compile_definitions(cloudmus-core PRIVATE
    CLOUDMUS_DEV_REPO_ROOT="${CLOUDMUS_REPO_ROOT}"
)

# The logo's sound (Playback::CuePlayer, Cue::Logo): in the core, as the
# mobile front plays it from its playback service, which has no other resources.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/resources/sounds/cloudmus-logo.mp3
    PROPERTIES QT_RESOURCE_ALIAS cloudmus-logo.mp3)
qt_add_resources(cloudmus-core "logoSound" PREFIX "/sounds"
    FILES ${CMAKE_CURRENT_SOURCE_DIR}/resources/sounds/cloudmus-logo.mp3)

set(webRemoteFiles
    web/index.html
    web/app.js
    web/style.css
    web/sync/awake.js
    web/sync/clock.js
    web/sync/decode.js
    web/sync/pcm.js
    web/sync/speaker.js
    web/sync/meter.js
    web/sync/pace.js
    web/sync/telemetry.js
    fonts/Manrope-Regular.ttf
    fonts/Manrope-SemiBold.ttf
    fonts/Manrope-Bold.ttf
    icons/logo.svg
    icons/symbols/add.svg
    icons/symbols/album.svg
    icons/symbols/arrow_back.svg
    icons/symbols/arrow_downward.svg
    icons/symbols/arrow_upward.svg
    icons/symbols/close.svg
    icons/symbols/cloud_off.svg
    icons/symbols/delete.svg
    icons/symbols/expand_more.svg
    icons/symbols/history.svg
    icons/symbols/more_vert.svg
    icons/symbols/music_note.svg
    icons/symbols/open_in_new.svg
    icons/symbols/pause.svg
    icons/symbols/person.svg
    icons/symbols/play_arrow.svg
    icons/symbols/playlist_add.svg
    icons/symbols/playlist_play.svg
    icons/symbols/public.svg
    icons/symbols/remove.svg
    icons/symbols/repeat.svg
    icons/symbols/repeat_one.svg
    icons/symbols/search.svg
    icons/symbols/shuffle.svg
    icons/symbols/skip_next.svg
    icons/symbols/skip_previous.svg
    icons/symbols/mic.svg
    icons/symbols/speaker.svg
    icons/symbols/videocam.svg
    icons/symbols/volume_down.svg
    icons/symbols/volume_up.svg
)
set(webRemoteResources)
foreach(file IN LISTS webRemoteFiles)
    set(path "${CMAKE_CURRENT_SOURCE_DIR}/resources/${file}")
    string(REGEX REPLACE "^web/|^icons/symbols/" "" alias "${file}")
    if(file MATCHES "^icons/symbols/")
        set(alias "icons/${alias}")
    endif()
    set_source_files_properties("${path}" PROPERTIES QT_RESOURCE_ALIAS "${alias}")
    list(APPEND webRemoteResources "${path}")
endforeach()
qt_add_resources(cloudmus-core "webRemote" PREFIX "/web-remote" FILES ${webRemoteResources})

target_include_directories(cloudmus-core PUBLIC
    ${GENERATED_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Rpc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Playback
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Config
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Net
    ${CMAKE_CURRENT_SOURCE_DIR}/src/History
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Library
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Covers
    ${CMAKE_CURRENT_SOURCE_DIR}/src/App
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ViewModel
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Timing
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Update
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Highlights
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WebRemote
)

target_include_directories(cloudmus-core SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio)
if(APPLE)
    target_link_libraries(cloudmus-core PRIVATE "-framework AudioToolbox" "-framework AudioUnit"
        "-framework CoreAudio" "-framework CoreFoundation")
elseif(WIN32)
    target_link_libraries(cloudmus-core PRIVATE cfgmgr32)
elseif(UNIX AND NOT ANDROID)
    target_link_libraries(cloudmus-core PRIVATE ${CMAKE_DL_LIBS})
endif()

target_link_libraries(cloudmus-core PUBLIC
    cloudmus-common
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    cloudmus-mpv
)

# TagLib writes the tags and cover of a saved track (Library::saveTrackFile).
# 2.2 or newer: WebM, which YouTube's audio often is, arrived in 2.2. Built
# statically from its release archive (utfcpp is in it) unless the system
# has a new enough one.
find_package(TagLib 2.2 CONFIG QUIET)
if(TagLib_FOUND)
    target_link_libraries(cloudmus-core PUBLIC TagLib::tag)
else()
    include(FetchContent)
    set(CLOUDMUS_BUILD_SHARED_LIBS_SAVED ${BUILD_SHARED_LIBS})
    set(CLOUDMUS_BUILD_TESTING_SAVED ${BUILD_TESTING})
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_TESTING OFF)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_BINDINGS OFF CACHE BOOL "" FORCE)
    set(WITH_ZLIB OFF CACHE BOOL "" FORCE) # only for compressed ID3v2 frames
    FetchContent_Declare(taglib
        URL https://github.com/taglib/taglib/releases/download/v2.3.2/taglib-2.3.2.tar.gz
        URL_HASH SHA256=3ca2d8afaa7f1cf7f6ed10e511ebc368bfacd6dcaa3dbfa690b89e502e8963dc
        DOWNLOAD_EXTRACT_TIMESTAMP ON)
    FetchContent_MakeAvailable(taglib)
    set(BUILD_SHARED_LIBS ${CLOUDMUS_BUILD_SHARED_LIBS_SAVED})
    set(BUILD_TESTING ${CLOUDMUS_BUILD_TESTING_SAVED})
    # In the tree TagLib's headers sit in a directory per format and find
    # each other by bare name (they are flattened only when installed).
    file(GLOB_RECURSE _taglib_headers "${taglib_SOURCE_DIR}/taglib/*.h")
    set(_taglib_dirs "${taglib_BINARY_DIR}")
    foreach(_header ${_taglib_headers})
        get_filename_component(_dir "${_header}" DIRECTORY)
        list(APPEND _taglib_dirs "${_dir}")
    endforeach()
    list(REMOVE_DUPLICATES _taglib_dirs)
    # PUBLIC: the track file tests read the tags back with it.
    target_include_directories(cloudmus-core PUBLIC ${_taglib_dirs})
    target_link_libraries(cloudmus-core PUBLIC tag)
endif()

# Keep the guest codecs the same across platforms, even if libmpv has its
# own copies. The third-party options are local to this function.
function(cloudmus_add_speaker_codecs)
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_TESTING OFF)
    set(CMAKE_AUTOMOC OFF)
    set(CMAKE_AUTORCC OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(CMAKE_C_VISIBILITY_PRESET hidden)
    set(OPUS_BUILD_SHARED_LIBRARY OFF)
    set(OPUS_BUILD_TESTING OFF)
    set(OPUS_BUILD_PROGRAMS OFF)
    set(BUILD_PROGRAMS OFF)
    set(BUILD_EXAMPLES OFF)
    set(BUILD_DOCS OFF)
    set(BUILD_CXXLIBS OFF)
    set(WITH_OGG OFF)
    set(INSTALL_MANPAGES OFF)
    set(ENABLE_MULTITHREADING OFF)
    # GitHub first: the AppImage's Debian 11 doesn't trust xiph.org's certificate.
    FetchContent_Declare(opus
        URL https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz
            https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz
        URL_HASH SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
        DOWNLOAD_EXTRACT_TIMESTAMP ON)
    set(flac_release flac-1.5.0)
    if(CMAKE_HOST_WIN32)
        # CMake under Wine cannot extract the Unicode names in FLAC's test
        # fixtures. Extract the sources and CMake support files we build.
        set(flac_extract DOWNLOAD_NO_EXTRACT ON
            PATCH_COMMAND "${CMAKE_COMMAND}" -E tar xf "<DOWNLOADED_FILE>" --
                "${flac_release}/CMakeLists.txt" "${flac_release}/cmake"
                "${flac_release}/config.cmake.h.in" "${flac_release}/flac-config.cmake.in"
                "${flac_release}/include" "${flac_release}/src" "${flac_release}/COPYING.Xiph"
            COMMAND "${CMAKE_COMMAND}" -E copy_directory "${flac_release}" .
            COMMAND "${CMAKE_COMMAND}" -E rm -r "${flac_release}")
    else()
        set(flac_extract DOWNLOAD_EXTRACT_TIMESTAMP ON)
    endif()
    FetchContent_Declare(flac
        URL https://github.com/xiph/flac/releases/download/1.5.0/${flac_release}.tar.xz
            https://downloads.xiph.org/releases/flac/${flac_release}.tar.xz
        URL_HASH SHA256=f2c1c76592a82ffff8413ba3c4a1299b6c7ab06c734dee03fd88630485c2b920
        ${flac_extract})
    FetchContent_MakeAvailable(opus flac)
    set_property(DIRECTORY "${opus_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
    set_property(DIRECTORY "${flac_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
    target_compile_definitions(opus PRIVATE OPUS_EXPORT=)
    target_link_libraries(cloudmus-core PRIVATE Opus::opus FLAC::FLAC)
endfunction()
cloudmus_add_speaker_codecs()

# --- tests (QtTest). cloudmus-core-test-support — the fake backend and the
# helpers — is for the fronts' own tests too. cloudmus-core-tests, the core's
# own, are built when the including project asks (the desktop front does):
# `ctest`, or run bin/cloudmus-core-tests.
option(CLOUDMUS_BUILD_CORE_TESTS "Build the core's own tests (cloudmus-core-tests)" OFF)
if(BUILD_TESTING AND NOT ANDROID)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_library(cloudmus-core-test-support STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/FakeBackend.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/FakeBackend.h
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/FakeUpstream.h
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/LottieSample.h
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/TestRunner.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/TestRunner.h
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/TestSupport.h
    )
    target_include_directories(cloudmus-core-test-support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(cloudmus-core-test-support PUBLIC cloudmus-core Qt6::Test)

    # Gives ctest a test binary in parts, which `ctest -j` runs side by side:
    # one per XTest.cpp, its class being XTest. SPLIT names the classes too long
    # for that, each followed by the number of parts to cut it into. CLASSES
    # takes the place of the files' names. Run by hand without arguments, the
    # binary runs them all.
    function(cloudmus_add_tests target)
        cmake_parse_arguments(arg "" "" "CLASSES;SPLIT;ENVIRONMENT" ${ARGN})
        set(classes ${arg_CLASSES})
        if(NOT classes)
            get_target_property(sources ${target} SOURCES)
            list(FILTER sources INCLUDE REGEX "Test\\.cpp$")
            foreach(source ${sources})
                cmake_path(GET source STEM class)
                list(APPEND classes ${class})
            endforeach()
        endif()
        set(tests)
        foreach(class ${classes})
            list(FIND arg_SPLIT ${class} at)
            if(at EQUAL -1)
                add_test(NAME ${target}.${class} COMMAND ${target} --only ${class})
                list(APPEND tests ${target}.${class})
                continue()
            endif()
            math(EXPR at "${at} + 1")
            list(GET arg_SPLIT ${at} parts)
            foreach(part RANGE 1 ${parts})
                add_test(NAME ${target}.${class}.${part} COMMAND ${target} --only ${class} --part ${part}/${parts})
                list(APPEND tests ${target}.${class}.${part})
            endforeach()
        endforeach()
        set_tests_properties(${tests} PROPERTIES ENVIRONMENT "${arg_ENVIRONMENT}")
        # Without a home of their own (TestRunner.h) they'd share their files.
        if(WIN32)
            set_tests_properties(${tests} PROPERTIES RESOURCE_LOCK cloudmus-test-home)
        endif()
    endfunction()

    if(CLOUDMUS_BUILD_CORE_TESTS)
        add_executable(cloudmus-core-tests
            tests/main.cpp
            tests/ActivePlaylistTest.cpp
            tests/AlbumAboutTest.cpp
            tests/AnalyticsTest.cpp
            tests/AudioFileProbeTest.cpp
            tests/AudioPulseTest.cpp
            tests/CachingTest.cpp
            tests/CalibrationSignalTest.cpp
            tests/CalibrationTuningTest.cpp
            tests/ConnectivityTest.cpp
            tests/CoverArtCacheTest.cpp
            tests/DeliveryLoadTest.cpp
            tests/DownloadsTest.cpp
            tests/HiddenCodeTest.cpp
            tests/HighlightsFeedTest.cpp
            tests/HolidayTest.cpp
            tests/HighlightsScreenTest.cpp
            tests/I18nTest.cpp
            tests/ImageCaptionTest.cpp
            tests/IntroSlidesTest.cpp
            tests/LottieAnimationTest.cpp
            tests/NowPlayingTest.cpp
            tests/OutboxTest.cpp
            tests/ParallelDownloadTest.cpp
            tests/PathsTest.cpp
            tests/PcmDecoderTest.cpp
            tests/PlaybackPreloadTest.cpp
            tests/PlaylistEditingTest.cpp
            tests/LoaderStyleTest.cpp
            tests/SwipeOutTest.cpp
            tests/PowerSaverTest.cpp
            tests/PowerTimingTest.cpp
            tests/PreloaderTest.cpp
            tests/PreloadTest.cpp
            tests/ProxyTunnelTest.cpp
            tests/QrPictureTest.cpp
            tests/QueueEditingTest.cpp
            tests/RemotingTest.cpp
            tests/RpcClientTest.cpp
            tests/SavedItemsTest.cpp
            tests/SearchTest.cpp
            tests/SequenceTest.cpp
            tests/SoundTimelineTest.cpp
            tests/SourceSessionTest.cpp
            tests/SourceSettingsTest.cpp
            tests/SourcesTest.cpp
            tests/StreamRelayTest.cpp
            tests/TimingTest.cpp
            tests/TrackCacheTest.cpp
            tests/TrackFileTest.cpp
            tests/TrackListUpdateTest.cpp
            tests/TrackStatesTest.cpp
            tests/UpdateScreenTest.cpp
            tests/WebRemoteAccessTest.cpp
            tests/WebRemoteApiTest.cpp
            tests/WebRemoteServerTest.cpp
        )
        target_link_libraries(cloudmus-core-tests PRIVATE cloudmus-core-test-support)
        # These make minutes of sound to listen to.
        if(NOT MSVC)
            set_source_files_properties(tests/CalibrationSignalTest.cpp tests/CalibrationTuningTest.cpp
                tests/HiddenCodeTest.cpp PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
        endif()
        # Looks again into what the check under the music kept (docs/development.md).
        add_executable(cloudmus-sync-lab tools/SyncLab.cpp)
        target_link_libraries(cloudmus-sync-lab PRIVATE cloudmus-core)
        # The test files' own directory: TrackFileTest finds data/ by it.
        cloudmus_add_tests(cloudmus-core-tests SPLIT HiddenCodeTest 7 WebRemoteApiTest 6)
    endif()
endif()
