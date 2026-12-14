# Keimling plugin (JUCE). Built from the root with -DKEIMLING_BUILD_PLUGIN=ON.
#
# The chord engine (include/keimling, JUCE-free) plays the 63-gene synth.
# JUCE is downloaded at configure time. To use a local copy instead:
#   -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE
#
# Licence note: JUCE is dual-licensed (AGPLv3 or the commercial JUCE licence).
# A closed-source or paid release needs a commercial JUCE licence.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.12
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

if(APPLE)
  set(KEIMLING_FORMATS VST3 AU Standalone)
else()
  set(KEIMLING_FORMATS VST3 Standalone)
endif()

juce_add_plugin(Keimling
  VERSION ${PROJECT_VERSION}
  COMPANY_NAME "Keimling"
  COMPANY_WEBSITE "https://github.com/gewal0815/keimling"
  PRODUCT_NAME "Keimling"
  BUNDLE_ID "de.keimling.instrument"
  PLUGIN_MANUFACTURER_CODE Kmlg
  PLUGIN_CODE Kml1
  DESCRIPTION "DNA-driven chords played by a DNA-driven synth"
  FORMATS ${KEIMLING_FORMATS}
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT TRUE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS TRUE
  COPY_PLUGIN_AFTER_BUILD FALSE
  VST3_CATEGORIES Instrument Synth Generator
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  NEEDS_WEB_BROWSER TRUE
  NEEDS_WEBVIEW2 TRUE)

juce_add_binary_data(KeimlingUI SOURCES ui/index.html)

# Sound engine (63 genes), also used by the engine test.
set(KEIMLING_SOUND Source/Genes.cpp Source/SoundSeed.cpp Source/Synth.cpp)

target_sources(Keimling PRIVATE ${KEIMLING_SOUND} Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_include_directories(Keimling PRIVATE Source)
target_compile_definitions(Keimling PUBLIC
  JUCE_WEB_BROWSER=1
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)
if(MSVC)
  target_compile_options(Keimling PRIVATE /utf-8)
endif()
target_link_libraries(Keimling
  PRIVATE
    KeimlingUI
    keimling::seed
    juce::juce_audio_utils
    juce::juce_gui_extra
    juce::juce_dsp
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# Sound engine test without UI (synth, branches, undo/redo, sound library).
option(KEIMLING_SOUND_TESTS "Build the sound engine test" ON)
if(KEIMLING_SOUND_TESTS)
  juce_add_console_app(KeimlingTests PRODUCT_NAME "KeimlingTests")
  target_sources(KeimlingTests PRIVATE ${KEIMLING_SOUND} tests/EngineTest.cpp)
  target_include_directories(KeimlingTests PRIVATE Source)
  target_compile_definitions(KeimlingTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
  if(MSVC)
    target_compile_options(KeimlingTests PRIVATE /utf-8)
  endif()
  target_link_libraries(KeimlingTests PRIVATE juce::juce_core juce::juce_recommended_config_flags)
endif()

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

# ==================================================================================
# Keimling Studio: Arrangement mit bis zu 64 Spuren, Mixer, Effekten und VST3-Host
# ==================================================================================
juce_add_plugin(KeimlingStudio
  VERSION ${PROJECT_VERSION}
  COMPANY_NAME "Keimling"
  COMPANY_WEBSITE "https://github.com/gewal0815/keimling"
  PRODUCT_NAME "Keimling Studio"
  BUNDLE_ID "de.keimling.studio"
  PLUGIN_MANUFACTURER_CODE Kmlg
  PLUGIN_CODE Kms1
  DESCRIPTION "Arrangement, mixer, effects and plugin host with the Keimling synth"
  FORMATS ${KEIMLING_FORMATS}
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

juce_add_binary_data(KeimlingStudioUI SOURCES ui/studio.html)

set(KEIMLING_STUDIO_CORE
  Source/Genes.cpp Source/Synth.cpp Source/Presets.cpp
  Source/studio/Fx.cpp Source/studio/Drums.cpp Source/studio/Project.cpp
  Source/studio/Engine.cpp Source/studio/Host.cpp Source/studio/StudioProcessor.cpp)
set(KEIMLING_STUDIO_DEFS
  JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=1 JUCE_PLUGINHOST_LADSPA=0 JUCE_PLUGINHOST_LV2=0
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)

target_sources(KeimlingStudio PRIVATE ${KEIMLING_STUDIO_CORE} Source/studio/StudioEditor.cpp Source/studio/StudioPlugin.cpp)
target_include_directories(KeimlingStudio PRIVATE Source)
target_compile_definitions(KeimlingStudio PUBLIC ${KEIMLING_STUDIO_DEFS} JUCE_WEB_BROWSER=1)
if(MSVC)
  target_compile_options(KeimlingStudio PRIVATE /utf-8)
endif()
target_link_libraries(KeimlingStudio
  PRIVATE
    KeimlingStudioUI
    keimling::seed
    juce::juce_audio_utils
    juce::juce_gui_extra
    juce::juce_dsp
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

option(KEIMLING_STUDIO_TESTS "Build the studio engine test" ON)
if(KEIMLING_STUDIO_TESTS)
  juce_add_console_app(StudioTests PRODUCT_NAME "StudioTests")
  target_sources(StudioTests PRIVATE ${KEIMLING_STUDIO_CORE} tests/StudioTest.cpp)
  target_include_directories(StudioTests PRIVATE Source)
  target_compile_definitions(StudioTests PRIVATE ${KEIMLING_STUDIO_DEFS} JUCE_WEB_BROWSER=0)
  if(MSVC)
    target_compile_options(StudioTests PRIVATE /utf-8)
  endif()
  target_link_libraries(StudioTests PRIVATE keimling::seed juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()
