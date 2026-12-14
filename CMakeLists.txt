cmake_minimum_required(VERSION 3.22)
project(Keimling VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

# JUCE wird automatisch geladen. Lokal kann man mit
# -DFETCHCONTENT_SOURCE_DIR_JUCE=/pfad/zu/JUCE eine vorhandene Kopie nutzen.
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.12
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(Keimling
    COMPANY_NAME "Keimling"
    PRODUCT_NAME "Keimling"
    BUNDLE_ID "de.keimling.instrument"
    PLUGIN_MANUFACTURER_CODE Kmlg
    PLUGIN_CODE Kml1
    FORMATS VST3 AU Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Synth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE)

juce_add_binary_data(KeimlingUI SOURCES ui/index.html)

set(KEIMLING_CORE Source/Genes.cpp Source/Seed.cpp Source/Synth.cpp)

target_sources(Keimling PRIVATE ${KEIMLING_CORE} Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_include_directories(Keimling PRIVATE Source)
target_compile_definitions(Keimling PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(Keimling
    PRIVATE KeimlingUI
            juce::juce_audio_utils juce::juce_gui_extra juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

# Test der Klangerzeugung ohne Oberfläche
option(KEIMLING_TESTS "Engine-Tests bauen" ON)
if(KEIMLING_TESTS)
    juce_add_console_app(KeimlingTests PRODUCT_NAME "KeimlingTests")
    target_sources(KeimlingTests PRIVATE ${KEIMLING_CORE} tests/EngineTest.cpp)
    target_include_directories(KeimlingTests PRIVATE Source)
    target_compile_definitions(KeimlingTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries(KeimlingTests PRIVATE juce::juce_core juce::juce_recommended_config_flags)
endif()
