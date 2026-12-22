// Property tests: for many random strains and every bar count 1..128, every
// generated chord must be in key, playable, and voice-led within limits.
#include "keimling/Arranger.h"

#include <cstdio>
#include <set>

using namespace keimling;

static int failures = 0;
#define CHECK(cond, ...)                                     \
    do {                                                     \
        if (!(cond)) {                                       \
            if (failures < 20) {                             \
                std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                std::printf(__VA_ARGS__);                    \
                std::printf("\n");                           \
            }                                                \
            ++failures;                                      \
        }                                                    \
    } while (0)

static Genome randomGenome(Rng& r) {
    Genome g{};
    for (auto& x : g) x = float(r.uniform());
    return g;
}

static void testGeneratorRulesOut() {
    ChordGenerator gen(0, ScaleType::Major);
    std::set<std::string> names;
    for (auto& c : gen.playableChords()) names.insert(c.name());
    CHECK(names.count("C") && names.count("Dm") && names.count("G7") && names.count("Bm7b5"), "core diatonic chords present");
    CHECK(!names.count("D") && !names.count("C7") && !names.count("Caug") && !names.count("F#"), "non-diatonic chords ruled out");
    for (auto& c : gen.playableChords())
        CHECK(!gen.voicings(c.rootPc, c.typeIndex).empty(), "offered chord %s has a playable voicing", c.name().c_str());

    PlayabilityRules tight;
    tight.maxVoices = 3;
    ChordGenerator g3(0, ScaleType::Major, tight);
    for (auto& c : g3.playableChords())
        CHECK(chordTypes()[size_t(c.typeIndex)].intervals.size() <= 3, "maxVoices=3 rules out %s", c.name().c_str());

    CHECK(!isPlayable({40, 43, 47}, PlayabilityRules{}), "muddy low close triad rejected");
    CHECK(!isPlayable({60, 64, 67, 79}, PlayabilityRules{}), "span > 14 rejected");
    CHECK(isPlayable({60, 64, 67}, PlayabilityRules{}), "C major close position accepted");
}

static void testArrangements() {
    Rng r(12345);
    int arrangements = 0;
    for (int strain = 0; strain < 40; ++strain) {
        Genome g = randomGenome(r);
        for (int bars = kMinBars; bars <= kMaxBars; ++bars) {
            ArrangerSettings s;
            s.bars = bars;
            s.seed = uint64_t(strain) * 7919u;
            Arrangement a = Arranger::generate(g, s);
            ++arrangements;
            CHECK(a.bars == bars, "bars kept");
            CHECK(!a.chords.empty(), "chords generated (strain %d, bars %d)", strain, bars);
            CHECK(a.chords.back().startBeat + a.chords.back().lengthBeats == a.loopLengthBeats(), "chords fill the loop");
            for (size_t i = 0; i < a.chords.size(); ++i) {
                const auto& c = a.chords[i].chord;
                const auto& t = chordTypes()[size_t(c.typeIndex)];
                CHECK(chordFitsKey(c.rootPc, t, a.keyPc, a.scale), "in key: %s", c.name().c_str());
                CHECK(isPlayable(c.notes, s.rules), "playable: %s (%s)", c.name().c_str(),
                      whyUnplayable(c.notes, s.rules).c_str());
                if (i > 0) {
                    int maxMove = 0;
                    voiceLeadingCost(a.chords[i - 1].chord.notes, c.notes, &maxMove);
                    CHECK(maxMove <= s.rules.maxVoiceMove, "voice move %d strain %d bars %d slot %zu", maxMove, strain,
                          bars, i);
                }
            }
            for (auto& n : a.notes) {
                CHECK(n.startBeat >= 0 && n.startBeat < a.loopLengthBeats(), "note inside loop");
                CHECK(n.pitch >= 0 && n.pitch <= 127 && n.velocity >= 1 && n.velocity <= 127, "valid MIDI");
            }
        }
    }
    std::printf("checked %d arrangements\n", arrangements);
}

static void testDeterminism() {
    Rng r(99);
    Genome g = randomGenome(r);
    ArrangerSettings s;
    s.bars = 32;
    s.seed = 42;
    auto a = Arranger::generate(g, s), b = Arranger::generate(g, s);
    CHECK(a.notes.size() == b.notes.size(), "same strain + seed gives same notes");
    for (size_t i = 0; i < a.chords.size(); ++i) CHECK(a.chords[i].chord.notes == b.chords[i].chord.notes, "same voicing");
    s.seed = 43;
    auto c = Arranger::generate(g, s);
    bool differs = c.chords.size() != a.chords.size();
    for (size_t i = 0; !differs && i < a.chords.size(); ++i) differs = a.chords[i].chord.notes != c.chords[i].chord.notes;
    CHECK(differs, "new seed randomises the arrangement");

    // Golden fingerprint: must match on Windows, macOS and Linux.
    uint64_t h = 1469598103934665603ull;
    for (auto& n : a.notes) { h ^= uint64_t(n.pitch * 131 + n.velocity) + uint64_t(n.startBeat * 1000); h *= 1099511628211ull; }
    std::printf("fingerprint(strain rng 99, seed 42, 32 bars) = %016llx\n", (unsigned long long)h);
}

static size_t countDifferentChords(const Arrangement& a, const Arrangement& b) {
    size_t d = 0;
    for (size_t i = 0; i < std::min(a.chords.size(), b.chords.size()); ++i) d += a.chords[i].chord.name() != b.chords[i].chord.name();
    return d;
}

// Neutral style genes (0.5) must play exactly like the engine did before they existed.
static void testNeutralStyle() {
    Rng r(7);
    uint64_t h = 1469598103934665603ull;
    for (int k = 0; k < 200; ++k) {
        Genome g = randomGenome(r);
        for (size_t i = 16; i < 24; ++i) g[i] = 0.5f;
        ArrangerSettings s;
        s.bars = 1 + k % 24;
        s.seed = uint64_t(k);
        for (auto& n : Arranger::generate(g, s).notes) {
            h ^= uint64_t(n.pitch * 131 + n.velocity) + uint64_t(n.startBeat * 1000) * 7u + uint64_t(n.lengthBeats * 1000 + 0.5) * 31u;
            h *= 1099511628211ull;
        }
    }
    CHECK(h == 0x8203263ed1868cbeull, "neutral style changed: %016llx", static_cast<unsigned long long>(h));
}

// Stable mode: genes that shape the playing never touch the chords.
static void testStableChords() {
    Rng r(5);
    for (int k = 0; k < 60; ++k) {
        Genome g = randomGenome(r);
        ArrangerSettings s;
        s.bars = 16;
        s.seed = uint64_t(k);
        s.stable = true;
        const auto a = Arranger::generate(g, s);
        for (int i : {int(gene::BassActivity), int(gene::PadPresence), int(gene::ArpPresence), int(gene::ArpRate),
                      int(gene::Velocity), int(gene::Humanise), int(gene::EnergyCurve), int(gene::PadRhythm),
                      int(gene::Strum), int(gene::BassStyle), int(gene::ArpGate), int(gene::BassOctave)}) {
            Genome g2 = g;
            g2[size_t(i)] = float(r.uniform());
            CHECK(countDifferentChords(a, Arranger::generate(g2, s)) == 0, "gene %d re-rolled the chords", i);
        }
        s.seed += 1000;
        CHECK(countDifferentChords(a, Arranger::generate(g, s)) > 0, "a new seed changes the chords");
    }
}

static void testFixedAndProgressions() {
    Rng r(11);
    for (int k = 0; k < 200; ++k) {
        Genome g = randomGenome(r);
        ArrangerSettings s;
        s.bars = 8;
        s.seed = uint64_t(k);
        s.stable = true;
        const auto choices = Arranger::choices(g);
        CHECK(!choices.empty(), "there are choices");
        const auto& want = choices[size_t(r.range(0, int(choices.size()) - 1))];
        const auto before = Arranger::generate(g, s);
        s.fixed = {{3, 0, want.degree, want.typeIndex}};
        const auto a = Arranger::generate(g, s);
        const size_t at = a.chords.size() == 16 ? 6 : 3;
        CHECK(a.chords[at].chord.name() == want.name(), "fixed chord %s, got %s", want.name().c_str(), a.chords[at].chord.name().c_str());
        CHECK(isPlayable(a.chords[at].chord.notes, s.rules), "fixed chord is playable");
        // Neighbours may re-voice, but at most a few change type to stay playable.
        size_t other = 0;
        for (size_t i = 0; i < a.chords.size(); ++i) other += i != at && a.chords[i].chord.degree != before.chords[i].chord.degree;
        CHECK(other <= 1, "fixing one chord changed %zu others", other);
        for (auto& c : a.chords) CHECK(chordFitsKey(c.chord.rootPc, chordTypes()[size_t(c.chord.typeIndex)], a.keyPc, a.scale), "in key");
        s.seed += 5000;
        CHECK(Arranger::generate(g, s).chords[at].chord.name() == want.name(), "fixed chord survives a new variation");

        // Progressions: the degrees are the ones asked for (when the key offers them).
        s.fixed.clear();
        g[gene::Cadence] = 0.5f;
        g[gene::Scale] = 0.0f;
        s.progression = progressionIndex("pop");
        const auto p = Arranger::generate(g, s);
        const int deg[4] = {0, 4, 5, 3};
        size_t off = 0;
        for (size_t i = 0; i < p.chords.size(); ++i) off += p.chords[i].chord.degree != deg[i % 4];
        CHECK(off <= 1, "progression kept (%zu of %zu differ)", off, p.chords.size());

        // One-finger chords: all 12 keys give a playable chord in the key.
        const auto kb = Arranger::keyboardChords(g);
        for (const auto& c : kb) {
            CHECK(isPlayable(c.notes, PlayabilityRules{}), "keyboard chord playable");
            CHECK(chordFitsKey(c.rootPc, chordTypes()[size_t(c.typeIndex)], p.keyPc, p.scale), "keyboard chord in key");
        }
        CHECK(kb[size_t(p.keyPc)].rootPc == p.keyPc, "the key note plays the tonic");
    }
}

static void printExample() {
    Genome g{};
    for (int i = 0; i < kNumGenes; ++i) g[size_t(i)] = float((i * 37) % 24) / 23.0f;
    ArrangerSettings s;
    s.bars = 8;
    s.seed = 1;
    auto a = Arranger::generate(g, s);
    std::printf("example: key %s %s, %d bars:", pitchClassName(a.keyPc), scaleName(a.scale), a.bars);
    for (auto& c : a.chords) std::printf(" %s", c.chord.name().c_str());
    std::printf("  (%zu notes)\n", a.notes.size());
}

int main() {
    testGeneratorRulesOut();
    testArrangements();
    testNeutralStyle();
    testStableChords();
    testFixedAndProgressions();
    testDeterminism();
    printExample();
    if (failures) { std::printf("%d failures\n", failures); return 1; }
    std::printf("all tests passed\n");
    return 0;
}
