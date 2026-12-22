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
    // The style genes are neutral around 0.5: there the engine plays plainly.
    PadRhythm = 16,     // off-beat / pulses / held / half notes / Charleston / 3-3-2
    Strum = 17,         // 0.5 = together, lower = low to high, higher = high to low
    BassStyle = 18,     // off-beat / octaves / plain (BassActivity) / walking / 3-3-2
    ArpOctaves = 19,    // low / one octave / two octaves
    ArpGate = 20,       // short .. overlapping
    ArpPattern = 21,    // 5-of-8 / every step / 3-3-2
    Cadence = 22,       // last chord: IV / free / V
    BassOctave = 23,    // lower / normal / higher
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

// A chord the user chose or locked. Kept as scale degree + type, so it follows
// the key. `half` is the second half of a bar (used with 2 chords per bar).
struct FixedChord {
    int bar = 0;
    int half = 0;
    int degree = 0;                // 0..6
    int typeIndex = 0;             // index into chordTypes()
};

// Ready-made progressions as scale degrees (0 = I). Index 0 = free, from the genes.
struct Progression {
    const char* id;                // stable key for files
    const char* name;              // display name (UTF-8)
    std::vector<int> degrees;      // one per chord slot, repeated over the loop
};

inline const std::vector<Progression>& progressions() {
    static const std::vector<Progression> p = {
        {"dna", "Frei (aus der DNA)", {}},
        {"pop", "Pop: I V vi IV", {0, 4, 5, 3}},
        {"popminor", "Pop dunkel: vi IV I V", {5, 3, 0, 4}},
        {"doowop", "Fünfziger: I vi IV V", {0, 5, 3, 4}},
        {"jazz", "Jazz: ii V I vi", {1, 4, 0, 5}},
        {"jazzlong", "Jazz lang: iii vi ii V", {2, 5, 1, 4}},
        {"cadence", "Kadenz: I IV V I", {0, 3, 4, 0}},
        {"andalusian", "Andalusisch: i VII VI v", {0, 6, 5, 4}},
        {"epic", "Episch: i VI III VII", {0, 5, 2, 6}},
        {"canon", "Kanon: I V vi iii IV I IV V", {0, 4, 5, 2, 3, 0, 3, 4}},
        {"twochord", "Zwei Akkorde: I IV", {0, 3}},
        {"trance", "Trance: vi V IV V", {5, 4, 3, 4}},
        {"blues", "Blues, 12 Takte", {0, 0, 0, 0, 3, 3, 0, 0, 4, 3, 0, 4}},
        {"future", "Future: IV V iii vi", {3, 4, 2, 5}},
        {"onechord", "Ein Akkord", {0}},
        {"darkstep", "Dunkel: i i VI VII", {0, 0, 5, 6}},
        {"minorlift", "Moll steigend: i iv VI v", {0, 3, 5, 4}},
    };
    return p;
}

inline int progressionIndex(const std::string& id) {
    const auto& p = progressions();
    for (size_t i = 0; i < p.size(); ++i) if (id == p[i].id) return int(i);
    return 0;
}

struct ArrangerSettings {
    int bars = 8;           // bar selector 1..128 (clamped)
    int beatsPerBar = 4;    // [ANNAHME] 4/4
    uint64_t seed = 0;      // "Randomise" button: new seed -> new arrangement
    PlayabilityRules rules = {};
    int progression = 0;               // index into progressions()
    std::vector<FixedChord> fixed;     // chords that stay whatever the seed says
    // true: the chords depend only on the seed and the harmony genes, so a gene
    // like Velocity or BassActivity never re-rolls them, and changing one chord
    // leaves the others alone. false: any gene change re-rolls everything.
    bool stable = false;
};

namespace detail {

inline uint64_t mix(uint64_t a, uint64_t b) { return Rng(a ^ (b * 0xD6E8FEB86659FD93ull)).next(); }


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

        Rng rng(s.stable ? mix(s.seed, 0x5EED) : hashGenome(g, s.seed));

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
        const auto& prog = progressions()[size_t(std::clamp(s.progression, 0, int(progressions().size()) - 1))].degrees;
        if (!prog.empty())
            for (size_t i = 0; i < degrees.size(); ++i) degrees[i] = prog[i % prog.size()];
        const int cadence = geneIndex(g[gene::Cadence], 3);
        if (cadence != 1 && totalSlots > 1) degrees.back() = cadence == 0 ? 3 : 4;

        // Chosen chords: any type the hand can play, also above the complexity gene.
        std::vector<const FixedChord*> fixed(size_t(totalSlots), nullptr);
        for (const auto& f : s.fixed) {
            if (f.bar < 0 || f.bar >= a.bars || f.half < 0 || f.half >= chordsPerBar) continue;
            if (f.degree < 0 || f.degree > 6 || f.typeIndex < 0 || f.typeIndex >= int(chordTypes().size())) continue;
            fixed[size_t(f.bar * chordsPerBar + f.half)] = &f;
            degrees[size_t(f.bar * chordsPerBar + f.half)] = f.degree;
        }
        const ChordGenerator freeGen(a.keyPc, a.scale, s.rules);

        // 2) Pick chord type per slot and voice it smoothly; the loop wraps,
        //    so the last chord is also checked against the first.
        std::vector<int> prev;
        const double slotLen = double(a.beatsPerBar) / chordsPerBar;
        std::vector<std::vector<int>> typeCache(7);
        for (const auto& c : pool) typeCache[size_t(c.degree)].push_back(c.typeIndex);

        for (int i = 0; i < totalSlots; ++i) {
            const int deg = degrees[size_t(i)];
            const int root = (a.keyPc + scaleSteps(a.scale)[size_t(deg)]) % 12;
            Chord chosen;
            bool found = false;
            if (const auto* f = fixed[size_t(i)];
                f && chordFitsKey(root, chordTypes()[size_t(f->typeIndex)], a.keyPc, a.scale)) {
                auto v = freeGen.voice(root, f->typeIndex, prev, centre);
                if (v.empty()) v = freeGen.voice(root, f->typeIndex, {}, centre);
                if (!v.empty()) {
                    chosen.rootPc = root;
                    chosen.typeIndex = f->typeIndex;
                    chosen.degree = deg;
                    chosen.notes = v;
                    found = true;
                }
            }
            // Try types for this degree in random order until one voices playably.
            auto types = typeCache[size_t(deg)];
            Rng slotRng(mix(s.seed, 0x1000u + uint64_t(i)));
            Rng& typeRng = s.stable ? slotRng : rng;
            shuffleWeighted(typeRng, types, g[gene::Complexity], s.stable ? 0.6 : 0.0);
            for (int ti : types) {
                if (found) break;
                auto v = gen.voice(root, ti, prev, centre);
                if (v.empty()) continue;
                chosen.rootPc = root;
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
                const auto& c = pool[size_t(typeRng.range(0, int(pool.size()) - 1))];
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
        orchestrate(a, g, rng, s);
        return a;
    }

    // Every chord that is playable in this key, for a chooser.
    static std::vector<Chord> choices(const Genome& g, const PlayabilityRules& rules = {}) {
        using namespace detail;
        return ChordGenerator(geneIndex(g[gene::Key], 12), ScaleType(geneIndex(g[gene::Scale], int(ScaleType::Count))), rules)
            .playableChords();
    }

    // How well a degree fits between its neighbours (higher = smoother function).
    static double fit(int before, int degree, int after, double tension) {
        return detail::degreeWeight(before, degree, tension) * detail::degreeWeight(degree, after, tension);
    }

    // One-finger chords: a playable voicing for each of the 12 keys. Keys of the
    // scale give the plain chord on that note, the keys between give a richer
    // chord on the scale note below. Voiced for the octave from C4 (60).
    static std::array<Chord, 12> keyboardChords(const Genome& g, const PlayabilityRules& rules = {}) {
        using namespace detail;
        const int key = geneIndex(g[gene::Key], 12);
        const auto scale = ScaleType(geneIndex(g[gene::Scale], int(ScaleType::Count)));
        const ChordGenerator gen(key, scale, rules);
        const double want = g[gene::Complexity];
        std::array<Chord, 12> out;
        std::vector<int> prev;
        for (int k = 0; k < 12; ++k) {  // upwards from the key note, for smooth voicings
            const int pc = (key + k) % 12;
            const auto& steps = scaleSteps(scale);
            int deg = 0;
            for (int d = 0; d < 7; ++d) if (steps[size_t(d)] <= k) deg = d;
            const bool inScale = steps[size_t(deg)] == k;
            const double target = inScale ? std::min(want, 0.67) : 1.0;
            const Chord* best = nullptr;
            double bestScore = 1e9;
            for (const auto& c : gen.playableChords()) {
                if (c.degree != deg) continue;
                const double score = std::abs(chordTypes()[size_t(c.typeIndex)].complexity / 3.0 - target);
                if (score < bestScore - 1e-9) { bestScore = score; best = &c; }
            }
            if (!best) continue;
            out[size_t(pc)] = *best;
            auto v = gen.voice(best->rootPc, best->typeIndex, prev, 64);
            if (v.empty()) v = gen.voice(best->rootPc, best->typeIndex, {}, 64);
            out[size_t(pc)].notes = v;
            prev = v;
        }
        return out;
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

    // colourPenalty holds back sus and sixth chords, so they stay a colour.
    static void shuffleWeighted(Rng& rng, std::vector<int>& types, float complexityGene, double colourPenalty) {
        // Fisher-Yates, then stable-sort so richer chords come first when the
        // complexity gene is high, simpler ones when it is low.
        for (size_t i = types.size(); i > 1; --i) std::swap(types[i - 1], types[size_t(rng.range(0, int(i) - 1))]);
        std::vector<std::pair<double, int>> keyed;
        for (int t : types) {
            double c = chordTypes()[size_t(t)].complexity / 3.0;
            double score = -std::abs(c - complexityGene) + rng.uniform() * 0.35;
            if (chordTypes()[size_t(t)].complexity == 1) score -= colourPenalty;
            keyed.push_back({score, t});
        }
        std::stable_sort(keyed.begin(), keyed.end(), [](auto& x, auto& y) { return x.first > y.first; });
        for (size_t i = 0; i < types.size(); ++i) types[i] = keyed[i].second;
    }

    static bool inScale(int note, int keyPc, ScaleType sc) {
        const int rel = (((note - keyPc) % 12) + 12) % 12;
        const auto& steps = scaleSteps(sc);
        return std::find(steps.begin(), steps.end(), rel) != steps.end();
    }
    // Interval of the chord's third (or its replacement) and fifth above the root.
    static int chordThird(const Chord& c) { return chordTypes()[size_t(c.typeIndex)].intervals[1]; }
    static int chordFifth(const Chord& c) { return chordTypes()[size_t(c.typeIndex)].intervals[2]; }

    static void orchestrate(Arrangement& a, const Genome& g, Rng& shared, const ArrangerSettings& s) {
        using namespace detail;
        const double baseVel = 60 + g[gene::Velocity] * 50;  // 60..110
        const double jitter = g[gene::Humanise] * 12;
        const double curveAmt = g[gene::EnergyCurve];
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
        const int arpOctaves = geneIndex(g[gene::ArpOctaves], 3);
        const int arpPattern = geneIndex(g[gene::ArpPattern], 3);
        const double arpGate = 0.9 * std::exp2((double(g[gene::ArpGate]) - 0.5) * 2.6);
        const int bassMode = geneIndex(g[gene::BassActivity], 3);
        const int bassStyle = geneIndex(g[gene::BassStyle], 5);
        const int bassShift = 12 * (geneIndex(g[gene::BassOctave], 3) - 1);
        const int padRhythm = geneIndex(g[gene::PadRhythm], 7);
        double strum = (double(g[gene::Strum]) - 0.5) * 2.0;  // beats between lowest and highest note: 1/4 at most
        if (std::abs(strum) < 0.08) strum = 0.0;

        for (size_t si = 0; si < a.chords.size(); ++si) {
            const auto& slot = a.chords[si];
            const double e = energyAt(slot.bar);
            const auto& notes = slot.chord.notes;
            if (notes.empty()) continue;
            Rng own[3] = {Rng(mix(s.seed, 0x20000u + si)), Rng(mix(s.seed, 0x30000u + si)), Rng(mix(s.seed, 0x40000u + si))};
            auto rngFor = [&](Part p) -> Rng& { return s.stable ? own[size_t(p)] : shared; };
            auto add = [&](Part part, int pitch, double at, double len, double scale) {
                const double v = baseVel * scale * (0.75 + 0.25 * e) + (rngFor(part).uniform() * 2 - 1) * jitter;
                a.notes.push_back({pitch, slot.startBeat + at, len, std::clamp(int(std::lround(v)), 1, 127), part});
            };
            const double L = slot.lengthBeats;

            // Bass: root in octave 2 (always plays, it anchors the loop).
            int bass = 36 + (slot.chord.rootPc % 12);
            if (bass > 47) bass -= 12;
            bass += bassShift;
            const int fifthUp = chordFifth(slot.chord);
            const int fifth = bass + (bassStyle == 2 ? 7 : fifthUp);
            const int hits = int(L);
            switch (bassStyle) {
                case 0:  // off-beat 8ths; the root on the one keeps the ground
                    add(Part::Bass, bass, 0.0, 0.4, 1.0);
                    for (int b = 0; b < hits; ++b) add(Part::Bass, bass, b + 0.5, 0.4, 0.9);
                    break;
                case 1:  // octaves in 8ths
                    for (int b = 0; b < hits * 2; ++b)
                        add(Part::Bass, bass + (b % 2 ? 12 : 0), b * 0.5, 0.42, b % 2 ? 0.8 : 1.0);
                    break;
                case 3: {  // walking: chord tones, the last step leads into the next root
                    const auto& next = a.chords[(si + 1) % a.chords.size()].chord;
                    int nextRoot = 36 + next.rootPc % 12 + bassShift;
                    const int third = bass + chordThird(slot.chord);
                    const int line[4] = {bass, third, fifth, third};
                    for (int b = 0; b < hits; ++b) {
                        int p = line[b % 4];
                        if (b == hits - 1 && hits > 1) {
                            // Scale note next to the coming root, from the side we are on.
                            const int dir = nextRoot > bass ? -1 : 1;
                            p = nextRoot + dir;
                            while (!inScale(p, a.keyPc, a.scale)) p += dir;
                        }
                        add(Part::Bass, p, b, 0.92, b == 0 ? 1.0 : 0.85);
                    }
                    break;
                }
                case 4:  // 3-3-2 in 8ths
                    for (double base = 0.0; base + 1e-9 < L; base += 4.0)
                        for (double h : {0.0, 1.5, 3.0})
                            if (base + h < L)
                                add(Part::Bass, h == 3.0 ? fifth : bass, base + h, h == 3.0 ? 0.9 : 1.4, h == 0.0 ? 1.0 : 0.88);
                    break;
                default:
                    if (bassMode == 0) {
                        add(Part::Bass, bass, 0.0, L * 0.95, 1.0);
                    } else {
                        for (int b = 0; b < hits; ++b)
                            add(Part::Bass, (bassMode == 2 && b % 2 == 1) ? fifth : bass, b, 0.9, b == 0 ? 1.0 : 0.85);
                    }
            }

            // Pad: the voicing in the chosen rhythm; presence scales with gene and energy.
            if (rngFor(Part::Pad).chance(std::clamp(g[gene::PadPresence] * 0.6 + e * 0.5, 0.0, 1.0))) {
                auto hit = [&](double at, double len, double scale) {
                    const int n = int(notes.size());
                    for (int k = 0; k < n; ++k) {
                        const int order = strum >= 0.0 ? n - 1 - k : k;  // > 0: high to low
                        const double late = std::abs(strum) * 0.25 * order / std::max(1, n - 1);
                        add(Part::Pad, notes[size_t(k)], at + late, std::max(0.05, len - late), scale);
                    }
                };
                switch (padRhythm) {
                    case 0: for (double t = 0.5; t < L; t += 1.0) hit(t, 0.4, 0.7); break;                       // off-beats
                    case 1: for (double t = 0.0; t < L; t += 1.0) hit(t, 0.8, t == 0.0 ? 0.74 : 0.62); break;    // quarters
                    case 2: for (double t = 0.0; t < L; t += 0.5) hit(t, 0.35, std::fmod(t, 1.0) == 0.0 ? 0.7 : 0.55); break;
                    case 4: for (double t = 0.0; t < L; t += 2.0) hit(t, std::min(1.9, L - t), 0.7); break;      // halves
                    case 5:                                                                                      // Charleston
                        for (double t = 0.0; t < L; t += 4.0) {
                            hit(t, 1.3, 0.74);
                            if (t + 1.5 < L) hit(t + 1.5, std::min(2.3, L - t - 1.5), 0.66);
                        }
                        break;
                    case 6:                                                                                      // 3-3-2
                        for (double t = 0.0; t < L; t += 4.0)
                            for (double h : {0.0, 1.5, 3.0})
                                if (t + h < L) hit(t + h, h == 3.0 ? 0.9 : 1.35, h == 0.0 ? 0.74 : 0.64);
                        break;
                    default: hit(0.0, L, 0.7);                                                                   // held
                }
            }

            // Arp: chord tones one octave up, only when energy allows.
            Rng& arpRng = rngFor(Part::Arp);
            if (arpRng.chance(std::clamp(g[gene::ArpPresence] * e, 0.0, 1.0))) {
                std::vector<int> seq;
                const int up = arpOctaves == 0 ? 0 : 12;
                for (int n : notes) seq.push_back(n + up <= 108 ? n + up : n);
                if (arpOctaves == 2)
                    for (size_t k = 0, n = seq.size(); k < n; ++k) if (seq[k] + 12 <= 108) seq.push_back(seq[k] + 12);
                if (arpDir == 1) std::reverse(seq.begin(), seq.end());
                if (arpDir == 2 && seq.size() > 2)
                    for (size_t i = seq.size() - 2; i > 0; --i) seq.push_back(seq[i]);
                const int steps = int(L * arpPerBeat);
                const double len = 1.0 / arpPerBeat;
                static const bool fiveOfEight[8] = {true, false, true, true, false, true, true, false};
                static const bool threeThreeTwo[8] = {true, false, false, true, false, false, true, false};
                size_t played = 0;
                for (int k = 0; k < steps; ++k) {
                    if (arpPattern == 0 && !fiveOfEight[k % 8]) continue;
                    if (arpPattern == 2 && !threeThreeTwo[k % 8]) continue;
                    const int p = arpDir == 3 ? seq[size_t(arpRng.range(0, int(seq.size()) - 1))] : seq[played % seq.size()];
                    ++played;
                    add(Part::Arp, p, k * len, len * arpGate, k % arpPerBeat == 0 ? 0.8 : 0.65);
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
