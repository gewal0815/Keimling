// Recorded instruments as the source of an oscillator (gene INS). Decoded when a sound first asks for one and kept
// from then on, so the audio thread may use it without locks.
#pragma once

#include "Sampled.h"

#include <memory>

namespace km
{
struct InstrumentInfo { const char *id, *name; };    // UTF-8
const InstrumentInfo* instrumentInfo (int no);              // 1.. as in gene INS, null = free place
int numInstruments();

inline bool hasInstrument (int no) { return instrumentInfo (no) != nullptr; }
std::shared_ptr<const Body> instrument (int no);            // any thread: null = not loaded
void loadInstrument (int no);                               // not on the audio thread
} // namespace km
