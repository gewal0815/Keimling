# A song on the branches

Load a WAV or MP3 and every branch of the plant carries one instrument of it as a snippet. The foot of a branch is
"neu gewachsen": the snippet itself in new notes. The tip is "100 % gekreuzt": it moves like another instrument of the
song and plays in that instrument's rhythm. The DNA works on the snippet everywhere. Kick and drums stay out.

## The way of a song (`Source/song/`)

The app does all of this in a second process without window or audio device (`Gentle.cpp`, the app started with
`--lied-trennen`): lower priority, its own memory, and off the first cores (one core in four stays free, at most four).
Progress comes back as lines of text, cancelling ends the process, and it ends by itself when the app closes. A plugin inside
a DAW has no such program and computes in the DAW's process with the same number of threads.
`AudioBench trennung Lied.wav 64 1 [hier]` measures the audio thread meanwhile.

1. `Song.cpp` (`Import`, a thread of its own): read the file, at most five minutes. Several files at once are stems that
   are already apart, their names say which is which (`roleOfFile`).
2. `Nets.cpp`: OpenVINO runs BS-RoFormer SW (bass, drums, voice, rest) and Basic Pitch (notes) on this computer. Runtime
   and separation model are fetched once with the first song (about 440 MB on Windows, checked with SHA-256) into
   `<app data>/Keimling/Trennung`. **No part of a song is ever sent anywhere.**
3. `Split.cpp`: the rest becomes pad, chords and lead, from the notes and their overtones.
4. `Snippets.cpp`: beat grid from the drums (follows a drifting tempo), then the cleanest single notes, chords, phrases,
   syllables and bars per role, best first, and a groove of two bars per role.
5. Saved as `<app data>/Keimling/Lieder/<uuid>/`: `song.json` and one FLAC per snippet.

## On the plant

- `Grow.cpp` `matchFor`: the seed of the branches (`branchSeed`) chooses partner and twist of each branch. "Neue Äste" throws both again.
- `makeBody`: own and crossed version of a snippet. Crossed = the partner's change of tone colour over time laid over
  it, plus a twist (movement, reversed start, formants, stutter, octave shimmer). Phases stay, so `Synth` can blend.
- `weave`: notes of a branch from the chords of the loop. Each 16th decides once from which position on the branch it
  follows the partner's groove, so moving along the branch changes one step after the other.
- `Sampled.cpp` `sampledPatch`: at the start values of the genes the snippet is untouched, every change of a gene
  changes it. Mutation along the branch, macros and gene automation work as for the oscillators.
- `Synth::setBody`: a snippet replaces the oscillators. Chord snippets play once for all notes that start together and
  are moved by the shift that fits the chord best.
- A layer (bass, pad, arp) on a branch with a snippet plays its own notes with that snippet. The position on the branch
  belongs to the branch (`Seed::ast[b].t`), not to the layer.
- Branches that play along send on MIDI channels 5 to 11. On a track of the arrangement they are part of the clip.
- Host parameters `cross` (moves all branches together) and `lvlAst`.
- As long as a song is planted the listening AI is off (`askEar`).

The state of a project holds the uuid of the song and what sits where, not the audio. On another computer the folder
`Lieder/<uuid>` has to be copied too, otherwise the plant plays its oscillators and the page says that the song is missing.

## Commands

`song.state`, `song.import` (file dialog, or `paths`), `song.cancel`, `song.list`, `song.use {uuid}`, `song.remove {uuid}`,
`song.drop`, `song.snips {role}`, `song.hear {b, id?, t}`, `song.quiet`, `song.set {b, snippet?, t?, level?, on?, drag?}`.

## Tests

- `InstrumentTests lied`: synthetic stems, no network. `InstrumentTests lied netz`: one synthetic mix through download
  and separation. `InstrumentTests lied <files> wav=<folder>`: a real song, writes three positions of the crossing.
- `tools/ui-test/keimling-ui.test.cjs`: clicks through the page. `KEIMLING_LIEDER` and `KEIMLING_TRENNUNG` move the folders.

## [ANNAHME] guesses to confirm

- Which roles play at the start: bass, pad and lead through the layers, chords and voice on their own, syllables and full harmony off.
- Loading a song sets key, scale and tempo. Partner choice and the five twists.
- The page of the separation model says MIT, the origin of its weights is not documented. **To be cleared before Keimling is sold.**
