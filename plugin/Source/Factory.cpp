#include "Factory.h"
#include "Presets.h"
#include "Synth.h"
#include <juce_core/juce_core.h>
#include <keimling/Form.h>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

namespace km
{
using namespace keimling;
const std::vector<FactorySeed>& factorySeeds()
{
    using S = ScaleType;
    static const std::vector<FactorySeed> list {
#include "FactoryList.inc"
    };
    return list;
}

Seed makeFactorySeed (const FactorySeed& f)
{
    Seed s = makeBaseSeed (f.name);
    s.strain = f.style;
    auto set = [&] (int gene, float v) { s.genome[size_t (gene)] = v; };
    set (gene::Key, (float (f.key) + 0.5f) / 12.0f);
    set (gene::Scale, (float (int (f.scale)) + 0.5f) / float (int (ScaleType::Count)));
    set (gene::Complexity, f.colour);
    set (gene::PadPresence, 1.0f);
    set (gene::ArpPresence, 1.0f);
    set (gene::BassActivity, 0.3f);
    set (gene::Humanise, 0.3f);
    s.progression = progressionIndex (f.progression);
    s.loopBars = f.bars;
    s.randomSeed = f.dice;
    s.layerSounds = { f.sounds[0], "", f.sounds[2] };
    s.sequences = { f.steps[0], f.steps[1], f.steps[2], "", f.steps[3], "" };
    s.parts[2] = f.sounds[2][0] != 0;
    s.trim = { 1.05f, 1.0f, 0.95f };
    for (size_t i = 0; i < 2; ++i)      // harmony, melody
    {
        auto& v = s.voices[i];
        v.on = f.sounds[3 + i][0] != 0;
        v.sound = f.sounds[3 + i];
        v.dice = f.dice + i;
        v.density = i == 0 ? 0.4f : 0.45f + 0.35f * f.busy;
        v.feel = i == 0 ? 0.3f : 0.4f;
        v.level = i == 0 ? 0.6f : 0.85f;
    }
    // The drums as recorded: not tuned, not shortened, nobody ducks for them.
    s.kick.on = std::any_of (f.kit.begin(), f.kit.end(), [] (const char* k) { return k[0] != 0; });
    const bool kick = f.kit[0][0] != 0;
    if (kick) s.kick.sample = f.kit[0];
    s.kick.level = 0.75f;
    static constexpr float loud[] { 0.4f, 0.32f, 0.5f };
    for (size_t i = 0; i < 3; ++i)
    {
        auto& d = s.drums[i];
        d.on = f.kit[i + 1][0] != 0;
        if (d.on) d.sample = f.kit[i + 1];
        d.level = loud[i];
        d.density = f.busy;
    }
    // Keimen, Wachsen, Bluehen, Wuchern, Welken. The chords, the beat and the octave are the same in all of
    // them; what changes is who plays, how much and how bright.
    static constexpr int lengths[4][5] { { 4, 8, 16, 4, 4 }, { 8, 16, 16, 8, 8 }, { 16, 16, 32, 8, 16 }, { 16, 16, 16, 16, 16 } };
    static constexpr float bright[] { 0.4f, 0.5f, 0.68f, 0.6f, 0.42f }, calm[] { 0.45f, 0.6f, 0.75f, 0.65f, 0.45f };
    const auto& bars = lengths[f.form == 's' ? 0 : f.form == 'l' ? 2 : f.form == 'w' ? 3 : 1];
    for (size_t i = 0; i < s.stages.size(); ++i)
    {
        auto& st = s.stages[i];
        st.on = true;
        st.lengthBars = bars[i];
        st.swing = 0.0f;
        st.octaveShift = 0;
        st.mutationRate = 0.0f;
        st.chordComplexity = f.colour;
        st.brightness = bright[i];
        st.density = calm[i] + 0.2f * f.busy;
        if (! kick) st.drums &= ~1;
    }
    shapeSong (s, f.dice);
    sanitise (s);
    return s;
}

float soundLevel (const Genome& g, int note, const std::shared_ptr<const Body>& body, float cross)
{
    constexpr int rate = 24000, len = rate / 3;
    auto syn = std::make_unique<Synth>();
    syn->prepare (rate);
    syn->setPatch (g);
    syn->provide();
    syn->setBody (body, cross);
    syn->noteOn (note, 0.7f);
    std::vector<float> L (size_t { len }), R (size_t { len });
    double best = 1e-10;
    for (int window = 0; window < 3; ++window)
    {
        std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
        syn->render (L.data(), R.data(), len);
        double sum = 0.0;
        for (size_t i = 0; i < L.size(); ++i) sum += double (L[i]) * L[i] + double (R[i]) * R[i];
        best = std::max (best, sum / (2.0 * len));
    }
    return float (10.0 * std::log10 (best));
}

const std::vector<const char*>& workingSounds (Role r)
{
    static const std::vector<const char*> sounds[] {
        { "Sub-Bass", "Pump-Bass", "Technobass", "Klick-Bass", "FM-Bass", "Zupf-Bass", "Reese-Bass", "Acid-Bass" },
        { "Warmes Pad", "Streicher", "Synthwave-Pad", "Dunkles Pad", "Glas-Pad", "Schwebender Falter", "Supersaw", "Orgelnebel" },
        { "E-Piano", "Sanfte Keys", "House-Orgel", "Rave-Piano", "Flügel", "Filz-Flügel", "FM-Piano 81", "Dub-Akkord", "Future-Akkord" },
        { "Streicher", "Warmes Pad", "Glas-Pad", "Orgelnebel", "Schwebender Falter", "Dunkles Pad" },
        { "Pluck", "Trance-Zupfer", "Tropen-Zupfer", "Harfe", "Marimba", "Kalimba", "Spieluhr", "Gläserner Falter", "Vibraphon", "Konzertharfe" },
        { "Weicher Lead", "Falter-Lead", "Rechteck-Lead", "Säge-Lead", "Festival-Lead", "FM-Lead", "Schmaler Puls", "Vibraphon", "Filz-Flügel" },
    };
    return sounds[size_t (r)];
}

Role roleOfLane (int lane)
{
    static constexpr Role roles[] { Role::Bass, Role::Pad, Role::Pluck, Role::Harmony, Role::Lead, Role::Pluck };
    return roles[size_t (std::clamp (lane, 0, 5))];
}

std::string workingSound (Role r, uint64_t dice, const std::string& except)
{
    std::vector<std::string> all;
    for (const auto* s : workingSounds (r)) if (except != s) all.emplace_back (s);
    return all[size_t (keimling::Rng (dice * 0x9E3779B97F4A7C15ull + 3).next() % all.size())];
}

void fitLane (Genome& g, int layer, double bpm, bool drums)
{
    const auto& def = geneDefs();
    auto most = [&] (int gene, double top)
    {
        const auto i = size_t (gene);
        if ((double) mapGene (def[i], g[i]) > top) g[i] = unmapGene (def[i], (float) top);
    };
    const auto l = size_t (std::clamp (layer, 0, 2));
    const double beat = 60.0 / std::clamp (bpm, 40.0, 300.0);
    static constexpr double attackIn[] = { 0.006, 0.05, 0.012 }, attackFree[] = { 0.03, 0.6, 0.12 };
    static constexpr double ringIn[] = { 0.2, 0.6, 0.6 }, ringFree[] = { 0.5, 1.5, 1.2 };     // beats
    const double attack = drums ? attackIn[l] : attackFree[l], ring = beat * (drums ? ringIn[l] : ringFree[l]);
    most (AA, attack);
    most (FA, 2.0 * attack);
    most (AR, ring);
    most (FR, ring);
    // An echo repeats what was: quiet, soon gone, and on the sixteenths of the drums.
    most (EM, l == 0 ? 0.0 : 0.16);
    most (EF, 0.3);
    const double now = 0.001 * (double) mapGene (def[size_t (ET)], g[size_t (ET)]) / beat;
    double best = 0.25;
    for (const double x : { 0.5, 0.75, 1.0 }) if (std::abs (std::log (x / now)) < std::abs (std::log (best / now))) best = x;
    g[size_t (ET)] = unmapGene (def[size_t (ET)], (float) (1000.0 * best * beat));
}

// What would sound beside the written note: oscillators tuned to a fifth or a second, a
// pitch that falls into place, wide detuning and deep vibrato.
static Genome tuned (Genome g, int layer)
{
    const auto& def = geneDefs();
    auto value = [&] (int gene) { return mapGene (def[size_t (gene)], g[size_t (gene)]); };
    auto set = [&] (int gene, float v) { g[size_t (gene)] = unmapGene (def[size_t (gene)], v); };
    for (const int s : { O2S, O3S }) if (std::abs (std::remainder (value (s), 12.0f)) > 0.01f) set (s, 0.0f);
    for (const int f : { O2F, O3F }) set (f, std::clamp (value (f), -7.0f, 7.0f));
    if (layer != 0 || std::abs (value (MP)) > 12.5f) set (MP, 0.0f);
    set (O1D, std::min (value (O1D), layer == 0 ? 10.0f : 16.0f));
    set (L1P, std::min (value (L1P), 8.0f));
    set (DFT, std::min (value (DFT), 0.1f));
    return g;
}

// Factory sound for a layer, brought to a common loudness: the presets differ by
// more than 20 dB, which would make bass or arpeggio drown the rest. Message thread
// or offline bounce; the result is kept, so each sound is measured once.
const Genome* balancedSound(const std::string& name, int layer) {
    if (name.empty()) return nullptr;
    static std::mutex mutex;
    static std::map<std::pair<std::string, int>, Genome> cache;
    std::lock_guard<std::mutex> lock(mutex);
    const auto id = std::make_pair(name, layer);
    if (const auto it = cache.find(id); it != cache.end()) return &it->second;
    for (const auto& p : factoryPresets()) {
        if (p.name != name) continue;
        const int notes[] = {41, 62, 76};
        const float target[] = {0.09f, 0.075f, 0.08f};
        const auto l = size_t(juce::jlimit(0, 2, layer));
        // Loudest 0.4 s of a held note, so slow pads count at full level too.
        constexpr int rate = 24000, len = rate * 2 / 5;
        auto syn = std::make_unique<Synth>();
        syn->prepare(rate);
        Genome g = tuned(p.genes, layer);
        fitLane(g, layer, 120.0, false);
        syn->setPatch(g);
        syn->provide();
        syn->noteOn(notes[l], 0.7f);
        std::vector<float> L(size_t{len}), R(size_t{len});
        double rms = 0.0;
        float peak = 0.0f;
        for (int window = 0; window < 6; ++window) {
            syn->render(L.data(), R.data(), len);
            double sum = 0.0;
            for (size_t i = 0; i < L.size(); ++i) {
                sum += double(L[i]) * L[i] + double(R[i]) * R[i];
                peak = std::max({peak, std::abs(L[i]), std::abs(R[i])});
            }
            rms = std::max(rms, std::sqrt(sum / (2.0 * len)));
        }
        rms = std::max(rms, 0.25 * double(peak));  // a short stroke is as loud as its start once it is repeated
        if (rms > 1e-5) g[VO] = juce::jlimit(0.1f, 1.0f, g[VO] * float(std::sqrt(double(target[l]) / rms)));
        return &cache.emplace(id, g).first->second;
    }
    return nullptr;
}
} // namespace km
