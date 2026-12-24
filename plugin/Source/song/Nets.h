// The two neural nets that take a song apart. They run on this computer, nothing is uploaded.
// The runtime (OpenVINO, Apache 2.0) and the big separation model are fetched once, when the first song is imported.
#pragma once

#include "Dsp.h"

#include <juce_core/juce_core.h>

#include <memory>

namespace song
{
using Progress = std::function<void (const char* what, float part)>;   // throws Cancelled to stop

class Nets
{
public:
    static juce::File folder();                 // where runtime and model are kept
    static bool ready();                        // both are there
    static juce::int64 downloadSize();          // bytes that are still missing
    static bool supported();                    // is there a runtime for this computer?

    // Fetches what is missing. Throws std::runtime_error with a text for the user.
    static void fetch (const Progress&);

    Nets();                                     // loads the runtime, throws
    ~Nets();

    struct Stems { Stereo bass, drums, voice, rest; };
    Stems separate (const Stereo&, const Progress&);

    // Notes in a polyphonic recording: start and length in seconds, MIDI pitch, strength.
    struct Note { double start, length; int pitch; float strength; };
    struct Find { float onset = 0.5f, frame = 0.3f, shortest = 0.06f; };
    std::vector<Note> notes (const Mono&, Find);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace song
