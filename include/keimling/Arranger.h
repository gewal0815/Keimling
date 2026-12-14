// Keimling arranger: turns one strain (24 genes) into a looped, orchestrated,
// randomised chord arrangement of 1..128 bars, using only playable chords.
#pragma once

#include "ChordEngine.h"

#include <cmath>

namespace keimling {

constexpr int kMinBars = 1;
constexpr int kMaxBars = 128;

// [ANNAHME] Which gene drives what. The real Keimling gene layout is unknown;
// remap these indices once the plugin code is available.
namespace gene {
enum : int {
    Key = 0,            // root note C..B
    Scale = 1,          // scale / mode
    Complexity = 2,     // triads -> 7ths -> 9ths
    Tension = 3,        // prefers dominant / unstable degrees
    Register = 4,       // chord centre pitch
    HarmonicRhythm = 5, // 1 or 2 chords per bar
    Repetition = 6,     // how much phrases repeat
    BassActivity = 7,   // bass pattern density
    PadPresence = 8,    // how often the pad layer plays
    ArpPresence = 9,    // how often the arpeggio layer plays
    ArpRate = 10,       // 8ths / 16ths / triplets
    ArpDirection = 11,  // up / down / up-down / random
    Velocity = 12,      // overall dynamics
    Humanise = 13,      // velocity jitter
    EnergyCurve = 14,   // flat vs. build-up-and-release over the loop
    Span = 15,          // allowed hand span (playability)
    // 16..23 currently unused by the chord engine.
};
}

enum class Part : uint8_t { Bass = 0, Pad = 1, Arp = 2 };

struct NoteEvent {
    int pitch;          // MIDI note
    double startBeat;   // from the start of the loop
    double lengthBeats;
    int velocity;       // 1..127
    Part part;
};

struct BarSlot {
    int bar;            // 0-based
    double startBeat;   // inside the loop
    double lengthBeats;
    Chord chord;        // with voicing in chord.notes
};

struct Arrangement {
    int bars = 4;
    int beatsPerBar = 4;
    int keyPc = 0;
    ScaleType scale = ScaleType::Major;
    std::vector<BarSlot> chords;   // in time order
    std::vector<NoteEvent> notes;  // all parts, in time order
    double loopLengthBeats() const { return double(bars * beatsPerBar); }
};

struct ArrangerSettings {
    int bars = 8;           // bar selector 1..128 (clamped)
    int beatsPerBar = 4;    // [ANNAHME] 4/4
    uint64_t seed = 0;      // "Randomise" button: new seed -> new arrangement
    PlayabilityRules rules = {};
};

namespace detail {

inline int geneIndex(float g, int count) {
    int i = int(std::clamp(g, 0.0f, 1.0f) * float(count));
    return std::min(i, count - 1);
}

// Functional-harmony transitions between scale degrees (0 = I ... 6 = vii).
// weights[from][to]
inline double degreeWeight(int from, int to, double tension) {
    static const double w[7][7] = {
        // I    ii   iii  IV   V    vi   vii
        {0.2, 1.0, 0.6, 1.4, 1.4, 1.2, 0.3},  // I
        {0.4, 0.2, 0.3, 0.5, 1.6, 0.4, 0.8},  // ii
        {0.4, 0.5, 0.1, 0.9, 0.4, 1.4, 0.2},  // iii
        {1.2, 0.8, 0.3, 0.2, 1.5, 0.5, 0.6},  // IV
        {1.8, 0.3, 0.4, 0.5, 0.2, 1.0, 0.3},  // V
        {0.6, 1.2, 0.5, 1.3, 0.9, 0.1, 0.3},  // vi
        {1.6, 0.2, 0.7, 0.2, 0.4, 0.5, 0.1},  // vii
    };
    double x = w[from][to];
    // Tension pushes towards V and vii, away from I.
    if (to == 4 || to == 6) x *= 0.6 + tension * 1.2;
    if (to == 0) x *= 1.4 - tension * 0.8;
    return x;
}

}  // namespace detail

class Arranger {
public:
    static Arrangement generate(const Genome& g, const ArrangerSettings& s) {
        using namespace detail;
        Arrangement a;
        a.bars = std::clamp(s.bars, kMinBars, kMaxBars);
        a.beatsPerBar = std::max(1, s.beatsPerBar);
        a.keyPc = geneIndex(g[gene::Key], 12);
        a.scale = ScaleType(geneIndex(g[gene::Scale], int(ScaleType::Count)));

        Rng rng(hashGenome(g, s.seed));

        PlayabilityRules rules = s.rules;
        rules.maxComplexity = std::min(rules.maxComplexity, geneIndex(g[gene::Complexity], 4));
        rules.maxHandSpan = std::min(rules.maxHandSpan, 10 + geneIndex(g[gene::Span], 5));  // 10..14

        ChordGenerator gen(a.keyPc, a.scale, rules);
        const auto& pool = gen.playableChords();
        if (pool.empty()) return a;  // rules too strict: nothing is playable

        const double tension = g[gene::Tension];
        const int centre = 54 + geneIndex(g[gene::Register], 19);  // F#3..C5
        const int chordsPerBar = (g[gene::HarmonicRhythm] > 0.7f && a.beatsPerBar % 2 == 0) ? 2 : 1;
        const double repetition = g[gene::Repetition];
        const int totalSlots = a.bars * chordsPerBar;

        // 1) Progression of scale degrees, phrase-based with repeats.
        std::vector<int> degrees = makeDegrees(rng, totalSlots, tension, repetition, pool);

        // 2) Pick chord type per slot and voice it smoothly; the loop wraps,
        //    so the last chord is also checked against the first.
        std::vector<int> prev;
        const double slotLen = double(a.beatsPerBar) / chordsPerBar;
        std::vector<std::vector<int>> typeCache(7);
        for (const auto& c : pool) typeCache[size_t(c.degree)].push_back(c.typeIndex);

        for (int i = 0; i < totalSlots; ++i) {
            const int deg = degrees[size_t(i)];
            Chord chosen;
            bool found = false;
            // Try types for this degree in random order until one voices playably.
            auto types = typeCache[size_t(deg)];
            shuffleWeighted(rng, types, g[gene::Complexity]);
            for (int ti : types) {
                auto v = gen.voice((a.keyPc + scaleSteps(a.scale)[size_t(deg)]) % 12, ti, prev, centre);
                if (v.empty()) continue;
                chosen.rootPc = (a.keyPc + scaleSteps(a.scale)[size_t(deg)]) % 12;
                chosen.typeIndex = ti;
                chosen.degree = deg;
                chosen.notes = v;
                found = true;
                break;
            }
            if (!found) {
                // Fallback: any playable chord that connects (keeps loop playable).
                for (const auto& c : pool) {
                    auto v = gen.voice(c.rootPc, c.typeIndex, prev, centre);
                    if (v.empty()) continue;
                    chosen = c;
                    chosen.notes = v;
                    found = true;
                    break;
                }
            }
            if (!found) {  // restart voice leading from scratch
                const auto& c = pool[size_t(rng.range(0, int(pool.size()) - 1))];
                chosen = c;
                chosen.notes = gen.voice(c.rootPc, c.typeIndex, {}, centre);
            }
            prev = chosen.notes;
            BarSlot slot;
            slot.bar = i / chordsPerBar;
            slot.startBeat = i * slotLen;
            slot.lengthBeats = slotLen;
            slot.chord = chosen;
            a.chords.push_back(slot);
        }

        // 3) Orchestrate the three layers.
        orchestrate(a, g, rng);
        return a;
    }

private:
    static std::vector<int> makeDegrees(Rng& rng, int slots, double tension, double repetition,
                                        const std::vector<Chord>& pool) {
        using namespace detail;
        std::array<bool, 7> available{};
        for (const auto& c : pool) available[size_t(c.degree)] = true;

        auto step = [&](int from) {
            std::vector<double> w(7);
            for (int to = 0; to < 7; ++to) w[size_t(to)] = available[size_t(to)] ? degreeWeight(from, to, tension) : 0.0;
            int r = rng.weighted(w);
            return r < 0 ? from : r;
        };

        int start = available[0] ? 0 : 5;  // tonic, else relative
        if (!available[size_t(start)]) for (int d = 0; d < 7; ++d) if (available[size_t(d)]) { start = d; break; }

        std::vector<int> deg;
        const int phrase = std::min(slots, 4);
        std::vector<int> motif;
        int cur = start;
        for (int i = 0; i < slots; ++i) {
            if (i == 0) { deg.push_back(start); motif.push_back(start); continue; }
            bool phraseStart = (i % phrase == 0);
            if (phraseStart && int(motif.size()) == phrase && rng.chance(repetition)) {
                // Repeat the first phrase (optionally with a varied ending).
                for (int k = 0; k < phrase && i < slots; ++k, ++i) {
                    int d = motif[size_t(k)];
                    if (k == phrase - 1 && rng.chance(0.35)) d = step(deg.back());
                    deg.push_back(d);
                }
                --i;
                cur = deg.back();
                continue;
            }
            cur = step(cur);
            deg.push_back(cur);
            if (int(motif.size()) < phrase) motif.push_back(cur);
        }
        // Loop closure: the last chord should lead back into the first one.
        if (slots > 2) {
            std::vector<double> w(7);
            for (int d = 0; d < 7; ++d)
                w[size_t(d)] = available[size_t(d)] ? degreeWeight(deg[size_t(slots) - 2], d, tension) *
                                                          degreeWeight(d, deg[0], tension)
                                                    : 0.0;
            int r = rng.weighted(w);
            if (r >= 0) deg[size_t(slots) - 1] = r;
        }
        return deg;
    }

    static void shuffleWeighted(Rng& rng, std::vector<int>& types, float complexityGene) {
        // Fisher-Yates, then stable-sort so richer chords come first when the
        // complexity gene is high, simpler ones when it is low.
        for (size_t i = types.size(); i > 1; --i) std::swap(types[i - 1], types[size_t(rng.range(0, int(i) - 1))]);
        std::vector<std::pair<double, int>> keyed;
        for (int t : types) {
            double c = chordTypes()[size_t(t)].complexity / 3.0;
            double score = -std::abs(c - complexityGene) + rng.uniform() * 0.35;
            keyed.push_back({score, t});
        }
        std::stable_sort(keyed.begin(), keyed.end(), [](auto& x, auto& y) { return x.first > y.first; });
        for (size_t i = 0; i < types.size(); ++i) types[i] = keyed[i].second;
    }

    static void orchestrate(Arrangement& a, const Genome& g, Rng& rng) {
        using namespace detail;
        const double baseVel = 60 + g[gene::Velocity] * 50;  // 60..110
        const double jitter = g[gene::Humanise] * 12;
        const double curveAmt = g[gene::EnergyCurve];
        auto vel = [&](double energy, double scale) {
            double v = baseVel * scale * (0.75 + 0.25 * energy) + (rng.uniform() * 2 - 1) * jitter;
            return std::clamp(int(std::lround(v)), 1, 127);
        };
        // Energy over the loop: 0..1, rises to the middle and falls back so the
        // loop seam stays smooth.
        auto energyAt = [&](int bar) {
            if (a.bars <= 1) return 1.0;
            double t = double(bar) / double(a.bars);
            double arch = 0.5 - 0.5 * std::cos(t * 2.0 * 3.14159265358979);
            return (1.0 - curveAmt) + curveAmt * arch;
        };

        const int arpModes[] = {2, 4, 3};  // notes per beat: 8ths, 16ths, triplets
        const int arpPerBeat = arpModes[geneIndex(g[gene::ArpRate], 3)];
        const int arpDir = geneIndex(g[gene::ArpDirection], 4);
        const int bassMode = geneIndex(g[gene::BassActivity], 3);

        for (const auto& slot : a.chords) {
            const double e = energyAt(slot.bar);
            const auto& notes = slot.chord.notes;
            if (notes.empty()) continue;

            // Bass: root in octave 2 (always plays, it anchors the loop).
            int bass = 36 + (slot.chord.rootPc % 12);
            if (bass > 47) bass -= 12;
            int fifth = bass + 7;
            if (bassMode == 0) {
                a.notes.push_back({bass, slot.startBeat, slot.lengthBeats * 0.95, vel(e, 1.0), Part::Bass});
            } else {
                const int hits = int(slot.lengthBeats);
                for (int b = 0; b < hits; ++b) {
                    int p = (bassMode == 2 && b % 2 == 1) ? fifth : bass;
                    a.notes.push_back({p, slot.startBeat + b, 0.9, vel(e, b == 0 ? 1.0 : 0.85), Part::Bass});
                }
            }

            // Pad: sustained voicing; presence scales with gene and energy.
            if (rng.chance(std::clamp(g[gene::PadPresence] * 0.6 + e * 0.5, 0.0, 1.0))) {
                for (int n : notes)
                    a.notes.push_back({n, slot.startBeat, slot.lengthBeats, vel(e, 0.7), Part::Pad});
            }

            // Arp: chord tones one octave up, only when energy allows.
            if (rng.chance(std::clamp(g[gene::ArpPresence] * e, 0.0, 1.0))) {
                std::vector<int> seq;
                for (int n : notes) seq.push_back(n + 12 <= 108 ? n + 12 : n);
                if (arpDir == 1) std::reverse(seq.begin(), seq.end());
                if (arpDir == 2 && seq.size() > 2)
                    for (size_t i = seq.size() - 2; i > 0; --i) seq.push_back(seq[i]);
                const int steps = int(slot.lengthBeats * arpPerBeat);
                const double len = 1.0 / arpPerBeat;
                for (int k = 0; k < steps; ++k) {
                    int p = arpDir == 3 ? seq[size_t(rng.range(0, int(seq.size()) - 1))] : seq[size_t(k) % seq.size()];
                    a.notes.push_back({p, slot.startBeat + k * len, len * 0.9, vel(e, k % arpPerBeat == 0 ? 0.8 : 0.65),
                                       Part::Arp});
                }
            }
        }
        std::stable_sort(a.notes.begin(), a.notes.end(),
                         [](const NoteEvent& x, const NoteEvent& y) { return x.startBeat < y.startBeat; });
    }
};

// Convenience: the playback position inside the loop (all bars looped).
inline double loopPosition(const Arrangement& a, double hostBeat) {
    const double len = a.loopLengthBeats();
    double p = std::fmod(hostBeat, len);
    return p < 0 ? p + len : p;
}

}  // namespace keimling
