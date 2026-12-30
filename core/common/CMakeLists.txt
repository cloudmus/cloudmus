# cloudmus-common: the few pieces that need Qt Core/Gui alone — the language
# (I18n), the About data, the introduction (Intro and its embedded Lottie files),
# Lottie rendering (Lottie), the cover art (reading, fitting, the aura), QR
# codes (Qr) and saving power (Power). Linked by cloudmus-core, and by the mobile front's UI process on
# its own, which has none of the core.
# Expects from the including project: C++20, AUTOMOC, the Qt6 Core and Gui
# targets.
add_subdirectory(../third_party/thorvg thorvg)

add_library(cloudmus-common STATIC
    ../src/Lottie/Animation.h
    ../src/Lottie/Animation.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Power/PowerSaver.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Power/PowerSaver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Power/AmbientClock.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Power/AmbientClock.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Power/PlaybackSampler.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Power/PlaybackSampler.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Loader/LoaderStyle.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Swipe/SwipeOut.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Holiday/Season.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Holiday/Season.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Holiday/Snowfall.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Holiday/Snowfall.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Holiday/Snow.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Holiday/Snow.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Files/AudioFiles.h

    ${CMAKE_CURRENT_SOURCE_DIR}/../src/I18n/Languages.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/I18n/Languages.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/I18n/Translator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/I18n/Translator.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Covers/CoverPicture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Covers/CoverPicture.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Covers/ImageCaption.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Covers/ImageCaption.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Covers/MeshAura.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Covers/MeshAura.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/About/Licenses.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/About/People.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Intro/Slides.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Intro/Slides.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Qr/QrPicture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Qr/QrPicture.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/qrcodegen/qrcodegen.cpp
)
target_include_directories(cloudmus-common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Power
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Loader
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Swipe
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Holiday
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Lottie
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Files
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/I18n
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Covers
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/About
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Intro
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/Qr
)
target_include_directories(cloudmus-common PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/qrcodegen)
target_link_libraries(cloudmus-common PUBLIC Qt6::Core Qt6::Gui PRIVATE cloudmus-thorvg)
set_target_properties(cloudmus-common PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(_intro_dir ${CMAKE_CURRENT_SOURCE_DIR}/../resources/intro)
qt_add_resources(cloudmus-common "cloudmus_intro" PREFIX "/intro" BASE ${_intro_dir} FILES
    ${_intro_dir}/logo.json
    ${_intro_dir}/sources.json
    ${_intro_dir}/wave.json
    ${_intro_dir}/offline-computer.json
    ${_intro_dir}/offline-phone.json
    ${_intro_dir}/start-computer.json
    ${_intro_dir}/start-phone.json
)


# The texts of both fronts and the core: ../translations/cloudmus_<code>.ts, one
# per language (English is the source language), compiled to .qm and embedded
# under :/i18n, where I18n::Translator looks. After changing a text:
# `cmake --build build --target update_translations`. Expects Qt6 LinguistTools.
set(_ts_files)
foreach(_lang be de es fr it pt ru)
    list(APPEND _ts_files ${CMAKE_CURRENT_SOURCE_DIR}/../translations/cloudmus_${_lang}.ts)
endforeach()
qt_add_lrelease(LRELEASE_TARGET cloudmus-common-lrelease TS_FILES ${_ts_files}
    NO_GLOBAL_TARGET QM_FILES_OUTPUT_VARIABLE _qm_files)
qt_add_resources(cloudmus-common "cloudmus_i18n" PREFIX "/i18n" BASE ${CMAKE_CURRENT_BINARY_DIR} FILES ${_qm_files})

find_program(CLOUDMUS_PYTHON3 NAMES python3 python)
add_custom_target(update_translations
    COMMAND ${CLOUDMUS_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/update-translations.py
            --lupdate $<TARGET_FILE:Qt6::lupdate>
    VERBATIM)

# The mobile QML foreign wrappers consume these types without linking core.
qt_extract_metatypes(cloudmus-common)
