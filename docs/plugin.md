# Keimling plugin (VST3 / AU / Standalone)

JUCE 9 plugin around the header-only engine. Source in `plugin/Source/`.

| File | What it does |
|---|---|
| `include/keimling/Sequencer.h` | JUCE-free: `buildSnapshot(seed)` turns a seed in its current stage into a note list (stage settings applied); `Sequencer` loops it against a beat clock. Real-time safe, tested in `tests/test_sequencer.cpp`. |
| `plugin/Source/PluginProcessor.*` | Clock (DAW transport or own clock), MIDI output, built-in synth, stage clock, mutation, DAW state. |
| `plugin/Source/SynthVoice.h` | Small synth: ch 1 bass, ch 2 pad, ch 3 arp. |
| `plugin/Source/PluginEditor.*` | UI: 8 slots, name/strain/UUID, stages, bar selector 1-128, new variation, random genes, base values, save/load by UUID, stage knobs, 24 gene sliders, loop view. |
| `tools/render_demo.cpp` | Dev tool: hosts the built VST3 and renders a WAV (and checks it makes notes). |

## How it plays
- DAW playing: follows the DAW's beat position and tempo, so all bars loop in sync.
- DAW stopped: silent, unless **Eigener Takt** is on (needed in the standalone app). Tempo then comes from the DAW, else from the Tempo slider.
- The notes go to the MIDI output (bass ch 1, pad ch 2, arp ch 3) and to the built-in synth. Switch **Interner Klang** off to use only MIDI.
- Stage clock: after `lengthBars` bars the seed moves Keimen -> Wachsen -> Blühen (if "Phasen automatisch" is on).
- DAW project save/restore keeps all 8 slots and parameters. A new instance starts with base values.

## Build
    cmake -S . -B build -DKEIMLING_BUILD_PLUGIN=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --target Keimling_VST3 Keimling_Standalone
JUCE is downloaded at configure time (or `-DKEIMLING_JUCE_DIR=...`). Output:
`build/plugin/Keimling_artefacts/Release/`. On Linux install the packages listed in
`.github/workflows/build.yml`.

CI (`.github/workflows/build.yml`) builds Windows (VST3 + exe), macOS (universal
VST3 + AU + app, ad-hoc signed) and Linux, runs the tests and pluginval, and
uploads the builds as workflow artifacts.

## Install
- Windows: copy `Keimling.vst3` to `C:\Program Files\Common Files\VST3\`.
- macOS: copy `Keimling.vst3` to `~/Library/Audio/Plug-Ins/VST3/` (AU: `Keimling.component` to
  `~/Library/Audio/Plug-Ins/Components/`). The builds are not notarised, so run once:
  `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Keimling.vst3`

## Licence
JUCE is AGPLv3 or commercial. Open source under AGPLv3 is fine; a closed-source or paid
release needs a commercial JUCE licence.

## [ANNAHME] guesses in the plugin
- Density thins pad chords and arp notes; bass always plays.
- Stage velocity 0.7 = unchanged (range 40 %..125 %).
- Stage chordComplexity is mixed 50/50 with the complexity gene.
- Swing delays off-beat 8ths/16ths by up to half a grid step.
- Mutation: chance per loop that one random gene drifts by up to ±0.12; it changes the seed itself.
- Each slot gets its own variation seed at start (otherwise all 8 base slots would sound the same).
- Incoming MIDI is ignored.
- 4/4 only; the DAW's time signature is not read yet.
- Built-in sound is a placeholder (saw/square/triangle + filter + envelope).
