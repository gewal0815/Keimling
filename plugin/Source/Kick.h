// The four-on-the-floor kick: a few samples (plugin/samples) and a one-shot player.
#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <string>
#include <vector>

namespace km
{
struct KickSample
{
    const char* id;                 // as saved in the seed
    const char* name;               // UTF-8
    const char* group;              // "808", "909"
    std::vector<float> audio;       // mono
    double rate = 44100.0;
};
// Loaded once and never freed, so the audio thread may hold a pointer.
const std::vector<KickSample>& kickSamples();
const KickSample* kickSample (const std::string& id);   // unknown: the first one

class KickPlayer
{
public:
    void prepare (double sampleRate) { sr = sampleRate; for (auto& h : hits) h = {}; }
    // tune in semitones, decay 0..1 (1 = as recorded). Applies to the next hit.
    void set (const KickSample* s, float tuneTo, float decayTo) { sample = s; tune = tuneTo; decay = decayTo; }
    void noteOn (float velocity);
    void render (float* L, float* R, int n);            // overwrites
    void stop() { for (auto& h : hits) h.fade = juce::jmax (h.fade, 1.0e-6f); }
    bool silent() const { return hits[0].s == nullptr && hits[1].s == nullptr; }

private:
    struct Hit { const KickSample* s = nullptr; double pos = 0, inc = 0; float gain = 0, env = 1, fall = 1, fade = 0; int hold = 0; };
    std::array<Hit, 2> hits {};                         // the old one fades while the new one starts
    size_t last = 0;
    double sr = 44100.0;
    const KickSample* sample = nullptr;
    float tune = 0, decay = 1;
};
} // namespace km
