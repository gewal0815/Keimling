# Keimling plugin (JUCE). Built from the root with -DKEIMLING_BUILD_PLUGIN=ON.
#
# JUCE is downloaded at configure time. To use a local copy instead:
#   -DKEIMLING_JUCE_DIR=/path/to/JUCE
#
# Licence note: JUCE is dual-licensed (AGPLv3 or the commercial JUCE licence).
# This repository is public; a closed-source or paid release needs a JUCE licence.

set(KEIMLING_JUCE_VERSION "9.0.7" CACHE STRING "JUCE git tag")
set(KEIMLING_JUCE_DIR "" CACHE PATH "Local JUCE checkout (optional)")

if(KEIMLING_JUCE_DIR)
  add_subdirectory(${KEIMLING_JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG ${KEIMLING_JUCE_VERSION}
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(JUCE)
endif()

if(APPLE)
  set(KEIMLING_FORMATS VST3 AU Standalone)
else()
  set(KEIMLING_FORMATS VST3 Standalone)
endif()

juce_add_plugin(Keimling
  VERSION ${PROJECT_VERSION}
  COMPANY_NAME "Keimling"
  COMPANY_WEBSITE "https://github.com/gewal0815/keimling"
  BUNDLE_ID "com.keimling.keimling"
  PLUGIN_MANUFACTURER_CODE Kmlg
  PLUGIN_CODE Kml1
  PRODUCT_NAME "Keimling"
  DESCRIPTION "DNA-driven chord and arrangement generator"
  FORMATS ${KEIMLING_FORMATS}
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT TRUE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  COPY_PLUGIN_AFTER_BUILD FALSE
  VST3_CATEGORIES Instrument Generator
  AU_MAIN_TYPE kAudioUnitType_MusicDevice)

target_sources(Keimling PRIVATE
  Source/PluginProcessor.cpp
  Source/PluginEditor.cpp)

target_compile_features(Keimling PRIVATE cxx_std_17)

target_compile_definitions(Keimling PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0)

if(MSVC)
  target_compile_options(Keimling PRIVATE /utf-8)
endif()

target_link_libraries(Keimling
  PRIVATE
    keimling::seed
    juce::juce_audio_utils
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# Dev tool: renders a demo WAV through the built VST3 (no DAW needed).
option(KEIMLING_BUILD_RENDER_TOOL "Build keimling_render (hosts the VST3)" OFF)
if(KEIMLING_BUILD_RENDER_TOOL)
  juce_add_console_app(keimling_render PRODUCT_NAME "keimling_render")
  target_sources(keimling_render PRIVATE ${PROJECT_SOURCE_DIR}/tools/render_demo.cpp)
  target_compile_definitions(keimling_render PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
  target_link_libraries(keimling_render PRIVATE
    juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_basics
    juce::juce_recommended_config_flags)
endif()
