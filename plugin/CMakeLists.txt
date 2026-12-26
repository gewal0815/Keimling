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
  set(KEIMLING_INSTRUMENT_FORMATS VST3 AU)
else()
  set(KEIMLING_FORMATS VST3 Standalone)
  set(KEIMLING_INSTRUMENT_FORMATS VST3)
endif()

# Eine App: Keimling (Akkord-Engine + Klang-DNA) und das Arrangement (bis 64 Spuren,
# Mixer, Effekte, VST3-Host). Das Plugin ist StudioProcessor; Keimling läuft darin als Spur.
juce_add_plugin(Keimling
  VERSION ${PROJECT_VERSION}
  COMPANY_NAME "Keimling"
  COMPANY_WEBSITE "https://github.com/gewal0815/keimling"
  PRODUCT_NAME "Keimling"
  BUNDLE_ID "de.keimling.instrument"
  PLUGIN_MANUFACTURER_CODE Kmlg
  PLUGIN_CODE Kml1
  DESCRIPTION "DNA-driven chords and sounds with a full arranger"
  FORMATS ${KEIMLING_FORMATS}
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS TRUE
  COPY_PLUGIN_AFTER_BUILD FALSE
  VST3_CATEGORIES Instrument Synth Generator
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  MICROPHONE_PERMISSION_ENABLED TRUE
  MICROPHONE_PERMISSION_TEXT "Keimling nimmt den Eingang deines Audiogeräts auf und leitet ihn live in Audio-Spuren."
  NEEDS_WEB_BROWSER TRUE
  NEEDS_WEBVIEW2 TRUE)

juce_add_binary_data(KeimlingUI SOURCES ui/index.html ui/studio.html)
# Notenerkennung für importierte Lieder (Basic Pitch, Apache 2.0, siehe models/README.md)
juce_add_binary_data(SongModels HEADER_NAME SongModels.h NAMESPACE SongModels SOURCES models/basic_pitch.onnx)
# Schlagzeug: 808 (CC0), 909 (selbst gerechnet), akustisch (CC0). Instrumente (CC0) als Ogg, erst bei Bedarf
# entpackt. Siehe samples/README.md und tools/make_samples.py
file(GLOB KEIMLING_KICKS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/samples/*.wav)
juce_add_binary_data(KickSamples HEADER_NAME KickSamples.h NAMESPACE KickSamples SOURCES ${KEIMLING_KICKS})
file(GLOB KEIMLING_INSTRUMENTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/samples/instruments/*)
juce_add_binary_data(InstrumentSamples HEADER_NAME InstrumentSamples.h NAMESPACE InstrumentSamples SOURCES ${KEIMLING_INSTRUMENTS})
# Was die Lied-Zerlegung braucht. INTERFACE, damit jedes Ziel es gleich bekommt.
add_library(keimling_song INTERFACE)
target_link_libraries(keimling_song INTERFACE SongModels KickSamples InstrumentSamples juce::juce_dsp juce::juce_cryptography juce::juce_audio_formats)
target_compile_definitions(keimling_song INTERFACE JUCE_USE_MP3AUDIOFORMAT=1)

# Klang (Gene, Synth, Presets) und Keimling-Instrument
set(KEIMLING_SOUND Source/Genes.cpp Source/SoundSeed.cpp Source/Synth.cpp Source/Sampled.cpp Source/Instruments.cpp Source/Presets.cpp)
set(KEIMLING_INSTRUMENT ${KEIMLING_SOUND} Source/Params.cpp Source/Factory.cpp Source/Kick.cpp Source/Ideas.cpp Source/NodeCommands.cpp
  Source/PluginProcessor.cpp Source/Commands.cpp Source/Recipes.cpp Source/Ear.cpp Source/Grow.cpp Source/Ai.cpp Source/AiEar.cpp Source/AiKey.cpp
  Source/SongCommands.cpp Source/song/Dsp.cpp Source/song/Nets.cpp Source/song/Split.cpp Source/song/Snippets.cpp
  Source/song/Song.cpp Source/song/Gentle.cpp Source/song/Grow.cpp)
set(KEIMLING_CORE ${KEIMLING_INSTRUMENT}
  Source/studio/Fx.cpp Source/studio/Drums.cpp Source/studio/Project.cpp
  Source/studio/Engine.cpp Source/studio/AudioClips.cpp Source/studio/RtPool.cpp Source/studio/Host.cpp Source/studio/StudioProcessor.cpp Source/studio/Freeze.cpp Source/studio/MidiFiles.cpp)
set(KEIMLING_DEFS
  JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=1 JUCE_PLUGINHOST_LADSPA=0 JUCE_PLUGINHOST_LV2=0
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)

target_sources(Keimling PRIVATE ${KEIMLING_CORE}
  Source/PluginEditor.cpp Source/studio/StudioEditor.cpp Source/studio/StudioPlugin.cpp
  Source/studio/AudioApp.cpp Source/studio/StandaloneApp.cpp)
target_include_directories(Keimling PRIVATE Source)
# Eigene Standalone-App (AudioApp/StandaloneApp). ASIO: JUCE liefert die Steinberg-Header mit
# (Lizenz: GPLv3 oder Steinberg-ASIO-Vertrag, siehe README).
target_compile_definitions(Keimling PUBLIC ${KEIMLING_DEFS} JUCE_WEB_BROWSER=1
  JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1 $<$<PLATFORM_ID:Windows>:JUCE_ASIO=1>)
if(MSVC)
  target_compile_options(Keimling PRIVATE /utf-8)
endif()
target_link_libraries(Keimling
  PRIVATE
    KeimlingUI
    keimling_song
    keimling::seed
    juce::juce_audio_utils
    juce::juce_gui_extra
    juce::juce_dsp
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# Nur das Instrument als eigenes Plugin: in jeder DAW (auch im eigenen Arrangement)
# als VST3/AU ladbar, alle Gene und Makros sind Parameter des Hosts.
juce_add_plugin(KeimlingInstrument
  VERSION ${PROJECT_VERSION}
  COMPANY_NAME "Keimling"
  COMPANY_WEBSITE "https://github.com/gewal0815/keimling"
  PRODUCT_NAME "Keimling Instrument"
  BUNDLE_ID "de.keimling.instrument.solo"
  PLUGIN_MANUFACTURER_CODE Kmlg
  PLUGIN_CODE Kml2
  DESCRIPTION "DNA-driven chords and sounds"
  FORMATS ${KEIMLING_INSTRUMENT_FORMATS}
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
target_sources(KeimlingInstrument PRIVATE ${KEIMLING_INSTRUMENT} Source/PluginEditor.cpp Source/InstrumentPlugin.cpp)
target_include_directories(KeimlingInstrument PRIVATE Source)
target_compile_definitions(KeimlingInstrument PUBLIC
  JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1 JUCE_WEB_BROWSER=1)
if(MSVC)
  target_compile_options(KeimlingInstrument PRIVATE /utf-8)
endif()
target_link_libraries(KeimlingInstrument
  PRIVATE KeimlingUI keimling_song keimling::seed juce::juce_audio_utils juce::juce_gui_extra
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

# Sound engine test without UI (synth, branches, undo/redo, sound library).
option(KEIMLING_SOUND_TESTS "Build the sound engine test" ON)
if(KEIMLING_SOUND_TESTS)
  juce_add_console_app(KeimlingTests PRODUCT_NAME "KeimlingTests")
  target_sources(KeimlingTests PRIVATE ${KEIMLING_SOUND} Source/Ear.cpp tests/EngineTest.cpp)
  target_include_directories(KeimlingTests PRIVATE Source)
  target_compile_definitions(KeimlingTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
  if(MSVC)
    target_compile_options(KeimlingTests PRIVATE /utf-8)
  endif()
  target_link_libraries(KeimlingTests PRIVATE InstrumentSamples juce::juce_audio_formats juce::juce_recommended_config_flags)
endif()

# Test des Keimling-Instruments: Parameter und Automation, Slots, Phasen, Akkorde, Undo, Zustand
option(KEIMLING_INSTRUMENT_TESTS "Build the instrument test" ON)
if(KEIMLING_INSTRUMENT_TESTS)
  juce_add_console_app(InstrumentTests PRODUCT_NAME "InstrumentTests")
  target_sources(InstrumentTests PRIVATE ${KEIMLING_INSTRUMENT} tests/InstrumentTest.cpp tests/AiTest.cpp tests/SongTest.cpp)
  target_include_directories(InstrumentTests PRIVATE Source)
  target_compile_definitions(InstrumentTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
  if(MSVC)
    target_compile_options(InstrumentTests PRIVATE /utf-8)
  endif()
  target_link_libraries(InstrumentTests PRIVATE keimling_song keimling::seed juce::juce_audio_utils juce::juce_recommended_config_flags)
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

# Test der App ohne Oberfläche: Arrangement, Effekte, MIDI, Aufnahme, Keimling-Spuren, VST3-Hosting
option(KEIMLING_STUDIO_TESTS "Build the app test" ON)
if(KEIMLING_STUDIO_TESTS)
  juce_add_console_app(StudioTests PRODUCT_NAME "StudioTests")
  target_sources(StudioTests PRIVATE ${KEIMLING_CORE} tests/StudioTest.cpp)
  target_include_directories(StudioTests PRIVATE Source)
  target_compile_definitions(StudioTests PRIVATE ${KEIMLING_DEFS} JUCE_WEB_BROWSER=0)
  if(MSVC)
    target_compile_options(StudioTests PRIVATE /utf-8)
  endif()
  target_link_libraries(StudioTests PRIVATE keimling_song keimling::seed juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
endif()

# Entwickler-Werkzeug: Backend für den Test der Arrangement-Oberfläche im Browser (tools/ui-test)
option(KEIMLING_BUILD_UI_BRIDGE "Build studio_bridge for the browser UI test" OFF)
if(KEIMLING_BUILD_UI_BRIDGE)
  juce_add_console_app(studio_bridge PRODUCT_NAME "studio_bridge")
  target_sources(studio_bridge PRIVATE ${KEIMLING_CORE} ${PROJECT_SOURCE_DIR}/tools/ui-test/studio_bridge.cpp)
  target_include_directories(studio_bridge PRIVATE Source)
  target_compile_definitions(studio_bridge PRIVATE ${KEIMLING_DEFS} JUCE_WEB_BROWSER=0 JUCE_MODAL_LOOPS_PERMITTED=1)
  target_link_libraries(studio_bridge PRIVATE keimling_song keimling::seed juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
endif()

# Messwerkzeug: Rechenzeit pro Block, Aussetzer beim Bedienen, Speicher (ohne Audiogerät)
option(KEIMLING_BUILD_BENCH "Build AudioBench" OFF)
if(KEIMLING_BUILD_BENCH)
  juce_add_console_app(AudioBench PRODUCT_NAME "AudioBench")
  target_sources(AudioBench PRIVATE ${KEIMLING_CORE} tests/AudioBench.cpp)
  target_include_directories(AudioBench PRIVATE Source)
  target_compile_definitions(AudioBench PRIVATE ${KEIMLING_DEFS} JUCE_WEB_BROWSER=0 JUCE_MODAL_LOOPS_PERMITTED=1)
  if(MSVC)
    target_compile_options(AudioBench PRIVATE /utf-8)
  endif()
  target_link_libraries(AudioBench PRIVATE keimling_song keimling::seed juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
endif()

# Test des Audio-Wegs: keine Aussetzer, mehrere Kerne, Geräteauswahl, Audio-Eingang
option(KEIMLING_AUDIO_TESTS "Build the audio path test" ON)
if(KEIMLING_AUDIO_TESTS)
  juce_add_console_app(AudioPathTests PRODUCT_NAME "AudioPathTests")
  target_sources(AudioPathTests PRIVATE ${KEIMLING_CORE} Source/studio/AudioApp.cpp tests/AudioPathTest.cpp)
  target_include_directories(AudioPathTests PRIVATE Source)
  target_compile_definitions(AudioPathTests PRIVATE ${KEIMLING_DEFS} JUCE_WEB_BROWSER=0)
  if(MSVC)
    target_compile_options(AudioPathTests PRIVATE /utf-8)
  endif()
  target_link_libraries(AudioPathTests PRIVATE keimling_song keimling::seed juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
endif()
