# Seeds (first version)

Header-only C++17, no dependencies. CMake target `keimling::seed`. Uses
`Genome`, `kNumGenes` and `kMinBars`/`kMaxBars` from `include/keimling/Arranger.h`.

| File | What it does |
|---|---|
| `include/keimling/seed/Seed.h` | Seed = UUID, name, strain, 24-gene genome, 3 stages (Keimen, Wachsen, Bluehen), base values, clamping, JSON |
| `include/keimling/seed/SeedStore.h` | Saves `<uuid>.json` atomically, loads by UUID, lists, deletes |
| `include/keimling/seed/SeedBank.h` | 8 slots filled with base values at startup, load/save per slot, DAW state, stage clock |
| `include/keimling/seed/Json.h`, `Uuid.h` | Small JSON reader/writer (locale-safe), UUID v4 |
| `tests/test_seed.cpp` | Tests, `ctest` |

Seed folders: Windows `%APPDATA%\Keimling\Seeds`, macOS
`~/Library/Application Support/Keimling/Seeds`.

Stage settings: lengthBars (1-128), density, velocity, octaveShift (-2..2),
swing, mutationRate, attackMs, releaseMs, brightness, chordComplexity, and 24
geneOffsets that are added to the genome while the stage plays.

## [ANNAHME] guesses to check
- Stage names and that a seed walks Keimen -> Wachsen -> Bluehen by bar count (8/16/16 bars), looping.
- The base values (all genes 0.5, stage values in `baseStage()`).
- The list of stage settings.
- 8 seed slots.
- On startup every slot starts from base values; when a DAW reopens a project, its saved state is restored instead.
- Loading a seed starts it again at Keimen.
- Folder names under AppData / Application Support.

## Tested
Linux with GCC 13 and Clang 18, also with ASan/UBSan and a German decimal-comma
locale. Not compiled on Windows (MSVC) or macOS yet.
