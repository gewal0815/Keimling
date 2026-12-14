# Keimling plugin

The chord engine (`include/keimling`, JUCE-free) drives the 63-gene synth (`plugin/Source`).

## How it fits together
- A slot = `keimling::Seed`: 24 harmony genes, 3 stages, loop length, variation seed, and its sound
  (the `km::Seed` sound seed, stored as JSON in the field `sound`).
- `buildSnapshot(seed)` turns the current stage into a note list (stage settings applied).
  The audio thread plays it with `Sequencer`, following the DAW transport or the own clock.
- Three synth instances with the same sound genome: bass (MIDI ch 1), pad (ch 2), arp (ch 3),
  mixed with the Bass/Pad/Arpeggio levels. Live notes (MIDI in, on-screen keyboard) play the pad synth.
- The generated notes also go to the MIDI output.
- Switching slots stores the current sound in the old slot and loads the new slot's sound.
- DAW project state keeps all 8 slots with their sounds and the parameters. New instances start with base values.

## UI commands
The web UI calls `cmd(name, args)`. Sound commands are unchanged (`state`, `setGene`, `plant`, `lib.*`, ...).
Harmony commands start with `h.`: `h.state`, `h.slot`, `h.stage`, `h.set`, `h.stageSet`, `h.gene`,
`h.variation`, `h.randomGenes`, `h.reset`, `h.dup`, `h.save`, `h.list`, `h.load`, `h.delete`, `h.play`,
`h.tempo`, `h.level`. Events to the UI: `state` (sound), `harmony`, `pos` (play position).

## Dev tool
`-DKEIMLING_BUILD_RENDER_TOOL=ON` builds `keimling_render`, which hosts the built VST3 and writes a WAV.

## [ANNAHME] guesses to confirm
- Each slot has its own sound; the sound library stays as a separate library for sounds only.
- One sound for all three layers (bass, pad, arp), only their levels differ.
- Stage brightness moves filter 1 of the sound (0.5 = as designed). Stage attack/release are not used
  any more, the sound's own envelopes decide.
- Density thins pad chords and arp notes; bass always plays.
- Stage velocity 0.7 = unchanged (range 40 %..125 %).
- Stage chordComplexity is mixed 50/50 with the complexity gene.
- Swing delays off-beat 8ths/16ths by up to half a grid step.
- Mutation: chance per loop that one random harmony gene drifts by up to ±0.12; it changes the seed.
- Each slot gets its own variation seed at start, so the 8 base slots do not all sound the same.
- Live notes (MIDI in, keyboard) play with the pad sound.
- 4/4 only; the DAW's time signature is not read yet.
- Folder names: `Keimling/Seeds` for Keimlinge, `Keimling/Klaenge` for sounds.
