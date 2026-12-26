// Takes everything that is neither drums, bass nor voice apart into pad (stands), chords (struck, several notes)
// and lead (struck, one voice). First the notes are found, then every timbre learns its own overtones.
#pragma once

#include "Nets.h"

namespace song
{
struct Synths { Stereo pad, chords, lead; };
Synths splitSynths (const Stereo& rest, double beatSeconds, Nets&, const Progress&);
} // namespace song
