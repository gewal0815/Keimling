# Keimling (v0.1)

DNA-driven chord and arrangement generator. Header-only C++17 engine plus a JUCE
plugin (VST3 + Standalone on Windows, VST3 + AU + Standalone on macOS).
Plugin: see [docs/plugin.md](docs/plugin.md). Seeds: see [docs/seeds.md](docs/seeds.md).
Builds for Windows and macOS: GitHub Actions -> "Build" workflow -> artifacts.

## Chord engine

Header-only C++17, no dependencies. Builds with MSVC (Windows), Apple Clang (macOS), GCC/Clang.

- `ChordEngine.h`: `ChordGenerator` offers only chords that fit the key/scale AND have a playable voicing
  (range, hand span, voice count, no muddy low intervals). Everything else is ruled out.
  `voice()` also rules out voicings whose voices jump more than `maxVoiceMove` semitones.
- `Arranger.h`: `Arranger::generate(genome, {bars 1..128, seed})` builds a looped, orchestrated
  arrangement (bass, pad, arpeggio) per strain. Same strain + seed = same result on every OS
  (own RNG, no std distributions). New seed = new random arrangement. The last chord leads back to the first (loop).
- `loopPosition()` maps host beats into the loop, so all bars loop.

## Guesses ([ANNAHME] in code), to check against the real plugin
1. A strain = 24 genes, `std::array<float,24>`, values 0..1.
2. Gene mapping 0..15 (`keimling::gene`), genes 16..23 unused here.
3. "Playable" = diatonic + one-hand keyboard voicing (span <= 10..14 semitones, 3..5 voices, E2..E6).
4. 4/4, 1 or 2 chords per bar; three layers bass/pad/arp.

## Build & test
    cmake -S . -B build && cmake --build build && ctest --test-dir build
Plugin: add `-DKEIMLING_BUILD_PLUGIN=ON` (downloads JUCE).
