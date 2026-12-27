# Match the sources selected by upstream's Meson build for software and Lottie.
file(GLOB _thorvg_sources CONFIGURE_DEPENDS
    src/common/*.cpp
    src/renderer/*.cpp
    src/renderer/sw_engine/*.cpp
    src/loaders/raw/*.cpp
    src/loaders/lottie/*.cpp
)
add_library(cloudmus-thorvg STATIC ${_thorvg_sources})
target_include_directories(cloudmus-thorvg PUBLIC inc PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}
    src/common
    src/renderer
    src/renderer/sw_engine
    src/loaders
    src/loaders/raw
    src/loaders/lottie
)
target_compile_definitions(cloudmus-thorvg PUBLIC TVG_STATIC PRIVATE NOMINMAX)
set_target_properties(cloudmus-thorvg PROPERTIES
    AUTOMOC OFF
    CXX_STANDARD 14
    CXX_STANDARD_REQUIRED ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    POSITION_INDEPENDENT_CODE ON
)
# MinGW's Release default (-O3) puts the stripped executable over its
# size budget. Keep the renderer compact on that toolchain.
if(MINGW)
    target_compile_options(cloudmus-thorvg PRIVATE $<$<CONFIG:Release>:-Os>)
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(THORVG_NEON_VECTOR_SUPPORT 1)
endif()
configure_file(config.h.in config.h)
