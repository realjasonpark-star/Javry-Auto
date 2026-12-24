cmake_minimum_required(VERSION 3.22)

project(Javry_Auto VERSION 1.0.0 LANGUAGES C CXX)

# ---------------------------------------------------------------------------
# Build settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# JUCE 8 (official repository, stable tag 8.0.4)
# ---------------------------------------------------------------------------
include(FetchContent)

FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
    GIT_PROGRESS   TRUE
)

FetchContent_MakeAvailable(JUCE)

# ---------------------------------------------------------------------------
# Embedded resources (2U rose-pink brushed-metal faceplate, 1408 x 704 grid):
#   - panel_bg.png : retouched rose-pink aluminium Javry Auto front panel
#                    (rack ears / slots / hex screws / black bezels / printed
#                     LED scale + labels / green backlit LCD glass / rose-tinted
#                     gunmetal knob body; all live elements are drawn by the editor)
# ---------------------------------------------------------------------------
juce_add_binary_data(JavryAutoData
    SOURCES
        Resources/panel_bg.png
)

# ---------------------------------------------------------------------------
# Formats: VST3 everywhere; on macOS (APPLE) also the Audio Unit (AU, .component)
# so macOS builds can ship a Universal Binary VST3 + AU. Windows stays VST3 only.
# ---------------------------------------------------------------------------
set(JP_PLUGIN_FORMATS VST3)
set(JP_MACOS_AU_ARGS)
if(APPLE)
    list(APPEND JP_PLUGIN_FORMATS AU)
    list(APPEND JP_MACOS_AU_ARGS AU_MAIN_TYPE kAudioUnitType_Effect)
endif()

# ---------------------------------------------------------------------------
# Plugin target: Javry Auto  (build targets: Javry_Auto_VST3, Javry_Auto_AU on macOS)
# ---------------------------------------------------------------------------
juce_add_plugin(Javry_Auto
    COMPANY_NAME             "JasonPark Audio"
    PRODUCT_NAME             "Javry Auto"
    VERSION                  1.0.0
    BUNDLE_ID                com.jasonparkaudio.javryauto
    PLUGIN_MANUFACTURER_CODE Jprk
    PLUGIN_CODE              Jvra
    DESCRIPTION              "ISO 226 real-time auto equalizer - equal-loudness auto EQ (5-band SVF analysis, 4-band dynamic EQ, auto-makeup) on the Javry Gold v2 engine (8x half-band FIR oversampling, Class-A, transformer, 6-harmonic soft saturation, fast LED meter)"
    IS_SYNTH                 FALSE
    NEEDS_MIDI_INPUT         FALSE
    NEEDS_MIDI_OUTPUT        FALSE
    IS_MIDI_EFFECT           FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD  FALSE
    FORMATS                  ${JP_PLUGIN_FORMATS} Standalone
    VST3_CATEGORIES          Fx
    ${JP_MACOS_AU_ARGS}
)

target_sources(Javry_Auto
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/PluginProcessor.h
        Source/PluginEditor.h
        Source/JavryAutoDsp.h
)

target_compile_features(Javry_Auto PUBLIC cxx_std_20)

if(MSVC)
    # Source files are UTF-8; tell MSVC so.
    target_compile_options(Javry_Auto PRIVATE /utf-8)
endif()

target_compile_definitions(Javry_Auto
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
)

target_link_libraries(Javry_Auto
    PRIVATE
        JavryAutoData
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# ---------------------------------------------------------------------------
# Optional: numeric DSP verification (pure C++, no JUCE needed)
#   cmake -B build -DJAVRY_AUTO_BUILD_TESTS=ON && cmake --build build --target JavryAutoDspTest
#   ctest --test-dir build -R JavryAutoDspTest --output-on-failure
# ---------------------------------------------------------------------------
option(JAVRY_AUTO_BUILD_TESTS "Build the Javry Auto DSP numeric verification test" OFF)
if(JAVRY_AUTO_BUILD_TESTS)
    enable_testing()
    add_executable(JavryAutoDspTest tests/dsp_test.cpp)
    target_include_directories(JavryAutoDspTest PRIVATE Source)
    target_compile_features(JavryAutoDspTest PRIVATE cxx_std_20)
    add_test(NAME JavryAutoDspTest COMMAND JavryAutoDspTest)
endif()
