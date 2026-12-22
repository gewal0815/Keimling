#include "Factory.h"
#include "Presets.h"
#include "Synth.h"
#include <juce_core/juce_core.h>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

namespace km
{
using namespace keimling;
namespace
{
// Mitte des Bereichs `index` von `count` gleich großen Bereichen
constexpr float at (int index, int count) { return ((float) index + 0.5f) / (float) count; }
constexpr float padOff = at (0, 7), padQuarter = at (1, 7), padEighth = at (2, 7), padHalf = at (4, 7), padCharleston = at (5, 7), pad332 = at (6, 7);
constexpr float bassOff = at (0, 5), bassOct = at (1, 5), bassWalk = at (3, 5), bass332 = at (4, 5);
constexpr float rate8 = at (0, 3), rate16 = at (1, 3), rateTrip = at (2, 3);
constexpr float low = at (0, 3), high = at (2, 3);
}

const std::vector<FactorySeed>& factorySeeds()
{
    using S = ScaleType;
    static const std::vector<FactorySeed> list {
        { "Morgentau", "Ruhig", 7, S::Major, "canon", 8, "Warmes Pad", "Sub-Bass", "Harfe", 11,
          { { gene::Complexity, 0.6f }, { gene::ArpPresence, 0.8f }, { gene::ArpRate, rate8 }, { gene::BassActivity, 0.1f }, { gene::ArpGate, 0.8f } } },
        { "Moosboden", "Ruhig", 2, S::Dorian, "dna", 16, "Dunkles Pad", "Sub-Bass", "Kalimba", 23,
          { { gene::Complexity, 0.8f }, { gene::ArpPresence, 0.7f }, { gene::ArpPattern, low }, { gene::BassActivity, 0.1f }, { gene::Register, 0.4f } } },
        { "Nachtfalter", "Ruhig", 9, S::NaturalMinor, "epic", 8, "Glas-Pad", "Sub-Bass", "Spieluhr", 5,
          { { gene::ArpPresence, 0.9f }, { gene::ArpRate, rateTrip }, { gene::ArpOctaves, high }, { gene::BassActivity, 0.1f } } },
        { "Lagerfeuer", "Akustisch", 7, S::Major, "pop", 8, "Harfe", "Zupf-Bass", "Kalimba", 3,
          { { gene::Strum, 0.3f }, { gene::PadRhythm, padCharleston }, { gene::ArpPresence, 0.25f }, { gene::BassActivity, 0.9f }, { gene::PadPresence, 1.0f } } },
        { "Kellerjazz", "Jazz", 5, S::Major, "jazz", 8, "E-Piano", "Zupf-Bass", "Marimba", 17,
          { { gene::Complexity, 0.95f }, { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassWalk }, { gene::ArpPresence, 0.15f }, { gene::PadPresence, 1.0f }, { gene::Humanise, 0.7f } } },
        { "Bossa im Beet", "Jazz", 0, S::Major, "jazzlong", 8, "Sanfte Keys", "Zupf-Bass", "Marimba", 29,
          { { gene::Complexity, 0.9f }, { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpPresence, 0.2f }, { gene::PadPresence, 1.0f } } },
        { "Neonranke", "Elektronisch", 4, S::NaturalMinor, "popminor", 8, "Supersaw", "Reese-Bass", "Arp-Pluck", 41,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOct }, { gene::ArpPresence, 1.0f }, { gene::ArpOctaves, high }, { gene::PadPresence, 1.0f }, { gene::Humanise, 0.1f }, { gene::Complexity, 0.1f } } },
        { "Trancewurzel", "Elektronisch", 9, S::NaturalMinor, "epic", 16, "Supersaw", "Acid-Bass", "Pluck", 8,
          { { gene::BassStyle, bassOff }, { gene::ArpPresence, 1.0f }, { gene::ArpRate, rate16 }, { gene::ArpPattern, high }, { gene::EnergyCurve, 0.8f }, { gene::Complexity, 0.1f } } },
        { "Haus im Grünen", "Elektronisch", 5, S::Dorian, "twochord", 8, "Orgel", "FM-Bass", "Pluck", 31,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOff }, { gene::ArpPresence, 0.4f }, { gene::Complexity, 0.8f }, { gene::PadPresence, 1.0f }, { gene::ArpGate, 0.2f } } },
        { "Lo-Fi-Linde", "Elektronisch", 10, S::Major, "jazz", 4, "E-Piano", "Sub-Bass", "FM-Glocke", 13,
          { { gene::Complexity, 1.0f }, { gene::Strum, 0.25f }, { gene::PadRhythm, padHalf }, { gene::ArpPresence, 0.35f }, { gene::ArpRate, rate8 }, { gene::PadPresence, 1.0f }, { gene::Humanise, 0.9f } } },
        { "Epos der Eiche", "Film", 2, S::NaturalMinor, "epic", 16, "Streicher", "Reese-Bass", "Harfe", 37,
          { { gene::EnergyCurve, 1.0f }, { gene::ArpPresence, 0.9f }, { gene::ArpRate, rateTrip }, { gene::PadRhythm, padEighth }, { gene::BassOctave, low }, { gene::Cadence, high }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } } },
        { "Andalusische Rose", "Film", 4, S::Phrygian, "dna", 8, "Clavinet", "Zupf-Bass", "Harfe", 19,
          { { gene::Strum, 0.2f }, { gene::PadRhythm, pad332 }, { gene::Tension, 0.8f }, { gene::ArpPresence, 1.0f }, { gene::BassActivity, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } } },
        { "Bläserblüte", "Film", 10, S::Mixolydian, "blues", 12, "Synth-Brass", "FM-Bass", "E-Piano", 47,
          { { gene::PadRhythm, padQuarter }, { gene::BassStyle, bassWalk }, { gene::ArpPresence, 0.2f }, { gene::Complexity, 0.7f }, { gene::PadPresence, 1.0f } } },
    };
    return list;
}

Seed makeFactorySeed (const FactorySeed& f)
{
    Seed s = makeBaseSeed (f.name);
    s.strain = f.style;
    s.genome[gene::Key] = at (f.key, 12);
    s.genome[gene::Scale] = at ((int) f.scale, (int) ScaleType::Count);
    for (auto& g : f.genes) s.genome[(size_t) g.first] = g.second;
    s.progression = progressionIndex (f.progression);
    s.loopBars = f.bars;
    s.randomSeed = f.variation;
    s.layerSounds = { f.bass, "", f.arp };
    sanitise (s);
    return s;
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
        syn->setPatch(p.genes);
        syn->noteOn(notes[l], 0.7f);
        std::vector<float> L(size_t{len}), R(size_t{len});
        double rms = 0.0;
        for (int window = 0; window < 6; ++window) {
            syn->render(L.data(), R.data(), len);
            double sum = 0.0;
            for (size_t i = 0; i < L.size(); ++i) sum += double(L[i]) * L[i] + double(R[i]) * R[i];
            rms = std::max(rms, std::sqrt(sum / (2.0 * len)));
        }
        Genome g = p.genes;
        if (rms > 1e-5) g[VO] = juce::jlimit(0.1f, 1.0f, g[VO] * float(std::sqrt(double(target[l]) / rms)));
        return &cache.emplace(id, g).first->second;
    }
    return nullptr;
}
} // namespace km
