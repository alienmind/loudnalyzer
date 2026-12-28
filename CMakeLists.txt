cmake_minimum_required(VERSION 3.22)

# macOS: one universal binary for Apple Silicon and Intel. Must be set before project().
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS architectures")
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")

# Windows: the C++ runtime goes into the plugin, so it loads on a computer without the Visual C++
# redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(Loudnalyzer VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# JUCE 8 needs Windows 10. JUCE 7 still runs on Windows 7, and the plugin code compiles with both.
option(LOUDNALYZER_WINDOWS7 "Build with JUCE 7 for Windows 7 and later, VST3 and VST2" OFF)
if(LOUDNALYZER_WINDOWS7)
    set(LOUDNALYZER_JUCE_TAG 7.0.12)
    # From 14.50 on, the Microsoft compiler no longer supports Windows 7 as a target.
    if(MSVC AND MSVC_VERSION GREATER_EQUAL 1950)
        message(WARNING "This compiler no longer supports Windows 7. Fine for a test build. For a real one use Visual Studio 2022 (v143).")
    endif()
else()
    set(LOUDNALYZER_JUCE_TAG 8.0.4)
endif()

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG ${LOUDNALYZER_JUCE_TAG}
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(JUCE)

# JUCE needs the headers of VST2, which Steinberg no longer gives out. These were written without them and are under
# GPLv3, which goes together with the AGPLv3 of JUCE 8 and the GPLv3 of JUCE 7. Never add Steinberg's own.
if(WIN32)
    FetchContent_Declare(
        fst
        GIT_REPOSITORY https://git.iem.at/zmoelnig/FST.git
        GIT_TAG 647af068765b75867e3a28b4dd8991ab9ed47f7c
        SOURCE_SUBDIR none
    )
    FetchContent_MakeAvailable(fst)
    set(LOUDNALYZER_VST2_HEADERS ${CMAKE_BINARY_DIR}/vst2)
    file(COPY ${fst_SOURCE_DIR}/fst/ DESTINATION ${LOUDNALYZER_VST2_HEADERS}/pluginterfaces/vst2.x PATTERN fst.h EXCLUDE)
    # It has made up values for what its author did not know. JUCE uses these. Without the pins, Live sends only the left
    # channel. The real values are those of the header of LSP Plugins: https://github.com/lsp-plugins/lsp-3rd-party
    file(READ ${fst_SOURCE_DIR}/fst/fst.h fst_header)
    foreach(known "FLAG|PinIsActive|0" "FLAG|PinIsStereo|1" "FLAG|PinUseSpeaker|2" "HOST_OPCODE|IOChanged|13" "EFFECT_OPCODE|SetBypass|44")
        string(REPLACE "|" ";" known "${known}")
        list(GET known 0 kind)
        list(GET known 1 name)
        list(GET known 2 value)
        string(FIND "${fst_header}" "FST_${kind}_UNKNOWN(${name})" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "FST has changed: look at ${name} in fst.h")
        endif()
        string(REPLACE "FST_${kind}_UNKNOWN(${name})" "FST_${kind}(${name}, ${value})" fst_header "${fst_header}")
    endforeach()
    # Written only when it differs, or every configure would build the VST2 again.
    set(fst_target ${LOUDNALYZER_VST2_HEADERS}/pluginterfaces/vst2.x/fst.h)
    set(fst_before "")
    if(EXISTS ${fst_target})
        file(READ ${fst_target} fst_before)
    endif()
    if(NOT fst_before STREQUAL fst_header)
        file(WRITE ${fst_target} "${fst_header}")
    endif()
    juce_set_vst2_sdk_path(${LOUDNALYZER_VST2_HEADERS})
endif()

# Writes the MP3 files. LGPL. It brings no CMake files, so its library is built here.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(
    lame
    URL https://deb.debian.org/debian/pool/main/l/lame/lame_3.100.orig.tar.gz
        https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz
    URL_HASH SHA256=ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e
)
FetchContent_MakeAvailable(lame)
file(GLOB LAME_SOURCES ${lame_SOURCE_DIR}/libmp3lame/*.c)
add_library(LoudnalyzerLame STATIC ${LAME_SOURCES} ${lame_SOURCE_DIR}/libmp3lame/vector/xmm_quantize_sub.c)
target_compile_definitions(LoudnalyzerLame PRIVATE HAVE_CONFIG_H)
target_include_directories(LoudnalyzerLame
    PRIVATE third_party/lame ${lame_SOURCE_DIR}/libmp3lame
    PUBLIC ${lame_SOURCE_DIR}/include)
set_target_properties(LoudnalyzerLame PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
target_compile_options(LoudnalyzerLame PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)

# Off by default: the plugin stays in the build tree until someone installs it on purpose.
option(LOUDNALYZER_COPY_AFTER_BUILD "Install plugins to the system after building" OFF)
option(LOUDNALYZER_LTO "Link-time optimisation, slow to build" OFF)
option(LOUDNALYZER_BUILD_TESTS "Build the LoudnalyzerTests console app" ON)

# AU exists only on macOS. AAX is EXPERIMENTAL: built with the AAX SDK bundled in JUCE 8, never
# tested in Pro Tools, and not PACE-signed, so it loads only in Pro Tools Developer.
if(APPLE)
    set(LOUDNALYZER_FORMATS VST3 AU AAX Standalone)
elseif(LOUDNALYZER_WINDOWS7)
    set(LOUDNALYZER_FORMATS VST3 VST Standalone)
elseif(WIN32)
    set(LOUDNALYZER_FORMATS VST3 VST AAX Standalone)
else()
    set(LOUDNALYZER_FORMATS VST3 Standalone)
endif()

# Hosts find the plugin in saved projects by these codes. Never change them after a release.
juce_add_plugin(Loudnalyzer
    COMPANY_NAME "AlienMind"
    BUNDLE_ID com.alienmind.loudnalyzer
    PLUGIN_MANUFACTURER_CODE Jlpz
    PLUGIN_CODE Ldnz
    FORMATS ${LOUDNALYZER_FORMATS}
    PRODUCT_NAME "Loudnalyzer"
    ICON_BIG doc/design/B_icon/loudnalyzer_icon_dark_1024x1024.png
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD ${LOUDNALYZER_COPY_AFTER_BUILD}
    VST3_CATEGORIES Fx Mastering Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    AAX_CATEGORY AAX_ePlugInCategory_Dynamics
)

target_sources(Loudnalyzer PRIVATE
    Source/Core/Common.cpp
    Source/Core/Analyser.cpp
    Source/Core/Album.cpp
    Source/Core/Advice.cpp
    Source/Core/Takes.cpp
    Source/Core/Chain.cpp
    Source/Core/Splitter.cpp
    Source/Core/SongFiles.cpp
    Source/Core/Player.cpp
    Source/Core/FileAlbum.cpp
    Source/Core/SongTags.cpp
    Source/Ai/Engineer.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Theme.cpp
    Source/Panels.cpp
    Source/SplitPanel.cpp
    Source/AdvancedPanel.cpp
    Source/OwnAnalysisPanel.cpp
    Source/TakesPanel.cpp
    Source/PdfReport.cpp
)
target_include_directories(Loudnalyzer PRIVATE Source)
target_sources(Loudnalyzer_Standalone PRIVATE Source/Standalone.cpp)

# The mastering engineer prompt is a text file so it can be edited without touching code.
juce_add_binary_data(LoudnalyzerPrompt HEADER_NAME PromptData.h NAMESPACE PromptData
    SOURCES prompts/mastering_engineer.md prompts/own_analysis.md)

# Fonts and logo, as delivered by the designer.
juce_add_binary_data(LoudnalyzerLook HEADER_NAME LookData.h NAMESPACE LookData SOURCES
    doc/design/fonts/Inter-Regular.ttf
    doc/design/fonts/Inter-SemiBold.ttf
    doc/design/fonts/Inter-Bold.ttf
    doc/design/E_vectors_svg/loudnalyzer-lockup.svg
    doc/design/E_vectors_svg/loudnalyzer-icon.svg)

target_compile_definitions(Loudnalyzer PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1
    LOUDNALYZER_VERSION="${PROJECT_VERSION}"
)

# JUCE 7 draws its logo over the window. Its licence allows this only because we use it under GPLv3.
if(LOUDNALYZER_WINDOWS7)
    target_compile_definitions(Loudnalyzer PUBLIC JUCE_DISPLAY_SPLASH_SCREEN=0)
endif()

target_link_libraries(Loudnalyzer
    PRIVATE
        LoudnalyzerPrompt
        LoudnalyzerLook
        LoudnalyzerLame
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# Link-time optimisation makes every link take minutes, so it is for release builds.
if(LOUDNALYZER_LTO)
    target_link_libraries(Loudnalyzer PUBLIC juce::juce_recommended_lto_flags)
endif()

# DPAPI, which encrypts the user's AI key.
if(WIN32)
    target_link_libraries(Loudnalyzer PRIVATE crypt32)
endif()

if(LOUDNALYZER_BUILD_TESTS)
    # Links the plugin's own shared code, so the tests run the real processor and editor.
    juce_add_console_app(LoudnalyzerTests PRODUCT_NAME "LoudnalyzerTests")
    target_sources(LoudnalyzerTests PRIVATE tests/LoudnalyzerTests.cpp)
    target_include_directories(LoudnalyzerTests PRIVATE Source
        $<TARGET_PROPERTY:Loudnalyzer,INCLUDE_DIRECTORIES>)
    target_compile_definitions(LoudnalyzerTests PRIVATE
        $<TARGET_PROPERTY:Loudnalyzer,COMPILE_DEFINITIONS>)
    target_link_libraries(LoudnalyzerTests PRIVATE Loudnalyzer)

    # Loads the finished DLL.
    if(WIN32)
        add_executable(LoudnalyzerVst2Load tests/Vst2Load.cpp)
        target_include_directories(LoudnalyzerVst2Load PRIVATE ${LOUDNALYZER_VST2_HEADERS})
        target_link_libraries(LoudnalyzerVst2Load PRIVATE user32)
    endif()
endif()
