# ==============================================================================
# BRAUN HX-64 Headless C++20 Verification Test Suites & Audio Renderer (CTest)
# ==============================================================================

function(hx64_add_test_executable target_name source_file)
    add_executable(${target_name} ${source_file})

    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_link_libraries(${target_name} PRIVATE
        hx64_dsp_core
    )

    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(NAME ${target_name} COMMAND $<TARGET_FILE:${target_name}>)
endfunction()

# 1-3. Core DSP, Sample Analyzer, and Real-Time Safety Suites
hx64_add_test_executable(hx64_dsp_unit_tests         hx64_dsp_unit_tests.cpp)
hx64_add_test_executable(hx64_sample_analyzer_tests  hx64_sample_analyzer_tests.cpp)
hx64_add_test_executable(hx64_realtime_safety_tests  hx64_realtime_safety_tests.cpp)

# 4. Headless Multi-Genre Audio Renderer & Acoustic Audit CLI
add_executable(hx64_headless_render hx64_headless_render.cpp)
set_target_properties(hx64_headless_render PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(hx64_headless_render PRIVATE
    hx64_dsp_core
)
if(MSVC)
    target_compile_options(hx64_headless_render PRIVATE /W4 /WX)
else()
    target_compile_options(hx64_headless_render PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(
    NAME hx64_headless_render
    COMMAND $<TARGET_FILE:hx64_headless_render> --audit-all --out-dir "${CMAKE_BINARY_DIR}/audit_wavs"
)

# 5. Full JUCE PluginProcessor State, APVTS, Presets, Standby & Zero-Alloc Suite
if(TARGET BRAUN_HX64)
    add_executable(hx64_plugin_state_tests hx64_plugin_state_tests.cpp)

    set_target_properties(hx64_plugin_state_tests PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_include_directories(hx64_plugin_state_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/source
        ${CMAKE_SOURCE_DIR}/source/plugin
        ${CMAKE_SOURCE_DIR}/source/dsp
    )

    if(WIN32 AND HX64_USE_WEBVIEW AND DEFINED JUCE_WEBVIEW2_PACKAGE_LOCATION
       AND EXISTS "${JUCE_WEBVIEW2_PACKAGE_LOCATION}/Microsoft.Web.WebView2.1.0.2849.39/build/native/include")
        target_include_directories(hx64_plugin_state_tests PRIVATE
            "${JUCE_WEBVIEW2_PACKAGE_LOCATION}/Microsoft.Web.WebView2.1.0.2849.39/build/native/include"
        )
    endif()

    target_link_libraries(hx64_plugin_state_tests PRIVATE
        BRAUN_HX64
        hx64_dsp_core
        juce::juce_audio_basics
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_gui_basics
        juce::juce_gui_extra
    )

    if(MSVC)
        target_compile_options(hx64_plugin_state_tests PRIVATE /W4 /WX)
    else()
        target_compile_options(hx64_plugin_state_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(NAME hx64_plugin_state_tests COMMAND $<TARGET_FILE:hx64_plugin_state_tests>)
endif()
