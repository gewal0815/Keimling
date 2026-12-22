// Listens to a sound: renders a note with the real synth and measures what comes out.
// Used to keep grown sounds in tune and audible, and to describe them to the AI.
#pragma once

#include "Genes.h"

#include <string>
#include <vector>

namespace km
{
struct Heard
{
    float level = -100;     // dB, loudest 0.3 s
    float tune = 0;         // 0..1: share of the sound that belongs to the played note
    float bright = 0;       // Hz, centre of the spectrum
    float noise = 0;        // 0..1: 0 = clear tone, 1 = noise
    float low = 0;          // 0..1: share below 150 Hz
    float attack = 0;       // s until 80 % of the loudest level
    float sustain = 0;      // level at the end of the held note against the loudest, 0..1
    float tail = 0;         // s until the released note has faded by 40 dB
    float movement = 0;     // 0..1: how much brightness and level move while held
    float width = 0;        // 0..1: stereo
    std::array<float, 8> shape {};  // spectrum in 8 bands from 60 Hz to 16 kHz, shares of the whole
    bool finite = true;
};

// About 10 ms of computing for a held note of 1.2 s. Not for the audio thread.
Heard listen (const Genome&, int note, float held = 1.2f);

// How different two sounds are for the ear, 0 = the same, around 1 = clearly another sound.
float distance (const Heard&, const Heard&);
} // namespace km
