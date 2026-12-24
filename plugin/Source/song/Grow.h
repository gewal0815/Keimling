// From a taken-apart song to something new.
// The foot of a branch is "neu gewachsen": the snippet itself in new notes and a rhythm learned from its instrument.
// The tip is "100 % gekreuzt": the snippet moves like the snippet of another branch and plays in that one's rhythm.
#pragma once

#include "Song.h"
#include "../Sampled.h"

#include <keimling/Sequencer.h>

namespace song
{
// What the DNA (the seed of the branches) chooses for a branch.
struct Match { int partner = 0; int twist = 0; };   // partner: a role, twist: 0 .. numTwists - 1
inline constexpr int numTwists = 5;
const char* twistName (int);                        // for the user
Match matchFor (const Song&, int role, int branch, juce::uint32 branchSeed);

// The sound: own and crossed version of a snippet, ready for the synth. Some 10 to 50 ms, not for the audio thread.
std::shared_ptr<const km::Body> makeBody (const Song&, const Snippet&, const Snippet* partner, int twist);

// The notes of one branch over the loop. cross 0 = own rhythm, 1 = the partner's.
std::vector<keimling::PlayNote> weave (const keimling::PlaySnapshot& chords, const Song&, const Snippet&, int partner,
                                       float cross, int branch, uint64_t dice);

// The key of the song: 0..11 and whether it is minor.
struct Key { int pc = 0; bool minor = false; };
Key keyOf (const Song&);
} // namespace song
