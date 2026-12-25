// Ready moves for one bar, by style: "sus that resolves", "two bass steps up". They are
// written against the chord of the bar and the one after it, so they fit any key.
#pragma once

#include <keimling/seed/Seed.h>

#include <string>
#include <vector>

namespace km
{
struct Idea
{
    // from: 'c' the chord of the bar, 'n' the chord of the next bar, 'a' a fixed degree
    struct Step { int pos; char from; int shift; int colour; };   // colour 0 triad, 1 sus, 2 seventh, 3 ninth
    const char* name;               // UTF-8
    const char* group;
    std::vector<Step> steps;
};
const std::vector<Idea>& ideas();

// The chords of an idea in this key; empty when it does not work there (diminished or
// unplayable chords, twice the same).
std::vector<keimling::FixedChord> resolve (const Idea&, int bar, int degree, int nextDegree, int keyPc, keimling::ScaleType);
} // namespace km
