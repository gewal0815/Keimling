// Sounds for bass, pad and arpeggio that grow out of the DNA of the seed instead of a
// fixed list. A grown sound is kept as the difference to the DNA, so turning a gene of
// the plant still moves all three. Pitch and level are kept as they are.
#pragma once

#include "Ear.h"
#include "SoundSeed.h"

#include <keimling/seed/Seed.h>

#include <string>

namespace km
{
// What a sound should be like, each 0..1. The AI and the dice speak this language.
enum Trait { Bright, Warm, Soft, Long, Motion, Grit, Wide, Air, Metal, Space, numTraits };
using Character = std::array<float, numTraits>;
const char* traitName (int);            // English, for the language model

// One of the layers 0 bass, 1 pad, 2 arpeggio.
Genome grow (int layer, const Genome& dna, const Character&, juce::uint32 dice);
// Grows several, listens to them and takes the best one: in tune, audible, close to the
// character and different from `avoid`. About 60 ms. Not for the audio thread.
Genome growBest (int layer, const Genome& dna, const Character&, juce::uint32 dice, const std::vector<Heard>& avoid = {});
int layerNote (int layer);              // a typical note, for listening
float layerLevel (int layer);           // the loudness all sounds of a layer are brought to, in dB
// A new character: partly the DNA, partly the settings of the seed, the rest is thrown.
Character characterOf (int layer, const Genome& dna, const keimling::Seed&, juce::uint32 dice);
// The three layers at once, on three threads: the text for keimling::Seed::layerSounds.
// `avoid` holds the sounds before, the new ones shall differ from them.
std::array<std::string, 3> growLayers (const Genome& dna, const std::array<Character, 3>&, juce::uint32 dice, const std::array<Genome, 3>& avoid);

// As text in the seed file: "dna:" + two digits per gene.
struct Grown { bool on = false; Genome add {}; };
std::string grownText (const Genome& sound, const Genome& dna);
Grown parseGrown (const std::string&);
Genome grownSound (const Grown&, const Genome& dna);   // cheap, also for the audio thread
} // namespace km
