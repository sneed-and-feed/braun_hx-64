cmake_minimum_required(VERSION 3.22)

# ==============================================================================
# BRAUN HX-64 Harmonic-Modal Electronic Additive Synthesizer & Micro-Groove Station
# JUCE 8 CMake Multi-Platform & Multi-Format Build System
# Formats: VST3, CLAP 1.0+, AU (macOS), Standalone
# ==============================================================================

# Configure Apple deployment targets before project()
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS deployment target")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
endif()

project(BRAUN_HX64_PROJECT VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Position-independent code for Unix shared library plugins
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ==============================================================================
# Real-Time Compiler Optimizations & Cross-Platform Warning Flags
# /fp:precise preserves strict IEEE-754 NaN/Inf invariants and deterministic
# golden vectors while still enabling MSVC AVX2 auto-vectorization.
# ==============================================================================
if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    add_compile_options(/utf-8 /W4 $<$<NOT:$<CONFIG:Debug>>:/O2> /fp:precise)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64|x64")
        add_compile_options(/arch:AVX2)
    endif()
else()
    add_compile_options($<$<NOT:$<CONFIG:Debug>>:-O3> -Wall -Wextra -Wpedantic)
endif()

# ==============================================================================
# GUI Mode Selection Option: WebView (Default) vs Pure Native LookAndFeel
# ==============================================================================
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(HX64_USE_WEBVIEW_DEFAULT OFF)
else()
    set(HX64_USE_WEBVIEW_DEFAULT ON)
endif()

option(HX64_USE_WEBVIEW "Build BRAUN HX-64 with WebView GUI (disable for pure native JUCE UI)" ${HX64_USE_WEBVIEW_DEFAULT})
if(DEFINED HX64_ENABLE_WEBVIEW)
    set(HX64_USE_WEBVIEW ${HX64_ENABLE_WEBVIEW})
endif()
if(DEFINED USE_WEBVIEW)
    set(HX64_USE_WEBVIEW ${USE_WEBVIEW})
endif()

option(HX64_BUILD_TESTS "Build BRAUN HX-64 verification test suites and headless renderer" ON)

if(HX64_USE_WEBVIEW)
    message(STATUS "BRAUN HX-64 GUI Mode: Embedded Web Browser (WebView2/WebKit)")
    add_compile_definitions(
        JUCE_WEB_BROWSER=1
        HX64_USE_WEBVIEW=1
        JUCE_USE_WIN_WEBVIEW2=1
        JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
    )
else()
    message(STATUS "BRAUN HX-64 GUI Mode: Pure Native JUCE (Neo-Braun LookAndFeel)")
    add_compile_definitions(
        JUCE_WEB_BROWSER=0
        HX64_USE_WEBVIEW=0
        JUCE_USE_WIN_WEBVIEW2=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
    )
endif()

include(FetchContent)

# ==============================================================================
# 1. Provision Microsoft.Web.WebView2 for Windows
# ==============================================================================
if(WIN32 AND HX64_USE_WEBVIEW)
    set(WEBVIEW2_VERSION "1.0.2849.39")
    set(LOCAL_WEBVIEW2_DIR_RB26  "${CMAKE_CURRENT_SOURCE_DIR}/../braun_rb-26/build/packages/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}")
    set(LOCAL_WEBVIEW2_DIR_MR16  "${CMAKE_CURRENT_SOURCE_DIR}/../braun_mr-16/build/packages/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}")
    set(LOCAL_WEBVIEW2_DIR_AS42  "${CMAKE_CURRENT_SOURCE_DIR}/../braun_as-42/build/packages/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}")
    set(LOCAL_WEBVIEW2_DIR_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/build/packages/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}")
    set(LOCAL_WEBVIEW2_DIR       "${CMAKE_CURRENT_SOURCE_DIR}/../build/packages/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}")
    set(BINARY_WEBVIEW2_DIR      "${CMAKE_BINARY_DIR}/packages/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}")

    if(DEFINED JUCE_WEBVIEW2_PACKAGE_LOCATION AND EXISTS "${JUCE_WEBVIEW2_PACKAGE_LOCATION}/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}/build/native/include/WebView2.h")
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${JUCE_WEBVIEW2_PACKAGE_LOCATION}" CACHE PATH "WebView2 location" FORCE)
    elseif(EXISTS "${LOCAL_WEBVIEW2_DIR_RB26}/build/native/include/WebView2.h")
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/../braun_rb-26/build/packages" CACHE PATH "WebView2 location" FORCE)
    elseif(EXISTS "${LOCAL_WEBVIEW2_DIR_MR16}/build/native/include/WebView2.h")
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/../braun_mr-16/build/packages" CACHE PATH "WebView2 location" FORCE)
    elseif(EXISTS "${LOCAL_WEBVIEW2_DIR_AS42}/build/native/include/WebView2.h")
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/../braun_as-42/build/packages" CACHE PATH "WebView2 location" FORCE)
    elseif(EXISTS "${LOCAL_WEBVIEW2_DIR_BUILD}/build/native/include/WebView2.h")
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/build/packages" CACHE PATH "WebView2 location" FORCE)
    elseif(EXISTS "${LOCAL_WEBVIEW2_DIR}/build/native/include/WebView2.h")
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/../build/packages" CACHE PATH "WebView2 location" FORCE)
    elseif(EXISTS "${BINARY_WEBVIEW2_DIR}/build/native/include/WebView2.h")
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_BINARY_DIR}/packages" CACHE PATH "WebView2 location" FORCE)
    else()
        if(NOT EXISTS "${BINARY_WEBVIEW2_DIR}/build/native/include/WebView2.h")
            message(STATUS "Downloading Microsoft.Web.WebView2 NuGet package (${WEBVIEW2_VERSION})...")
            set(WEBVIEW2_ZIP "${CMAKE_BINARY_DIR}/webview2_${WEBVIEW2_VERSION}.zip")
            file(DOWNLOAD
                "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/${WEBVIEW2_VERSION}"
                "${WEBVIEW2_ZIP}"
                SHOW_PROGRESS
            )
            file(ARCHIVE_EXTRACT
                INPUT "${WEBVIEW2_ZIP}"
                DESTINATION "${BINARY_WEBVIEW2_DIR}"
            )
            file(REMOVE "${WEBVIEW2_ZIP}")
        endif()
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_BINARY_DIR}/packages" CACHE PATH "WebView2 location" FORCE)
    endif()
    message(STATUS "JUCE_WEBVIEW2_PACKAGE_LOCATION set to: ${JUCE_WEBVIEW2_PACKAGE_LOCATION}")
endif()

# ==============================================================================
# 2. Fetch and Configure JUCE 8 (8.0.6)
# ==============================================================================
if(NOT TARGET juce::juce_audio_processors)
    set(LOCAL_JUCE_DIR_RB26 "${CMAKE_CURRENT_SOURCE_DIR}/../braun_rb-26/build/_deps/juce-src")
    set(LOCAL_JUCE_DIR_MR16 "${CMAKE_CURRENT_SOURCE_DIR}/../braun_mr-16/build/_deps/juce-src")
    set(LOCAL_JUCE_DIR      "${CMAKE_CURRENT_SOURCE_DIR}/../build/_deps/juce-src")

    if(EXISTS "${LOCAL_JUCE_DIR_RB26}/CMakeLists.txt")
        message(STATUS "Using local cached JUCE 8 from ${LOCAL_JUCE_DIR_RB26}")
        FetchContent_Declare(
            JUCE
            SOURCE_DIR "${LOCAL_JUCE_DIR_RB26}"
        )
    elseif(EXISTS "${LOCAL_JUCE_DIR_MR16}/CMakeLists.txt")
        message(STATUS "Using local cached JUCE 8 from ${LOCAL_JUCE_DIR_MR16}")
        FetchContent_Declare(
            JUCE
            SOURCE_DIR "${LOCAL_JUCE_DIR_MR16}"
        )
    elseif(EXISTS "${LOCAL_JUCE_DIR}/CMakeLists.txt")
        message(STATUS "Using local cached JUCE 8 from ${LOCAL_JUCE_DIR}")
        FetchContent_Declare(
            JUCE
            SOURCE_DIR "${LOCAL_JUCE_DIR}"
        )
    else()
        message(STATUS "Fetching JUCE 8 (8.0.6)...")
        FetchContent_Declare(
            JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG        8.0.6
            GIT_SHALLOW    TRUE
        )
    endif()
    FetchContent_MakeAvailable(JUCE)
endif()

# ==============================================================================
# 3. Provision CLAP-JUCE Extensions for Native CLAP 1.0+ Support
# ==============================================================================
if(NOT TARGET clap_juce_extensions)
    set(LOCAL_CLAP_DIR_MR16 "${CMAKE_CURRENT_SOURCE_DIR}/../braun_mr-16/build/_deps/clap-juce-extensions-src")
    set(LOCAL_CLAP_DIR_RB26 "${CMAKE_CURRENT_SOURCE_DIR}/../braun_rb-26/build/_deps/clap-juce-extensions-src")
    set(LOCAL_CLAP_DIR      "${CMAKE_CURRENT_SOURCE_DIR}/../build/_deps/clap-juce-extensions-src")

    if(EXISTS "${LOCAL_CLAP_DIR_MR16}/CMakeLists.txt" AND EXISTS "${LOCAL_CLAP_DIR_MR16}/clap-libs/clap/CMakeLists.txt")
        message(STATUS "Using local cached clap-juce-extensions from ${LOCAL_CLAP_DIR_MR16}")
        FetchContent_Declare(
            clap-juce-extensions
            SOURCE_DIR "${LOCAL_CLAP_DIR_MR16}"
        )
    elseif(EXISTS "${LOCAL_CLAP_DIR_RB26}/CMakeLists.txt" AND EXISTS "${LOCAL_CLAP_DIR_RB26}/clap-libs/clap/CMakeLists.txt")
        message(STATUS "Using local cached clap-juce-extensions from ${LOCAL_CLAP_DIR_RB26}")
        FetchContent_Declare(
            clap-juce-extensions
            SOURCE_DIR "${LOCAL_CLAP_DIR_RB26}"
        )
    elseif(EXISTS "${LOCAL_CLAP_DIR}/CMakeLists.txt" AND EXISTS "${LOCAL_CLAP_DIR}/clap-libs/clap/CMakeLists.txt")
        message(STATUS "Using local cached clap-juce-extensions from ${LOCAL_CLAP_DIR}")
        FetchContent_Declare(
            clap-juce-extensions
            SOURCE_DIR "${LOCAL_CLAP_DIR}"
        )
    else()
        message(STATUS "Fetching clap-juce-extensions from GitHub...")
        FetchContent_Declare(
            clap-juce-extensions
            GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
            GIT_TAG        main
            GIT_SUBMODULES_RECURSE TRUE
        )
    endif()
    FetchContent_MakeAvailable(clap-juce-extensions)
endif()

# ==============================================================================
# 4. hx64_dsp_core Static Library (GUI-free, pure real-time C++20 DSP engine)
# ==============================================================================
file(GLOB_RECURSE HX64_DSP_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/source/dsp/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/dsp/*.h"
)

add_library(hx64_dsp_core STATIC ${HX64_DSP_SOURCES})

set_target_properties(hx64_dsp_core PROPERTIES
    LINKER_LANGUAGE CXX
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
)

target_include_directories(hx64_dsp_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/source
    ${CMAKE_CURRENT_SOURCE_DIR}/source/dsp
)

target_link_libraries(hx64_dsp_core PUBLIC
    juce::juce_audio_basics
    juce::juce_audio_formats
    juce::juce_dsp
    juce::juce_core
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags
)

# ==============================================================================
# 5. Packaging Web Assets (Zip Archive & Binary Data if WebView UI enabled)
# ==============================================================================
file(GLOB_RECURSE HX64_WEB_INDEX_CHECK CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/index.html"
)

if(HX64_USE_WEBVIEW AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ui/index.html")
    set(HX64_WEB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ui")
    set(HX64_WEB_ASSETS_ZIP "${CMAKE_CURRENT_BINARY_DIR}/web_assets_hx64.zip")

    if(NOT EXISTS "${HX64_WEB_ASSETS_ZIP}")
        message(STATUS "Packaging initial web assets archive: ${HX64_WEB_ASSETS_ZIP}")
        execute_process(
            COMMAND ${CMAKE_COMMAND} -E tar cf "${HX64_WEB_ASSETS_ZIP}" --format=zip .
            WORKING_DIRECTORY "${HX64_WEB_DIR}"
        )
    endif()

    file(GLOB_RECURSE HX64_WEB_FILES CONFIGURE_DEPENDS "${HX64_WEB_DIR}/*")
    add_custom_command(
        OUTPUT "${HX64_WEB_ASSETS_ZIP}"
        COMMAND ${CMAKE_COMMAND} -E tar cf "${HX64_WEB_ASSETS_ZIP}" --format=zip .
        WORKING_DIRECTORY "${HX64_WEB_DIR}"
        DEPENDS ${HX64_WEB_FILES}
        COMMENT "Packaging HX-64 web assets into web_assets_hx64.zip"
    )
    add_custom_target(PackageHx64WebAssets DEPENDS "${HX64_WEB_ASSETS_ZIP}")
    juce_add_binary_data(BraunHx64WebAssets SOURCES "${HX64_WEB_ASSETS_ZIP}")
    add_dependencies(BraunHx64WebAssets PackageHx64WebAssets)
endif()

# ==============================================================================
# 6. Target Plugin Formats & BRAUN_HX64 Plugin Declaration
# ==============================================================================
file(GLOB_RECURSE HX64_PLUGIN_CPP_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/source/plugin/*.cpp"
)
file(GLOB_RECURSE HX64_PLUGIN_HEADER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/source/plugin/*.h"
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/source/plugin/PluginProcessor.cpp")
    set(HX64_FORMATS VST3 Standalone)
    if(APPLE)
        if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
            set(HX64_FORMATS AUv3 Standalone)
        else()
            list(APPEND HX64_FORMATS AU)
        endif()
    endif()

    set(HX64_EXTRA_PLUGIN_ARGS "")
    if(HX64_USE_WEBVIEW)
        if(WIN32)
            list(APPEND HX64_EXTRA_PLUGIN_ARGS NEEDS_WEBVIEW2 TRUE)
        endif()
        if(UNIX AND NOT APPLE)
            list(APPEND HX64_EXTRA_PLUGIN_ARGS NEEDS_WEB_BROWSER TRUE)
        endif()
    endif()

    juce_add_plugin(BRAUN_HX64
        COMPANY_NAME "Sneed's Feed & Seed Ltd."
        BUNDLE_ID "com.sneedandfeed.hx64"
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
        PLUGIN_MANUFACTURER_CODE Brun
        PLUGIN_CODE Hx64
        FORMATS ${HX64_FORMATS}
        PRODUCT_NAME "BRAUN_HX64"
        VERSION "0.1.0"
        ${HX64_EXTRA_PLUGIN_ARGS}
    )

    # Ensure Windows PE VERSIONINFO (.rc) regenerates cleanly whenever PROJECT_VERSION changes
    if(WIN32)
        get_target_property(HX64_JUCE_GEN_DIR BRAUN_HX64 JUCE_GENERATED_SOURCES_DIRECTORY)
        get_target_property(HX64_JUCE_INFO_FILE BRAUN_HX64 JUCE_INFO_FILE)
        if(HX64_JUCE_GEN_DIR)
            set(HX64_RC_FILE "${HX64_JUCE_GEN_DIR}/BRAUN_HX64_resources.rc")
            if(EXISTS "${HX64_RC_FILE}")
                file(READ "${HX64_RC_FILE}" HX64_RC_CONTENT)
                if(NOT HX64_RC_CONTENT MATCHES "\"FileVersion\",[ ]*\"${PROJECT_VERSION}\\\\0\""
                   OR NOT HX64_RC_CONTENT MATCHES "\"ProductVersion\",[ ]*\"${PROJECT_VERSION}\\\\0\""
                   OR NOT HX64_RC_CONTENT MATCHES "\"CompanyName\",[ ]*\"Sneed's Feed & Seed Ltd\\.\\\\0\"")
                    message(STATUS "Removing stale Windows VERSIONINFO resource (${HX64_RC_FILE}) for regeneration...")
                    file(REMOVE "${HX64_RC_FILE}")
                endif()
            endif()
            if(HX64_JUCE_INFO_FILE)
                set_source_files_properties("${HX64_RC_FILE}" PROPERTIES OBJECT_DEPENDS "${HX64_JUCE_INFO_FILE}")
            endif()
        endif()
    endif()

    target_sources(BRAUN_HX64 PRIVATE
        ${HX64_PLUGIN_CPP_SOURCES}
        ${HX64_PLUGIN_HEADER_SOURCES}
    )

    target_include_directories(BRAUN_HX64 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/source
        ${CMAKE_CURRENT_SOURCE_DIR}/source/plugin
        ${CMAKE_CURRENT_SOURCE_DIR}/source/plugin/LookAndFeel
        ${CMAKE_CURRENT_SOURCE_DIR}/source/dsp
    )

    if(HX64_USE_WEBVIEW)
        target_compile_definitions(BRAUN_HX64 PUBLIC
            JUCE_WEB_BROWSER=1
            HX64_USE_WEBVIEW=1
            JUCE_USE_WIN_WEBVIEW2=1
            JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
            JUCE_USE_MP3AUDIOFORMAT=1
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
        )
    else()
        target_compile_definitions(BRAUN_HX64 PUBLIC
            JUCE_WEB_BROWSER=0
            HX64_USE_WEBVIEW=0
            JUCE_USE_WIN_WEBVIEW2=0
            JUCE_USE_MP3AUDIOFORMAT=1
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
        )
    endif()

    target_link_libraries(BRAUN_HX64 PRIVATE
        hx64_dsp_core
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_plugin_client
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_data_structures
        juce::juce_dsp
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
    )

    if(TARGET BraunHx64WebAssets)
        target_link_libraries(BRAUN_HX64 PRIVATE BraunHx64WebAssets)
    endif()

    if(UNIX AND NOT APPLE)
        get_directory_property(_sub_target JUCE_EMBEDDED_LINUX_SUBPROCESS_TARGET)
        if(_sub_target)
            target_link_libraries(BRAUN_HX64 PUBLIC ${_sub_target})
        endif()
    endif()

    # Custom Standalone application wrapper: Windows EcoQoS anti-throttling guard,
    # S3/S0 Modern Standby sleep/wake recovery, and drift-compensated WASAPI bridge.
    if(TARGET BRAUN_HX64_Standalone)
        target_compile_definitions(BRAUN_HX64_Standalone PRIVATE
            JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1
        )
        target_sources(BRAUN_HX64_Standalone PRIVATE
            source/standalone/Hx64StandaloneApp.cpp
            source/standalone/StandaloneAudioGuard.h
        )
        target_include_directories(BRAUN_HX64_Standalone PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/source
            ${CMAKE_CURRENT_SOURCE_DIR}/source/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/source/plugin
            ${CMAKE_CURRENT_SOURCE_DIR}/source/dsp
        )
        target_link_libraries(BRAUN_HX64_Standalone PRIVATE
            juce::juce_audio_basics
            juce::juce_audio_devices
            juce::juce_audio_processors
            juce::juce_audio_utils
            juce::juce_gui_basics
            juce::juce_gui_extra
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags
        )
    endif()

    # Attach CLAP format target via clap-juce-extensions
    if(TARGET clap_juce_extensions)
        clap_juce_extensions_plugin(
            TARGET BRAUN_HX64
            CLAP_ID "com.sneedandfeed.hx64"
            CLAP_FEATURES instrument synthesizer drum-machine stereo
        )
    endif()
else()
    message(STATUS "BRAUN_HX64 plugin target deferred until source/plugin/PluginProcessor.cpp is added.")
endif()

# ==============================================================================
# 7. Headless Verification Test Suites & Renderer
# ==============================================================================
if(HX64_BUILD_TESTS)
    enable_testing()

    file(GLOB HX64_TESTS_CMAKE_CHECK CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/source/tests/CMakeLists.txt"
    )
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/source/tests/CMakeLists.txt")
        add_subdirectory(source/tests)
    endif()
endif()
