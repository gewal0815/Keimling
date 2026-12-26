// The drum lane: kick, hi-hat, shaker and clap samples (plugin/samples) and a one-shot player for one of them.
#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <string>
#include <vector>

namespace km
{
struct KickSample
{
    const char* id = "";            // as saved in the seed
    const char* name = "";          // UTF-8
    const char* group = "";         // "808", "909", "Akustisch"
    int piece = -1;                 // as keimling::drumOf: -1 kick, 0 hat, 1 shaker, 2 clap
    std::vector<float> audio, open; // mono; open = the hat struck open
    float note = 0;                 // kick: the note it settles on
    double rate = 44100.0;
};
// Loaded once and never freed, so the audio thread may hold a pointer.
const std::vector<KickSample>& kickSamples();
const KickSample* kickSample (const std::string& id, int piece = -1);   // unknown: the first one of that piece
float keyShift (const KickSample& kick, int keyPc);      // semitones to the nearest key note or fifth

class KickPlayer
{
public:
    void prepare (double sampleRate) { sr = sampleRate; for (auto& h : hits) h = {}; }
    // tune in semitones, decay 0..1 (1 = as recorded). Applies to the next hit.
    void set (const KickSample* s, float tuneTo, float decayTo) { sample = s; tune = tuneTo; decay = decayTo; }
    void noteOn (float velocity, bool open = false);
    void render (float* out, int n);                    // overwrites
    void stop() { for (auto& h : hits) h.fade = juce::jmax (h.fade, 1.0e-6f); }
    bool silent() const { return hits[0].x == nullptr && hits[1].x == nullptr; }

private:
    struct Hit { const std::vector<float>* x = nullptr; double pos = 0, inc = 0; float gain = 0, env = 1, fall = 1, fade = 0; int hold = 0; };
    std::array<Hit, 2> hits {};                         // the old one fades while the new one starts
    size_t last = 0;
    double sr = 44100.0;
    const KickSample* sample = nullptr;
    float tune = 0, decay = 1;
};
} // namespace km
