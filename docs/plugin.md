# Keimling instrument

The chord engine (`include/keimling`, JUCE-free) drives the 66-gene synth (`plugin/Source`).
Two plugins use it: `Keimling` (the whole app, the instrument runs as a track) and
`Keimling Instrument` (only the instrument, `Source/InstrumentPlugin.cpp`).

## How it fits together
- A slot = `keimling::Seed`: 24 harmony genes, 3 stages, loop length, progression, fixed chords, layer sounds,
  variation seed, and its sound (`km::Seed`, stored as JSON in the field `sound`).
- `rebuildSlot()` turns a slot into an immutable `LiveSlot`: the notes of all three stages, its sound and the
  one-finger chords. The audio thread holds all 8, so slot and stage changes are exact and need no message thread.
- Stage in automatic mode = `stageAtBar(song bar)`. No clock state, so any song position always sounds the same.
- Four synths: bass, pad, arp and live notes. A silent synth costs nothing.
- Order of the sound: genes, garden branch, stage brightness (generated layers only), macros.
- A layer takes its sound from the seed, from a branch of the plant (`layerSounds` = `ast:<branch>:<growth>`,
  follows the genes live) or from a factory sound (its name).
- MIDI out: ch 1 bass, 2 pad, 3 arp, 4 one-finger chords.

## On a track of the arrangement
- `setTrackMode(true)` (never saved): the own loop is silent while the song plays, only incoming notes sound.
  Channel 1 bass, 2 pad, 3 arpeggio, others the live sound. All of them go to MIDI out. The page's play button
  previews the loop while the song stands still. No mutation in this mode.
- `trackNotes(beats, from)` = the notes the own loop would play there, `naturalBeats()` = one full pass.
- `onChordsEdited` comes once, 150 ms after an edit in the UI came to rest, and only if the notes changed.
- `showTrackNotes(notes, beats, editedBars, startBeat)` gives the page the notes of the clip. It then shows those
  instead of the own loop. `part` -1 = not from Keimling, always heard. `editedBars` = bars changed by hand, first bar
  of the clip = 0. `startBeat` = song position of the clip. Zero beats: back to the own loop.
- `onSendToTrack` = button "In die Spur" (only visible if set). `onTransport` = space bar on the page.
- Chord names in the clip view are recognised from the notes, for hand-edited bars too.
- Notes from the page's keyboard use channel 15, chord previews channel 16.

## Parameters (`Params.h`)
- The arrangement stores automation **by parameter index: only append, never reorder**.
- All genes are parameters, linked both ways with the active slot. `Bound::last` is the value both sides agreed on.
  The timer pulls host changes into the slot; edits, loading, planting and mutation push to the host.
- While a slot switch is under way `boundSlot_` is -1 and the audio thread takes genes from the `LiveSlot`.
- Macros, density, transpose and reverb sit on top and never change the seed.
- `muteBass` to `soloArp` gate the sound and MIDI out of the three layers. Mute wins over solo. Live notes always sound.
- Macro assignments are saved in the plugin state, not in the seed.

## Chord engine
- `ArrangerSettings::stable` (new seeds): chords depend only on the variation seed and the harmony genes, so changing
  dynamics or bass never re-rolls them. Seeds from file version 1 keep the old coupling until the next new variation.
- `ArrangerSettings::phrased` (seed field `phrased`, set by every new variation): `Arranger::plan` lays the loop out in
  phrases of four bars (statement, answer, contrast, way back), swaps chords for relatives a third away, may add a
  passing chord in the second half of a phrase's last bar, and `Groove` varies the patterns. Seeds saved before it keep
  their chords until the next new variation.
- `ArrangerSettings::density` (all stable seeds): 1 = every part in every bar. Below, the presence genes shift the balance.
- `Check.h`: `judge()` tests hard rules (key, playable, root on the one, no empty bar, arpeggio from chord tones) and
  scores flow, variety, function and room. `vary()` throws 24 times and keeps the best that differs from the chords now.
- `Progression::mood` + `scaleFor()`: choosing a progression also sets a scale that fits its numerals.
- `throwGenes()` = "Gene würfeln": grooves from a list of combinations that work together.
- Genes 16 to 23 (rhythm and style) are neutral at 0.5 and then play exactly as before they existed
  (`testNeutralStyle` holds a fingerprint). Version 1 files get 0.5 there.
- Fixed chords are stored as bar, place in the bar (`pos`, sixteenths), scale degree and chord type, so they follow the key.
  Files hold `half` for 0 and 8 as before, and `pos` for the other places.
- Chord changes inside the bar (`Bridge.h`, seed fields `turns` = 0, 2, 4, 8 or 16, `turnAmount`, `turnSeed`): between the chord
  on the one and the next bar's chord a path is thrown with the end already in mind (weights backwards from the far bank, dice
  forwards), so every path arrives. Heavy beats prefer chords that share notes with the bar's chord. The rhythm of the changes
  is a motif per phrase. A new `turnSeed` changes only what is inside the bars (`varyTurns`). In such bars (`Place::moving`)
  the bass plays the new root at every change and the grooves run through the bar.
- `quantize` (index into `quantizeGrids()`, off to 1/128, straight, triplet, dotted) moves the played notes in `buildSnapshot`,
  before swing. A chord stays where it starts and no note crosses into another chord; two equal notes on one place become one.
- `Recipes.*`: the presets behind "Neue Variation" (right click). Factory ones set progression, groove, changes and quantize and
  are then thrown with `vary()`. The user's own are files in `Keimling/Vorlagen` and bring their chords back. Key note and
  sounds always stay.

## UI commands
The web UI calls `cmd(name, args)`, implemented in `Commands.cpp`.
Sound: `state`, `defs`, `branches`, `setGene`, `gestureEnd`, `preset`, `plant`, `lib.*` ...
Harmony: `h.state`, `h.info`, `h.chords`, `h.notes`, `h.choices`, `h.set`, `h.stageSet`, `h.gene`, `h.fix`, `h.lock`,
`h.unlock`, `h.reroll`, `h.variation`, `h.layer`, `h.macro`, `h.param`, `h.undo`, `h.factory`, `h.midi`, `h.copyTo`,
`h.clipChords`, `h.clipNotes`, `h.turns`, `h.quantize`, `h.recipes`, `h.recipe`, `h.recipeSave`, `h.recipeOpen`, `h.recipeDelete`, `h.send`, `h.ki`, `h.kiStop`, `h.transport` ...
Events to the UI: `state` (sound), `harmony`, `pos` (play position).

## Phases, lanes, kick, note window (`Phases.h`, `Voices.h`, `Kick.*`, `Ideas.*`, `NodeCommands.cpp`)
- Stage numbers are fixed (files, host parameter), `kStageOrder` is the order in time. Each stage has `on` and a bitmask of the
  lanes that play. `phasePath()` gives the order, thrown with `phaseShuffle`/`phaseSeed`; a song position always has the same stage.
- Lanes 0..6: bass, pad, arp, harmony, melody, arp 2, drums. Parts, buses and MIDI channels: 1 to 3, then 12 to 15.
  The added voices are written against what plays already and never change it.
- `Seed::hand`: notes by hand replace one part in one bar, in every stage. They are kept relative to the key, hold the chords of
  their bar and move along when that chord is changed.
- The note window (`h.node`, `h.nodePlay`, `h.nodeTake`, `h.ideas`, `h.nodeAi`) has no state here: the page sends its list of
  steps along each time. Listening plays a snapshot of three bars once, only while host and loop stand still.
- `ask` in `h.state`: chords differ from what was saved or loaded (`chordMark`). `h.save`, `h.saveCopy` and `h.later` settle it.
- [ANNAHME] Wuchern and Welken as fourth and fifth phase, their base values, the voices' sounds and levels, the kicks' levels:
  not judged by ear.

## Drums, sequences, course of a song (`Drums.h`, `Sequences.h`, `Form.h`, `Instruments.*`)

- Drums are one lane (channel 15) with four pieces: kick 36, clap 39, hats 42/46, shaker 70. `Seed::kick.on` switches the lane,
  `Seed::drums` holds hat, shaker, clap, `StageSettings::drums` says which pieces play in a phase (bit 0 = kick).
  `drums::grow` looks at what the other lanes play and puts the hats where there is room. Hits and room are never random per loop.
- Drums are raw: after reverb and limiter, no panning, no echo. This is the owner's rule, effects on them belong to the arrangement.
  `Kick::keyed` (tune to the key) and `Kick::room` (others step back per hit) exist, both are off until someone turns them on.
- A sequence is text, one character a sixteenth, that names places in the chord. `grown:<n>` is crossed from three of the list.
  Who writes a lane: hand > composed line (AI) > sequence > own generator. Choosing a sequence drops the AI's line and the other way round.
- `Form.h`: ten elements (lanes 0 to 5, then the drum pieces). `shapeSong` lets them enter and leave over the phases; used by the
  variation without AI and by the factory Keimlinge. A lane with notes written by hand never leaves a phase it was in.
- Song by AI (`Request::song`): the model says what it checked and who plays in which phase, `readCourse` refuses a song that does not
  rise, Jev judges, up to `kRounds` rounds, then the lines are written. It is one undo step. `Request::mayPlay` leaves out what other
  Keimling tracks of the arrangement play already; on a track the phase lengths stay.
- Sources: `INS` picks a recorded instrument, decoded when first needed. Memory for echo, chorus and string comes the same way:
  the audio thread only notes the need, `Synth::provide()` fetches it. Whoever renders a `Synth` on its own must call
  `provide()` after `setPatch()`, else it measures another sound.
- The sequencer goes on where the last block ended (`playedTo_`), host positions are rounded.
- [ANNAHME] the drum levels, the casting of the factory Keimlinge, Welken being on in them,
  the AI being allowed to add lanes. Nothing of this was judged by ear.

## One harmony, one grid (`Accord.h`, `Factory.*`, `FactoryList.inc`)

- `accord::settle` is the last step of `buildSnapshot`, whatever wrote the notes. Order: hand, pad, bass, arpeggio, harmony, melody,
  second arpeggio. A carried note belongs to the chord, a short one between the beats may pass in steps, no semitone or minor ninth
  between tracks, nothing rings into a chord it does not belong to. `accord::measure` gives the same as numbers per bar.
- With drums on everything is on sixteenths (plus the common swing), triplets only if the user picks a triplet quantize.
- `fitLane` limits attack, release and echo of a sound for its lane and tempo. `workingSounds(role)` is the list of instruments that
  InstrumentTests measures: in tune over the range, there at once. The factory Keimlinge, the added voices and the listener use only those.
- `FactoryList.inc` was bred: several candidates per place, all rules measured, then scored by a listening model, the best stayed.
- [ANNAHME] nobody has judged the 64 by ear yet.

## The finished song is heard (`ai::Job::hear`, `play`, `mend` in `AiEar.*`)

- After Jev the peak phase is rendered offline (four bars) and played to `songModel` as single tracks and mix.
  Three cheap listeners judge at once (`kListeners`), the middle score counts and a fault counts when
  more than half name it (`agreed`). It names one fault per track. `mend` changes level, sound or line, the result is heard again, the higher score stays.
- When a track was added, faults of the other tracks may only change their level.
- `KeimlingProcessor::player()` returns null if parts of a song play: those never leave the computer.
- Listening models did not notice wrong timing, and of those tried only gemini-4-neon noticed a melody a semitone off, at 1.8 cents
  a listening. So pitch and beat are never left to them (`wrongNotes` is ignored) and the cheap meta/muse-ember-1.1 judges levels and sounds.

## Proposals from a language model (`Ai.h`, key in `AiKey.cpp`)
- `h.variation` and `h.randomGenes` with `ai: true` ask OpenRouter if a key is stored and the switch is on. Without the flag
  they stay local, so the arrangement decides for itself. The first keeps density and sounds, the second sets them too.
- `ai::Job` asks on its own thread: three requests at once with different directions, a strict JSON schema with fixed lists,
  8 s limit, one more round if there is time. The model names chords, the notes are built by the arranger from
  `Seed::composed` (a chord on every one, repeated over the loop, no substitutes or passing chords).
- With chord changes on, the model also writes `inside`: bar, beat on the chosen grid, chord. After a choice in the dialog
  (`Request::turnsOnly`) it writes only those, while our own changes already play. It is shown the chords on the one, not our
  changes, because it copied them. Jev compares with our own version, which stays if no proposal passes.
- `applyProposal()` refuses anything outside the lists, breaks of `judge()` and lines too close to the chords before.
  Then Jev (`typesafe/jev-1.13`, decisions API) scores harmony, parts and stages. A proposal needs 0.4, or at least
  the score of a local variation (never below 0.2). Without Jev the score of `judge()` decides.
- Flat keys are spelled with flats in requests. With sharps Jev scored good progressions near zero.
- `harmonyVar().ai` = busy, note, counter. An edit, undo, slot change or loaded state meanwhile drops the answer
  (`editCount_`). Every failure ends in a local variation and a note.
- The key: Windows DPAPI file in the user's Keimling folder, macOS keychain, elsewhere a file with mode 600. It is never
  sent to the page, never in a state, preset or message. Requests hold key, chords, style and settings, no names.
- Tests: `InstrumentTests ki` runs `AiTest.cpp` alone, with a made-up server (`ai::setTransport`).

## Sounds that grow (`Ear.h`, `Grow.h`)
- `listen()` renders a note with the real `Synth` and measures it: share of the sound that belongs to the played note,
  loudness, brightness, noise, attack, tail, movement. `distance()` says how different two sounds are.
- `inTune()` (`SoundSeed.h`) goes over every branch and random sound. Colour may change freely, the played note may not:
  before, 98 % of random sounds and most far branches had another pitch than the key. Now 2 % and up to 10 %.
- A layer can hold `dna:` + two hex digits per gene in `Seed::layerSounds`. It is the difference to the DNA it grew from,
  so a gene of the plant moves all layers. Pitch, switches and level are kept as they are. `grownSound()` is cheap and runs
  on the audio thread.
- `Character` = ten traits (brightness, warmth, ... space). `characterOf()` mixes DNA, settings and chance, `growBest()`
  grows six to eight sounds and keeps the best one: in tune, audible, close to the character, unlike the sound before.
- `h.grow` grows all layers or one (`i`). "Gene würfeln" uses it too, factory sounds stay selectable.

## A song on the branches (`song/`, `Sampled.h`)

See `song-seed.md`.

## The AI that listens (`AiEar.h`)
- `h.grow` with `ai: true`: `scene()` collects what plays now (patches with stage, macros and faders, notes, reverb).
  On the job thread `render()` makes six seconds, `factsText()` lists measurements, DNA, settings and effects.
- `qwen/qwen3.8-omni-flash` hears bass, pad and arpeggio alone and the mix, names one issue per layer and plans ten traits
  for each. About 9 s and 0.0005 $. With reasoning on it took 20 to 30 s and heard no better.
- Jev cannot hear. It compares the analysis with the measurements and judges the plan. In a test true analyses reached
  0.30 to 0.90, false ones hardly more than 0.28 (one of 14 passed), so 0.35 is needed. One more try, then Keimling grows the
  sounds on its own.
- `harmonyVar().ai.report` holds the last analysis for the page.

## Dev tool
`-DKEIMLING_BUILD_RENDER_TOOL=ON` builds `keimling_render`, which hosts the built VST3 and writes a WAV.

## Confirmed by the owner
Each slot has its own sound, bass always plays, mutation changes the seed itself.

## [ANNAHME] guesses to confirm
- "Neue creation" is the button "Neue Variation"; its dialog, the 36 factory recipes and how many changes "Wie oft" gives.
- Chord changes stay in the key (no borrowed chords) and quantize never moves a chord change.
- What the phrases do, which chords count as relatives, how often a passing chord comes, and the weights of the score.
- Branches of the plant are levelled towards the loudness of the seed (+18 / -12 dB at most), and a random sound is
  thrown again if it is almost silent (up to 12 times).
- Stage brightness moves filter 1 of the sound (0.5 = as designed). Stage attack/release are not used.
- Stage velocity 0.7 = unchanged (range 40 %..125 %).
- Stage chordComplexity is mixed 50/50 with the complexity gene.
- Swing delays off-beat 8ths/16ths by up to half a grid step.
- Mutation: chance per loop that one random harmony gene drifts by up to 0.12. Not during an offline bounce.
- Loading a ready-made Keimling turns the reverb to 30 % if it was off.
- "Gene würfeln" keeps key and scale.
- Which traits make which sound in `grow()`, and that a grown sound keeps its place when quite another DNA is loaded.
- What the model may set and in which ranges (density from 50 %), how many bars must change, the Jev threshold.
- 4/4 only; the DAW's time signature is not read yet.
- The balance of the ready-made Keimlinge was measured, not judged by ear.
