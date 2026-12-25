// Keimling arranger: turns one strain (24 genes) into a looped, orchestrated,
// randomised chord arrangement of 1..128 bars, using only playable chords.
#pragma once

#include "Bridge.h"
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

// The number is fixed: part + 1 is the MIDI channel. 3 is the live sound, 4 to 10 are the
// branches of a song (plugin). Harmony and later are written by Voices.h, not by the arranger.
enum class Part : uint8_t { Bass = 0, Pad = 1, Arp = 2, Harmony = 11, Melody = 12, Arp2 = 13, Kick = 14 };
constexpr int kNumParts = 15;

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
// the key. `pos` is the place inside the bar in sixteenths, 8 = the second half.
struct FixedChord {
    int bar = 0;
    int pos = 0;
    int degree = 0;                // 0..6
    int typeIndex = 0;             // index into chordTypes()
};

// Ready-made progressions as scale degrees (0 = I). Index 0 = free, from the genes.
enum class Mood : uint8_t { Any, Major, Minor, Dorian, Phrygian, Lydian };

struct Progression {
    const char* id;                // stable key for files
    const char* name;              // display name (UTF-8)
    std::vector<int> degrees;      // one per chord slot, repeated over the loop
    const char* group;             // heading in the list (UTF-8)
    Mood mood = Mood::Any;         // the scale the numerals are meant in
};

inline const std::vector<Progression>& progressions() {
    static const char* const classic = "Pop, Jazz und Klassiker";
    static const char* const house = "House und Deep House";
    static const char* const techno = "Techno und Minimal";
    static const char* const trance = "Trance und Progressive";
    static const char* const future = "Future Bass und Melodic";
    static const char* const bass = "Drum and Bass, Dubstep";
    static const char* const synth = "Synthwave und Ambient";
    static const std::vector<Progression> p = {
        {"dna", "Frei (aus der DNA)", {}, ""},
        {"pop", "Pop: I V vi IV", {0, 4, 5, 3}, classic, Mood::Major},
        {"popminor", "Pop dunkel: vi IV I V", {5, 3, 0, 4}, classic, Mood::Major},
        {"doowop", "Fünfziger: I vi IV V", {0, 5, 3, 4}, classic, Mood::Major},
        {"jazz", "Jazz: ii V I vi", {1, 4, 0, 5}, classic, Mood::Major},
        {"jazzlong", "Jazz lang: iii vi ii V", {2, 5, 1, 4}, classic, Mood::Major},
        {"cadence", "Kadenz: I IV V I", {0, 3, 4, 0}, classic},
        {"andalusian", "Andalusisch: i VII VI v", {0, 6, 5, 4}, classic, Mood::Minor},
        {"epic", "Episch: i VI III VII", {0, 5, 2, 6}, classic, Mood::Minor},
        {"canon", "Kanon: I V vi iii IV I IV V", {0, 4, 5, 2, 3, 0, 3, 4}, classic, Mood::Major},
        {"twochord", "Zwei Akkorde: I IV", {0, 3}, classic},
        {"trance", "Trance: vi V IV V", {5, 4, 3, 4}, trance, Mood::Major},
        {"blues", "Blues, 12 Takte", {0, 0, 0, 0, 3, 3, 0, 0, 4, 3, 0, 4}, classic},
        {"future", "Future: IV V iii vi", {3, 4, 2, 5}, future, Mood::Major},
        {"onechord", "Ein Akkord", {0}, techno},
        {"darkstep", "Dunkel: i i VI VII", {0, 0, 5, 6}, bass, Mood::Minor},
        {"minorlift", "Moll steigend: i iv VI v", {0, 3, 5, 4}, trance, Mood::Minor},
        {"house", "House: i iv VII III", {0, 3, 6, 2}, house, Mood::Minor},
        {"housewave", "House Welle: i VII VI VII", {0, 6, 5, 6}, house, Mood::Minor},
        {"deepdorian", "Deep: i IV i VII", {0, 3, 0, 6}, house, Mood::Dorian},
        {"deepfall", "Deep fallend: iv VII i i", {3, 6, 0, 0}, house, Mood::Minor},
        {"soulhouse", "Soulful: IV iii vi vi", {3, 2, 5, 5}, house, Mood::Major},
        {"peaktime", "Peak Time: i i i VII", {0, 0, 0, 6}, techno, Mood::Minor},
        {"phrygian", "Phrygisch: i II", {0, 1}, techno, Mood::Phrygian},
        {"hypnotic", "Hypnotisch: i i iv i", {0, 0, 3, 0}, techno, Mood::Minor},
        {"warehouse", "Warehouse: i VI i v", {0, 5, 0, 4}, techno, Mood::Minor},
        {"uplifting", "Uplifting: i VI III VII i VI iv v", {0, 5, 2, 6, 0, 5, 3, 4}, trance, Mood::Minor},
        {"riser", "Aufstieg: VI VII i i", {5, 6, 0, 0}, trance, Mood::Minor},
        {"sunrise", "Sonnenaufgang: VI VII i III", {5, 6, 0, 2}, trance, Mood::Minor},
        {"progressive", "Progressive: i III VII iv", {0, 2, 6, 3}, trance, Mood::Minor},
        {"futurefall", "Future fallend: IV V vi iii", {3, 4, 5, 2}, future, Mood::Major},
        {"melodic", "Melodic: IV iii vi I", {3, 2, 5, 0}, future, Mood::Major},
        {"festival", "Festival: IV I V vi", {3, 0, 4, 5}, future, Mood::Major},
        {"longing", "Sehnsucht: ii IV vi V", {1, 3, 5, 4}, future, Mood::Major},
        {"dnb", "Drum and Bass: i VI iv v", {0, 5, 3, 4}, bass, Mood::Minor},
        {"dubstep", "Dubstep: i i VI v", {0, 0, 5, 4}, bass, Mood::Minor},
        {"liquid", "Liquid: VI III VII i", {5, 2, 6, 0}, bass, Mood::Minor},
        {"synthwave", "Synthwave: vi IV V I", {5, 3, 4, 0}, synth, Mood::Major},
        {"nightdrive", "Nachtfahrt: i III VI VII", {0, 2, 5, 6}, synth, Mood::Minor},
        {"ambient", "Ambient: I iii IV IV", {0, 2, 3, 3}, synth, Mood::Major},
        {"floating", "Schwebend: I II", {0, 1}, synth, Mood::Lydian},
    };
    return p;
}

// The scale to use with a progression. A scale that fits its mood stays, so a
// minor progression does not end on a diminished chord just because the seed is in major.
inline ScaleType scaleFor(const Progression& p, ScaleType now) {
    const bool minorThird = scaleSteps(now)[2] == 3;
    switch (p.mood) {
        case Mood::Major: return minorThird ? ScaleType::Major : now;
        case Mood::Minor: return minorThird && now != ScaleType::HarmonicMinor ? now : ScaleType::NaturalMinor;
        case Mood::Dorian: return ScaleType::Dorian;
        case Mood::Phrygian: return ScaleType::Phrygian;
        case Mood::Lydian: return ScaleType::Lydian;
        case Mood::Any: break;
    }
    return now;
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
    // true: the loop is planned in phrases of four bars (statement, answer, contrast,
    // way back) and the seed also varies the progression, the grooves and the fills.
    bool phrased = false;
    // 0..1: how full it is. 1 = bass, pad and arpeggio in every bar. Below 0 the
    // presence genes roll the dice for each bar, as seeds of version 1 expect.
    double density = -1.0;
    // A written progression from bar 0 on, repeated over the loop. Every bar has a chord
    // on the one and may have more behind it.
    // Comes before `progression`; chosen chords (`fixed`) still win.
    std::vector<FixedChord> composed;
    // Chord changes inside the bar (phrased only), see Bridge.h: the note value they fall
    // on (0 = none, 2, 4, 8, 16), how many (0..1) and their own dice, so that the changes
    // can be thrown again while the chords on the one stay.
    int turns = 0;
    double turnAmount = 0.5;
    uint64_t turnSeed = 0;
};

namespace detail {

inline uint64_t mix(uint64_t a, uint64_t b) { return Rng(a ^ (b * 0xD6E8FEB86659FD93ull)).next(); }


inline int geneIndex(float g, int count) {
    int i = int(std::clamp(g, 0.0f, 1.0f) * float(count));
    return std::min(i, count - 1);
}

// Functional-harmony transitions between scale degrees (0 = I ... 6 = vii).
// weights[from][to]
// Minor keys get their own table: there VI and VII pull towards i, not V.
inline double degreeWeight(int from, int to, double tension, bool minor = false) {
    static const double m[7][7] = {
        // i    ii   III  iv   v    VI   VII
        {0.2, 0.2, 1.0, 1.3, 0.9, 1.5, 1.4},  // i
        {0.6, 0.1, 0.2, 0.2, 1.4, 0.2, 0.4},  // ii
        {0.5, 0.2, 0.1, 0.9, 0.4, 1.4, 1.3},  // III
        {1.2, 0.2, 0.4, 0.1, 1.1, 0.5, 1.3},  // iv
        {1.7, 0.1, 0.3, 0.6, 0.1, 1.1, 0.3},  // v
        {0.8, 0.2, 1.2, 1.0, 0.8, 0.1, 1.6},  // VI
        {1.6, 0.1, 1.3, 0.4, 0.5, 1.0, 0.1},  // VII
    };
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
    double x = minor ? m[from][to] : w[from][to];
    // Tension pushes towards V and vii, away from I.
    if (to == 4 || to == 6) x *= 0.6 + tension * 1.2;
    if (to == 0) x *= 1.4 - tension * 0.8;
    return x;
}

// Diminished and augmented degrees make poor substitutes.
inline bool plainDegree(ScaleType sc, int d) {
    const auto& st = scaleSteps(sc);
    const int fifth = (st[size_t((d + 4) % 7)] - st[size_t(d)] + 12) % 12;
    return fifth == 7;
}

// One place for a chord in the loop.
struct Place {
    int bar = 0, pos = 0;     // pos in sixteenths
    double start = 0.0, length = 4.0;
    int degree = 0;
    int type = -1;            // written chord type, -1 = the dice decide
    int colour = 0;           // same number = same dice for the chord type
    int phrase = 0;           // counts phrases from 0
    bool contrast = false;    // the phrase that answers with something else
    bool last = false;        // ends its phrase
    bool moving = false;      // its bar has changes inside: the groove runs on, the notes follow
};

// How one phrase plays its patterns. The default changes nothing.
struct Groove {
    int arpTurn = 0, arpStart = 0;
    bool arpHigh = false;
    int pad = 0, bass = 0;
    bool fill = false;
};

inline Groove grooveFor(uint64_t seed, const Place& p) {
    Rng r(mix(seed, p.contrast ? 0x7001u : 0x7000u));
    Groove g;
    g.arpTurn = r.range(0, 2);
    g.arpStart = r.range(0, 3);
    g.arpHigh = p.contrast && r.chance(0.5);
    g.pad = r.range(0, 3);
    g.bass = r.range(0, 3);
    g.fill = p.last;
    return g;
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
        const int chordsPerBar = ((!s.phrased || s.composed.empty()) && g[gene::HarmonicRhythm] > 0.7f && a.beatsPerBar % 2 == 0) ? 2 : 1;
        const double repetition = g[gene::Repetition];
        const int totalSlots = a.bars * chordsPerBar;

        std::vector<Place> places;
        if (s.phrased) {
            places = plan(a, s, chordsPerBar, tension, repetition, geneIndex(g[gene::Cadence], 3), pool);
        } else {
        // 1) Progression of scale degrees, phrase-based with repeats.
        std::vector<int> degrees = makeDegrees(rng, totalSlots, tension, repetition, pool);
        const auto& prog = progressions()[size_t(std::clamp(s.progression, 0, int(progressions().size()) - 1))].degrees;
        if (!prog.empty())
            for (size_t i = 0; i < degrees.size(); ++i) degrees[i] = prog[i % prog.size()];
        const int cadence = geneIndex(g[gene::Cadence], 3);
        if (cadence != 1 && totalSlots > 1) degrees.back() = cadence == 0 ? 3 : 4;
        const double length = double(a.beatsPerBar) / chordsPerBar;
        for (int i = 0; i < totalSlots; ++i) {
            Place p;
            p.bar = i / chordsPerBar;
            p.pos = i % chordsPerBar * a.beatsPerBar * 2;
            p.start = i * length;
            p.length = length;
            p.degree = degrees[size_t(i)];
            p.colour = i;
            places.push_back(p);
        }
        }
        const int count = int(places.size());

        // Chosen chords: any type the hand can play, also above the complexity gene.
        std::vector<const FixedChord*> fixed(places.size(), nullptr);
        for (const auto& f : s.fixed) {
            if (f.degree < 0 || f.degree > 6 || f.typeIndex < 0 || f.typeIndex >= int(chordTypes().size())) continue;
            for (size_t i = 0; i < places.size(); ++i)
                if (places[i].bar == f.bar && places[i].pos == f.pos) {
                    fixed[i] = &f;
                    places[i].degree = f.degree;
                }
        }
        const ChordGenerator freeGen(a.keyPc, a.scale, s.rules);

        // 2) Pick chord type per slot and voice it smoothly; the loop wraps,
        //    so the last chord is also checked against the first.
        std::vector<int> prev;
        std::vector<std::vector<int>> typeCache(7);
        for (const auto& c : pool) typeCache[size_t(c.degree)].push_back(c.typeIndex);

        for (int i = 0; i < count; ++i) {
            const Place& place = places[size_t(i)];
            const int deg = place.degree;
            const int root = (a.keyPc + scaleSteps(a.scale)[size_t(deg)]) % 12;
            Chord chosen;
            bool found = false;
            const int wanted = fixed[size_t(i)] ? fixed[size_t(i)]->typeIndex : place.type;
            if (wanted >= 0 && wanted < int(chordTypes().size()) &&
                chordFitsKey(root, chordTypes()[size_t(wanted)], a.keyPc, a.scale)) {
                auto v = freeGen.voice(root, wanted, prev, centre);
                if (v.empty()) v = freeGen.voice(root, wanted, {}, centre);
                if (!v.empty()) {
                    chosen.rootPc = root;
                    chosen.typeIndex = wanted;
                    chosen.degree = deg;
                    chosen.notes = v;
                    found = true;
                }
            }
            // Try types for this degree in random order until one voices playably.
            auto types = typeCache[size_t(deg)];
            Rng slotRng(mix(s.seed, 0x1000u + uint64_t(place.colour)));
            Rng& typeRng = s.stable ? slotRng : rng;
            shuffleWeighted(typeRng, types, g[gene::Complexity], s.stable ? 0.6 : 0.0);
            if (place.moving && place.length <= 1.0)  // in passing a plain chord is clearer
                std::stable_partition(types.begin(), types.end(), [&](int t) {
                    const int c = chordTypes()[size_t(t)].complexity;
                    return c == 0 || (c == 2 && place.length > 0.5);
                });
            if (s.phrased && place.pos == 0 && place.bar % 4 == 0)  // a phrase opens with a clear major or minor chord
                std::stable_partition(types.begin(), types.end(), [](int t) {
                    const auto& iv = chordTypes()[size_t(t)].intervals;
                    return iv[1] == 3 || iv[1] == 4;
                });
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
            slot.bar = place.bar;
            slot.startBeat = place.start;
            slot.lengthBeats = place.length;
            slot.chord = chosen;
            a.chords.push_back(slot);
        }

        if (s.phrased) closeLoop(a, freeGen, centre);

        // 3) Orchestrate the three layers.
        orchestrate(a, g, rng, s, places);
        return a;
    }

    // Every chord that is playable in this key, for a chooser.
    static std::vector<Chord> choices(const Genome& g, const PlayabilityRules& rules = {}) {
        using namespace detail;
        return ChordGenerator(geneIndex(g[gene::Key], 12), ScaleType(geneIndex(g[gene::Scale], int(ScaleType::Count))), rules)
            .playableChords();
    }

    // How well a degree fits between its neighbours (higher = smoother function).
    static double fit(int before, int degree, int after, double tension, bool minor = false) {
        return detail::degreeWeight(before, degree, tension, minor) * detail::degreeWeight(degree, after, tension, minor);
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
    // The chord places of the whole loop, phrase by phrase. The first phrase states
    // the progression, the second answers it, the third moves away, the fourth leads back.
    static std::vector<detail::Place> plan(const Arrangement& a, const ArrangerSettings& s, int chordsPerBar, double tension,
                                           double repetition, int cadence, const std::vector<Chord>& pool) {
        using namespace detail;
        const int slots = a.bars * chordsPerBar;
        const int phraseLen = 4 * chordsPerBar;
        const auto& prog = progressions()[size_t(std::clamp(s.progression, 0, int(progressions().size()) - 1))].degrees;
        const bool drone = !prog.empty() && std::all_of(prog.begin(), prog.end(), [&](int d) { return d == prog[0]; });

        std::array<bool, 7> usable{};
        for (const auto& c : pool) usable[size_t(c.degree)] = true;
        for (int d = 0; d < 7; ++d) usable[size_t(d)] = usable[size_t(d)] && plainDegree(a.scale, d);

        std::vector<Chord> sound;  // without diminished chords, they only fit in passing
        for (const auto& c : pool) if (usable[size_t(c.degree)]) sound.push_back(c);
        if (sound.empty()) sound = pool;
        const bool minor = scaleSteps(a.scale)[2] == 3;

        Rng rng(mix(s.seed, 0x5EED));
        std::vector<int> own, other;  // free: a statement and a contrast from the harmony rules
        if (prog.empty()) {
            own = makeDegrees(rng, phraseLen, tension, repetition, sound, minor);
            other = makeDegrees(rng, phraseLen, tension, repetition, sound, minor);
            std::rotate(other.begin(), other.begin() + 1, other.end());
        }

        // A chord with the same function: a third above or below shares two notes.
        auto substitute = [&](std::vector<Place>& p, size_t i) {
            const int from = p[i].degree;
            const int before = i > 0 ? p[i - 1].degree : from, after = p[(i + 1) % p.size()].degree;
            std::vector<double> w(7, 0.0);
            for (int step : {2, 5}) {
                const int d = (from + step) % 7;
                if (usable[size_t(d)] && d != before && d != after)
                    w[size_t(d)] = degreeWeight(before, d, tension, minor) * degreeWeight(d, after, tension, minor);
            }
            const int d = rng.weighted(w);
            if (d >= 0) p[i].degree = d;
        };

        std::vector<Place> p;
        for (int i = 0; i < slots; ++i) {
            Place x;
            x.bar = i / chordsPerBar;
            x.pos = i % chordsPerBar * a.beatsPerBar * 2;
            x.length = double(a.beatsPerBar) / chordsPerBar;
            x.start = i * x.length;
            x.phrase = i / phraseLen;
            const int role = x.phrase % 4;
            x.contrast = role == 2 && repetition < 0.85;
            x.last = i % phraseLen >= phraseLen - chordsPerBar || i >= slots - chordsPerBar;
            const auto& src = x.contrast ? other : own;
            x.degree = prog.empty() ? src[size_t(i % phraseLen)] : prog[size_t(i) % prog.size()];
            // Repeated phrases keep their chord colours, a contrast gets its own.
            x.colour = i % phraseLen + (x.contrast ? 100 * (1 + x.phrase / 4) : 0);
            p.push_back(x);
        }

        const bool written = !s.composed.empty();
        const int writtenBars = written ? s.composed.back().bar + 1 : 0;
        const bool writtenTurns = std::any_of(s.composed.begin(), s.composed.end(), [](const FixedChord& c) { return c.pos > 0; });
        if (written) {
            for (auto& x : p)
                for (const auto& c : s.composed)
                    if (c.pos == 0 && c.bar == x.bar % writtenBars) {
                        x.degree = std::clamp(c.degree, 0, 6);
                        x.type = c.typeIndex;
                    }
        } else if (!drone) {
            for (int start = 0; start < slots; start += phraseLen) {
                const int end = std::min(slots, start + phraseLen), n = end - start;
                if (n < 2) break;
                const int role = (start / phraseLen) % 4;
                auto place = [&](int from) { return size_t(start + rng.range(std::min(from, n - 1), n - 1)); };
                if (role == 0 && rng.chance(slots <= phraseLen ? 0.75 : 0.35)) substitute(p, place(1));
                if (role == 1) substitute(p, place(n / 2));
                if (role == 2 && !prog.empty()) { substitute(p, place(0)); substitute(p, place(1)); }
                if (role == 3 && rng.chance(1.0 - repetition * 0.5)) substitute(p, place(1));
            }
            // The end of a longer loop leads back to its first chord.
            if (slots > phraseLen) {
                std::vector<double> w(7, 0.0);
                const int before = p[size_t(slots) - 2].degree;
                for (int d : {3, 4, 6})
                    if (usable[size_t(d)] && d != p[0].degree)
                        w[size_t(d)] = degreeWeight(before, d, tension, minor) * degreeWeight(d, p[0].degree, tension, minor);
                if (const int d = rng.weighted(w); d >= 0) p.back().degree = d;
            }
        }
        if (!written && cadence != 1 && slots > 1) p.back().degree = cadence == 0 ? 3 : 4;

        // A passing chord in the second half of a bar that ends a phrase. The dice do
        // not depend on chosen chords, so choosing one leaves the other bars alone.
        if (chordsPerBar == 1 && a.beatsPerBar % 2 == 0) {
            std::vector<Place> out;
            for (size_t i = 0; i < p.size(); ++i) {
                out.push_back(p[i]);
                const int next = p[(i + 1) % p.size()].degree, now = p[i].degree;
                std::vector<double> w(7, 0.0);
                for (int d = 0; d < 7; ++d)
                    if (usable[size_t(d)] && d != now && d != next)
                        w[size_t(d)] = degreeWeight(now, d, tension, minor) * degreeWeight(d, next, tension, minor);
                const int pass = rng.weighted(w);
                bool split = rng.chance(0.08 + 0.2 * tension) && p[i].last && !drone && !written && p.size() > 2 && pass >= 0;
                bool first = false, second = false;
                for (const auto& f : s.fixed)
                    if (f.bar == p[i].bar) (f.pos == a.beatsPerBar * 2 ? second : first) = true;
                if (first) split = false;    // a chosen chord keeps its whole bar ...
                if (second) split = true;    // ... unless the second half was chosen too
                if (!split) continue;
                out.back().length *= 0.5;
                Place x = out.back();
                x.pos = a.beatsPerBar * 2;
                x.start += x.length;
                x.degree = pass >= 0 ? pass : now;
                x.type = -1;
                x.colour += 50;
                out.back().last = false;
                out.push_back(x);
            }
            p = std::move(out);
        }
        addTurns(p, a, s, writtenTurns, writtenBars, tension, usable, minor);
        return p;
    }

    // Chord changes inside the bars: written ones, thrown ones and places the user chose.
    static void addTurns(std::vector<detail::Place>& p, const Arrangement& a, const ArrangerSettings& s, bool writtenTurns, int writtenBars,
                         double tension, const std::array<bool, 7>& usable, bool minor) {
        using namespace detail;
        // Splits the place that holds this moment of its bar.
        auto put = [](std::vector<Place>& list, int bar, int pos, int degree, int type) {
            for (size_t i = list.size(); i-- > 0;) {
                Place& x = list[i];
                if (x.bar != bar || x.pos >= pos) continue;
                const double at = double(pos - x.pos) * 0.25;
                if (at > x.length - 0.2) return;
                Place y = x;
                y.pos = pos;
                y.start += at;
                y.length -= at;
                y.degree = degree;
                y.type = type;
                y.colour = x.colour + 200 * (pos - x.pos);
                x.length = at;
                x.last = false;
                list.insert(list.begin() + long(i) + 1, y);
                for (auto& z : list) if (z.bar == bar) z.moving = true;
                return;
            }
        };
        std::vector<bool> chosen(size_t(a.bars), false);  // the user decides about these bars
        for (const auto& f : s.fixed) if (f.bar >= 0 && f.bar < a.bars) chosen[size_t(f.bar)] = true;

        std::vector<Place> out;
        out.reserve(p.size() * 4);
        const int grid = turnGrid(s.turns);
        const uint64_t dice = mix(s.seed, s.turnSeed ^ 0x9000u);
        for (size_t i = 0; i < p.size(); ++i) {
            const Place& x = p[i];
            out.push_back(x);
            if (chosen[size_t(x.bar)]) continue;
            if (writtenTurns) {
                for (const auto& c : s.composed)
                    if (c.pos > 0 && c.bar == x.bar % writtenBars) put(out, x.bar, c.pos, std::clamp(c.degree, 0, 6), c.typeIndex);
                continue;
            }
            if (grid == 0) continue;
            const int inPhrase = x.bar % 4;
            Rng when(mix(dice, 0x100u + uint64_t(x.colour)));
            const double often = (0.45 + 0.55 * s.turnAmount) * (inPhrase == 0 ? 0.85 : 1.0);
            const bool moves = when.chance(often) || x.last || s.turnAmount >= 0.99;
            // The rhythm of the changes comes back in every phrase: statement in the bars
            // 1 and 3, answer in 2, more movement in 4.
            const int kind = inPhrase == 1 ? 1 : inPhrase == 3 ? 2 : 0;
            Rng rhythm(mix(dice, uint64_t(kind) + (x.contrast ? 10u : 0u) + uint64_t(x.pos) * 32u));
            const int length = int(std::lround(x.length * 4.0));
            auto places = turnMotif(rhythm, grid, s.turnAmount, length, kind == 2);
            if (!moves || places.empty()) continue;
            // The second half of a repeated phrase takes another way.
            Rng path(mix(dice, 0x5000u + uint64_t(x.colour) + (inPhrase >= 2 ? 0x10000u * uint64_t(x.phrase) : 0u)));
            const int next = p[(i + 1) % p.size()].degree;
            for (int& q : places) q += x.pos;  // heavy and light count from the one of the bar
            const auto degrees = bridge(path, x.degree, next, places, usable,
                                        [&](int from, int to) { return degreeWeight(from, to, tension, minor); });
            for (size_t k = 0; k < degrees.size(); ++k) put(out, x.bar, places[k], degrees[k], -1);
        }
        for (const auto& f : s.fixed)
            if (f.pos > 0 && std::none_of(out.begin(), out.end(), [&](const Place& x) { return x.bar == f.bar && x.pos == f.pos; }))
                put(out, f.bar, f.pos, std::clamp(f.degree, 0, 6), -1);
        p = std::move(out);
    }

    // Voices the last chord so that it moves smoothly from the one before and into the first.
    static void closeLoop(Arrangement& a, const ChordGenerator& gen, int centre) {
        if (a.chords.size() < 3) return;
        auto& c = a.chords.back().chord;
        const auto& before = a.chords[a.chords.size() - 2].chord.notes;
        const auto& after = a.chords.front().chord.notes;
        if (c.notes.empty() || before.empty() || after.empty()) return;
        auto cost = [&](const std::vector<int>& v) {
            int in = 0, out = 0;
            const int sum = voiceLeadingCost(before, v, &in) + voiceLeadingCost(v, after, &out);
            if (in > gen.rules().maxVoiceMove) return 1 << 20;
            return sum * 4 + std::abs((v.front() + v.back()) / 2 - centre) + (out > gen.rules().maxVoiceMove ? 1000 : 0);
        };
        int best = cost(c.notes);
        for (const auto& v : gen.voicings(c.rootPc, c.typeIndex))
            if (const int x = cost(v); x < best) { best = x; c.notes = v; }
    }

    static std::vector<int> makeDegrees(Rng& rng, int slots, double tension, double repetition,
                                        const std::vector<Chord>& pool, bool minor = false) {
        using namespace detail;
        std::array<bool, 7> available{};
        for (const auto& c : pool) available[size_t(c.degree)] = true;

        auto step = [&](int from) {
            std::vector<double> w(7);
            for (int to = 0; to < 7; ++to) w[size_t(to)] = available[size_t(to)] ? degreeWeight(from, to, tension, minor) : 0.0;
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
                w[size_t(d)] = available[size_t(d)] ? degreeWeight(deg[size_t(slots) - 2], d, tension, minor) *
                                                          degreeWeight(d, deg[0], tension, minor)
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

    // One chord of a bar with changes: the root right at the change, then whatever the
    // groove plays until the next one. All times count from the one of the bar.
    template <class Add>
    static void movingBass(const BarSlot& slot, double from, int root, int fifth, int third, int style, int mode,
                           const detail::Groove& groove, int beats, Add&& add) {
        struct Hit { double at; int pitch; double length; };
        const double end = from + slot.lengthBeats;
        std::vector<Hit> line{{from, root, style <= 1 ? 0.45 : slot.lengthBeats}};
        auto more = [&](double at, int pitch, double length) {
            if (at > from + 0.2 && at < end - 1e-6) line.push_back({at, pitch, length});
        };
        if (style == 0) {
            for (int b = 0; b < beats; ++b) more(b + 0.5, root, 0.4);
        } else if (style == 1) {
            for (int k = 0; k < beats * 2; ++k) more(k * 0.5, root + (k % 2 ? 12 : 0), 0.42);
        } else if (style == 3) {
            const int walk[4] = {root, third, fifth, third};
            size_t n = 1;
            for (int b = 0; b < beats; ++b)
                if (b > from + 0.2) more(b, walk[n++ % 4], 0.92);
        } else if (style == 4) {
            for (int base = 0; base < beats; base += 4)
                for (double h : {0.0, 1.5, 3.0}) more(base + h, h == 3.0 ? fifth : root, 1.4);
        } else if (mode > 0) {
            for (int b = 0; b < beats; ++b) {
                const double push = groove.bass == 2 ? 0.5 : groove.bass == 1 && b == 1 ? 0.5 : 0.0;
                more(b + push, mode == 2 && b % 2 ? fifth : root, 0.9);
            }
        }
        for (size_t i = 0; i < line.size(); ++i) {
            const double until = i + 1 < line.size() ? line[i + 1].at : end;
            add(Part::Bass, line[i].pitch, line[i].at - from, std::min(line[i].length, (until - line[i].at) * 0.95), i > 0 ? 0.85 : from > 0.0 ? 0.94 : 1.0);
        }
    }

    template <class Hit>
    static void movingPad(double L, double from, int rhythm, int beats, Hit&& hit) {
        std::vector<double> at{from};
        double length = L;
        auto more = [&](double t) { if (t > from + 0.2 && t < from + L - 1e-6) at.push_back(t); };
        switch (rhythm) {
            case 0: length = 0.4; for (int b = 0; b < beats; ++b) more(b + 0.5); break;
            case 1: length = 0.8; for (int b = 0; b < beats; ++b) more(b); break;
            case 2: length = 0.35; for (int k = 0; k < beats * 2; ++k) more(k * 0.5); break;
            case 4: length = 1.9; for (int b = 0; b < beats; b += 2) more(b); break;
            case 5: length = 2.3; for (int b = 0; b < beats; b += 4) more(b + 1.5); break;
            case 6: length = 1.35; for (int b = 0; b < beats; b += 4) { more(b + 1.5); more(b + 3.0); } break;
            default: break;
        }
        if (rhythm == 0 && from == 0.0 && at.size() > 1) at.erase(at.begin());  // stays an off-beat
        for (size_t i = 0; i < at.size(); ++i) {
            const double until = i + 1 < at.size() ? at[i + 1] : from + L;
            hit(at[i] - from, std::min(length, until - at[i]), i > 0 ? 0.62 : 0.72);
        }
    }

    static void orchestrate(Arrangement& a, const Genome& g, Rng& shared, const ArrangerSettings& s,
                            const std::vector<detail::Place>& places) {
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

        // Full at density 1, whatever the presence genes say; below, they shift the balance.
        const double rest = 1.0 - s.density;
        const double padFull = std::clamp(s.density + (double(g[gene::PadPresence]) - 0.5) * rest, 0.0, 1.0);

        for (size_t si = 0; si < a.chords.size(); ++si) {
            const auto& slot = a.chords[si];
            const Place& place = places[si];
            const Groove groove = s.phrased ? grooveFor(s.seed, place) : Groove{};
            const size_t firstNote = a.notes.size();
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
            // In a bar with chord changes the patterns run through the whole bar; each chord
            // plays the part of them that falls into its time, and starts with a hit of its own.
            const bool moving = place.moving;
            const double from = moving ? place.pos * 0.25 : 0.0;

            // Bass: root in octave 2 (always plays, it anchors the loop).
            int bass = 36 + (slot.chord.rootPc % 12);
            if (bass > 47) bass -= 12;
            bass += bassShift;
            const int fifthUp = chordFifth(slot.chord);
            const int fifth = bass + (bassStyle == 2 && s.density < 0.0 ? 7 : fifthUp);
            const int hits = int(L);
            if (moving) movingBass(slot, from, bass, fifth, bass + chordThird(slot.chord), bassStyle, bassMode, groove, a.beatsPerBar, add);
            else switch (bassStyle) {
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
                        if (groove.bass >= 2 && L >= 4.0) {  // long notes, the second one moves to the fifth
                            const double turn = groove.bass == 2 ? 2.0 : 3.0;
                            add(Part::Bass, bass, 0.0, turn * 0.95, 1.0);
                            add(Part::Bass, fifth, turn, (L - turn) * 0.95, 0.85);
                        } else {
                            add(Part::Bass, bass, 0.0, L * 0.95, 1.0);
                        }
                    } else if (groove.bass > 0 && L >= 4.0) {
                        static const double at[3][5] = {{0.0, 1.5, 2.0, 3.0, -1.0}, {0.0, 1.0, 2.5, 3.0, -1.0}, {0.0, 0.75, 1.5, 2.5, 3.5}};
                        const auto& hit = at[groove.bass - 1];
                        for (int k = 0; k < 5 && hit[k] >= 0.0; ++k) {
                            const double end = k < 4 && hit[k + 1] >= 0.0 ? hit[k + 1] : L;
                            add(Part::Bass, (bassMode == 2 && k % 2 == 1) ? fifth : bass, hit[k], (end - hit[k]) * 0.9, k == 0 ? 1.0 : 0.85);
                        }
                    } else {
                        for (int b = 0; b < hits; ++b)
                            add(Part::Bass, (bassMode == 2 && b % 2 == 1) ? fifth : bass, b, 0.9, b == 0 ? 1.0 : 0.85);
                    }
            }

            if (groove.fill && L >= 2.0) {  // the last beat walks into the next root
                const auto& next = a.chords[(si + 1) % a.chords.size()].chord;
                int target = 36 + next.rootPc % 12 + bassShift;
                if (target - bass > 6) target -= 12;
                if (bass - target > 6) target += 12;
                const int dir = target > bass ? -1 : 1;  // from the side we are on
                int step[2];
                int p = target;
                for (int k = 1; k >= 0; --k) {
                    p += dir;
                    while (!inScale(p, a.keyPc, a.scale)) p += dir;
                    step[k] = p;
                }
                for (size_t k = a.notes.size(); k-- > firstNote;) {
                    auto& n = a.notes[k];
                    const double at = n.startBeat - slot.startBeat;
                    if (at >= L - 1.0 - 1e-9) a.notes.erase(a.notes.begin() + long(k));
                    else n.lengthBeats = std::min(n.lengthBeats, L - 1.0 - at);
                }
                for (int k = 0; k < 2; ++k) add(Part::Bass, step[k], L - 1.0 + k * 0.5, 0.45, 0.85 + 0.08 * k);
            }

            // Pad: the voicing in the chosen rhythm; presence scales with gene and energy.
            bool padPlays = true;
            if (s.density < 0.0) {
                padPlays = rngFor(Part::Pad).chance(std::clamp(g[gene::PadPresence] * 0.6 + e * 0.5, 0.0, 1.0));
            } else {  // from a quarter up every bar has its chord; below, bars 1 and 3 of four stay longest
                static const double keep[4] = {0.0, 0.2, 0.1, 0.15};
                padPlays = padFull >= keep[slot.bar % 4];
            }
            if (padPlays) {
                auto hit = [&](double at, double len, double scale) {
                    const int n = int(notes.size());
                    for (int k = 0; k < n; ++k) {
                        const int order = strum >= 0.0 ? n - 1 - k : k;  // > 0: high to low
                        const double late = std::abs(strum) * 0.25 * order / std::max(1, n - 1) * (moving ? std::min(1.0, len) : 1.0);
                        add(Part::Pad, notes[size_t(k)], at + late, std::max(0.05, len - late), scale);
                    }
                };
                const bool sparse = s.density >= 0.0 && padFull < 0.2;  // few long chords
                const bool vary = groove.pad > 0 && L >= 4.0 && !sparse;
                if (moving) movingPad(L, from, sparse ? 3 : padRhythm, a.beatsPerBar, hit);
                else switch (sparse ? 3 : padRhythm) {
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
                    default:                                                                                     // held
                        if (vary) {  // struck again where the seed says
                            static const double again[3] = {2.0, 2.5, 3.0};
                            const double turn = again[groove.pad - 1];
                            hit(0.0, turn, 0.7);
                            hit(turn, L - turn, 0.6);
                        } else {
                            hit(0.0, L, 0.7);
                        }
                }
            }

            // Arp: chord tones one octave up, only when energy allows.
            Rng& arpRng = rngFor(Part::Arp);
            bool arpPlays = true;
            double arpFull = 1.0;
            if (s.density < 0.0) {
                arpPlays = arpRng.chance(std::clamp(g[gene::ArpPresence] * e, 0.0, 1.0));
            } else {  // fills up from the end of each phrase
                arpFull = std::clamp(s.density + (double(g[gene::ArpPresence]) - 0.5) * rest - 0.4 * (1.0 - e) * rest, 0.0, 1.0);
                static const double need[4] = {0.85, 0.42, 0.62, 0.25};
                arpPlays = arpFull >= need[slot.bar % 4];
            }
            if (arpPlays) {
                std::vector<int> seq;
                const int up = (arpOctaves == 0 ? 0 : 12) + (groove.arpHigh && arpOctaves < 2 ? 12 : 0);
                const int dir = arpDir < 3 ? (arpDir + groove.arpTurn) % 3 : arpDir;
                for (int n : notes) seq.push_back(n + up <= 108 ? n + up : n);
                if (arpOctaves == 2)
                    for (size_t k = 0, n = seq.size(); k < n; ++k) if (seq[k] + 12 <= 108) seq.push_back(seq[k] + 12);
                if (dir == 1) std::reverse(seq.begin(), seq.end());
                if (dir == 2 && seq.size() > 2)
                    for (size_t i = seq.size() - 2; i > 0; --i) seq.push_back(seq[i]);
                const int first = int(std::ceil(from * arpPerBeat - 1e-6));
                const int steps = moving ? int(std::ceil((from + L) * arpPerBeat - 1e-6)) : int(L * arpPerBeat);
                const double len = 1.0 / arpPerBeat;
                static const bool fiveOfEight[8] = {true, false, true, true, false, true, true, false};
                static const bool threeThreeTwo[8] = {true, false, false, true, false, false, true, false};
                size_t played = size_t(groove.arpStart + first);
                for (int k = first; k < steps; ++k) {
                    const bool run = groove.fill && k >= steps - arpPerBeat;  // every step in the last beat
                    if (!run && arpPattern == 0 && !fiveOfEight[k % 8]) continue;
                    if (!run && arpPattern == 2 && !threeThreeTwo[k % 8]) continue;
                    if (k % arpPerBeat != 0 && arpFull < 0.95 && arpRng.chance((0.95 - arpFull) * 0.6)) continue;
                    const int p = arpDir == 3 ? seq[size_t(arpRng.range(0, int(seq.size()) - 1))] : seq[played % seq.size()];
                    ++played;
                    const double at = k * len - from;
                    add(Part::Arp, p, at, moving ? std::min(len * arpGate, L - at) : len * arpGate, k % arpPerBeat == 0 ? 0.8 : 0.65);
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
