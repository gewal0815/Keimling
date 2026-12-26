// A snippet of a song as the sound source of the synth. It replaces the oscillators; filters, envelopes, LFOs and
// effects stay, so the DNA works on it. It comes twice: as it is, and crossed with a second snippet. The synth
// blends from one to the other, that is the way along the branch.
#pragma once

#include "Genes.h"

#include <array>
#include <memory>
#include <vector>

namespace km
{
struct Body
{
    std::vector<float> own[2], cross[2];        // same length, same place in time
    double rate = 44100;
    float root = 60;                            // note at which it plays unchanged
    bool tonal = true;                          // false: always plays unchanged
    bool poly = false;                          // holds a chord: notes that start together play it once
    float reach = 12;                           // semitones it may be moved, beyond that the octave changes
    int loopA = -1, loopB = -1;
    std::array<float, 12> chroma {};
    float gain = 1;
    std::vector<std::shared_ptr<const Body>> zones;     // an instrument: one recording per stretch of keys, lowest first

    int size() const { return (int) own[0].size(); }     // own[1] empty = mono
    const std::shared_ptr<const Body>* zoneFor (int note) const;    // null = none, it plays itself
    // How far to move it for these pitch classes (bit 0 = C) or for one note.
    float shiftFor (int note) const;
    float shiftFor (unsigned pitchClasses, int lowest) const;
};

// The DNA for a sampled sound: at the start values the snippet plays untouched, every change of a gene is a
// change of the snippet. Cheap, also for the audio thread.
Genome sampledPatch (const Genome&);
} // namespace km
