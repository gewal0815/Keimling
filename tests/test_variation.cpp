// Density, progressions and variations over many seeds. Run: ctest or ./test_variation
#include "keimling/Check.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <tuple>

using namespace keimling;

static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { if (++failures < 30) { std::printf("FAIL line %d  %s  ", __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)

static Genome dice(uint64_t seed) {
    Rng r(seed);
    Genome g;
    for (auto& x : g) x = float(r.uniform());
    return g;
}

// Every progression, scale and length: full density fills every bar and no hard rule breaks.
static void testFullDensity() {
    int n = 0;
    double low = 100.0, sum = 0.0;
    for (int prog = 0; prog < int(progressions().size()); ++prog)
        for (int scale = 0; scale < int(ScaleType::Count); ++scale)
            for (int bars : {1, 3, 4, 8, 16, 32}) {
                Seed s = makeBaseSeed();
                s.genome = dice(uint64_t(n) * 7 + 1);
                s.genome[gene::Scale] = (float(scale) + 0.5f) / 7.0f;
                s.progression = prog;
                s.loopBars = bars;
                s.randomSeed = uint64_t(n) * 101 + 5;
                s.stage(Stage(n % 3)).density = 1.0f;
                const Verdict v = judge(buildSnapshot(s, Stage(n % 3)), true);
                CHECK(v.ok(), "%s, scale %d, %d bars, case %d: %s", progressions()[size_t(prog)].id, scale, bars, n, v.why().c_str());
                low = std::min(low, v.score);
                sum += v.score;
                ++n;
            }
    std::printf("full density: %d cases, score %.0f on average, %.0f at worst\n", n, sum / n, low);
}

static void testDensitySteps() {
    double bars[5][3] = {};
    size_t notes[5] = {};
    for (int d = 0; d < 5; ++d)
        for (int k = 0; k < 300; ++k) {
            Seed s = makeBaseSeed();
            s.randomSeed = uint64_t(k + 1);
            s.loopBars = 16;
            s.stage(Stage::Keimen).density = float(d) * 0.25f;
            const auto snap = buildSnapshot(s, Stage::Keimen);
            notes[d] += snap.notes.size();
            std::set<std::pair<int, int>> seen;
            for (const auto& x : snap.notes) seen.insert({int(x.startBeat / 4.0), int(x.part)});
            for (const auto& x : seen) bars[d][x.second] += 100.0 / (300 * 16);
        }
    for (int d = 0; d < 5; ++d) {
        std::printf("density %3d %%: bass %3.0f, pad %3.0f, arp %3.0f %% of the bars\n", d * 25, bars[d][0], bars[d][1], bars[d][2]);
        if (d) CHECK(notes[d] > notes[d - 1], "denser plays more (%d)", d);
        CHECK(bars[d][0] > 99.9, "bass always");
        if (d >= 2) CHECK(bars[d][1] > 99.9, "harmony in every bar from the middle up");
    }
    CHECK(bars[4][2] > 99.9, "arpeggio in every bar");
}

// A new variation changes the roots even with a chosen progression, and still sounds like it.
static void testVariations() {
    for (const char* id : {"dna", "epic", "house", "uplifting", "pop"})
        for (int bars : {4, 8, 16, 32}) {
            Seed s = makeBaseSeed();
            s.progression = progressionIndex(id);
            s.genome[gene::Scale] = (float(scaleFor(progressions()[size_t(s.progression)], ScaleType::Major)) + 0.5f) / 7.0f;
            s.loopBars = bars;
            s.randomSeed = 99;
            int moved = 0, changed = 0, kept = 0, all = 0;
            const int rounds = 40;
            for (int k = 0; k < rounds; ++k) {
                const Seed next = vary(s, uint64_t(k) * 13 + uint64_t(bars));
                CHECK(judge(next).ok(), "%s %d: %s", id, bars, judge(next).why().c_str());
                const auto a = buildSnapshot(s, Stage::Keimen).arrangement, b = buildSnapshot(next, Stage::Keimen).arrangement;
                std::vector<int> ra, rb;
                for (const auto& c : a.chords) ra.push_back(c.chord.degree);
                for (const auto& c : b.chords) rb.push_back(c.chord.degree);
                moved += ra != rb;
                changed += chordLine(s) != chordLine(next);
                const auto& prog = progressions()[size_t(s.progression)].degrees;
                for (const auto& c : b.chords)
                    if (!prog.empty() && c.startBeat - c.bar * 4.0 < 0.1) { ++all; kept += c.chord.degree == prog[size_t(c.bar) % prog.size()]; }
                s = next;
            }
            CHECK(changed == rounds, "%s %d bars: %d of %d changed", id, bars, changed, rounds);
            CHECK(moved > rounds * 6 / 10, "%s %d bars: roots moved in %d of %d", id, bars, moved, rounds);
            if (all) CHECK(kept * 10 > all * 5, "%s %d bars: %d of %d chords of the progression kept", id, bars, kept, all);
            if (all && bars != 16) std::printf("%-10s %2d bars: roots changed in %d of %d, %d %% of the progression kept\n", id, bars, moved, rounds, 100 * kept / all);
        }
}

static void testFixedChordsStay() {
    for (int k = 0; k < 200; ++k) {
        Seed s = makeBaseSeed();
        s.progression = k % int(progressions().size());
        s.loopBars = 8;
        s.randomSeed = uint64_t(k);
        const auto a = buildSnapshot(s, Stage::Keimen).arrangement;
        // Choosing one chord leaves the roots of the other bars alone.
        Seed one = s;
        one.fixedChords.push_back({2, 0, (a.chords[2].chord.degree + 3) % 7, 0});
        std::map<std::pair<int, int>, int> before;
        for (const auto& c : a.chords) before[{c.bar, c.startBeat - c.bar * 4.0 > 0.1}] = c.chord.degree;
        for (const auto& c : buildSnapshot(one, Stage::Keimen).arrangement.chords)
            if (c.bar != 2) CHECK((before[{c.bar, c.startBeat - c.bar * 4.0 > 0.1}] == c.chord.degree), "bar %d, case %d", c.bar, k);
        // All held: a new variation keeps every chord.
        for (const auto& c : a.chords)
            s.fixedChords.push_back({c.bar, c.startBeat - c.bar * 4.0 > 0.1 ? 1 : 0, c.chord.degree, c.chord.typeIndex});
        const auto b = buildSnapshot(vary(s, uint64_t(k)), Stage::Keimen).arrangement;
        CHECK(a.chords.size() == b.chords.size(), "same places, case %d", k);
        for (size_t i = 0; i < std::min(a.chords.size(), b.chords.size()); ++i)
            CHECK(a.chords[i].chord.name() == b.chords[i].chord.name(), "chord %d, case %d: %s / %s", int(i), k, a.chords[i].chord.name().c_str(), b.chords[i].chord.name().c_str());
    }
}

static void testScaleFollowsProgression() {
    std::set<std::string> ids;
    for (const auto& p : progressions()) {
        CHECK(ids.insert(p.id).second, "id used twice: %s", p.id);
        for (int k = 0; k < int(ScaleType::Count); ++k) {
            const auto sc = scaleFor(p, ScaleType(k));
            CHECK(scaleFor(p, sc) == sc, "%s settles", p.id);
            if (p.mood != Mood::Any)
                for (int d : p.degrees) CHECK(detail::plainDegree(sc, d) || std::strcmp(p.id, "phrygian") == 0 || sc == ScaleType::Phrygian || sc == ScaleType::Dorian || sc == ScaleType::Lydian || sc == ScaleType::Mixolydian,
                                              "%s has a diminished chord in %s", p.id, scaleName(sc));
        }
    }
    CHECK(progressions().size() == 41, "40 progressions and free: %d", int(progressions().size()));
}

static void testThrownGenes() {
    double sum = 0.0;
    for (int k = 0; k < 1500; ++k) {
        Seed s = makeBaseSeed();
        Rng rng(uint64_t(k) + 77);
        s.genome[gene::Scale] = (float(k % 7) + 0.5f) / 7.0f;
        throwGenes(s.genome, rng);
        s.randomSeed = rng.next();
        const Verdict v = judge(s);
        CHECK(v.ok(), "case %d: %s", k, v.why().c_str());
        sum += v.score;
    }
    std::printf("thrown genes: score %.0f on average\n", sum / 1500);
}

static void testSpeed() {
    Seed s = makeBaseSeed();
    s.loopBars = 32;
    const auto t = std::chrono::steady_clock::now();
    for (int k = 0; k < 5; ++k) s = vary(s, uint64_t(k));
    std::printf("one variation over 32 bars: %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() / 5);
}

// Chord changes inside the bar: right places, right notes, the chords on the one stay.
static void testTurns() {
    double perBar[5] = {};
    int n = 0;
    for (int k = 0; k < 600; ++k) {
        Seed s = makeBaseSeed();
        s.genome = dice(uint64_t(k) + 9000);
        s.genome[gene::HarmonicRhythm] = 0.5f;
        s.progression = k % int(progressions().size());
        s.loopBars = 1 + k % 17;
        s.randomSeed = uint64_t(k) * 31 + 7;
        s.stage(Stage::Wachsen).density = 1.0f;
        s.turnAmount = float(k % 5) / 4.0f;
        const auto plain = buildSnapshot(s, Stage::Wachsen).arrangement;
        const int grids[] = {0, 2, 4, 8, 16};
        for (int g = 1; g < 5; ++g) {
            s.turns = grids[g];
            s.quantize = k % int(quantizeGrids().size());
            const auto snap = buildSnapshot(s, Stage::Wachsen);
            const auto v = judge(snap, true);
            CHECK(v.ok(), "1/%d, case %d: %s", s.turns, k, v.why().c_str());
            size_t on = 0;
            bool finest = false;
            double at = 0.0;
            for (const auto& c : snap.arrangement.chords) {
                CHECK(std::abs(c.startBeat - at) < 1e-9, "no gap between the chords, case %d", k);
                at = c.startBeat + c.lengthBeats;
                const double in = c.startBeat - c.bar * 4, step = 4.0 / s.turns;
                if (in < 1e-9) {
                    CHECK(on < plain.chords.size(), "case %d", k);
                    while (on < plain.chords.size() && plain.chords[on].bar < c.bar) ++on;
                    CHECK(plain.chords[on].chord.degree == c.chord.degree, "the chord on the one stays, 1/%d, case %d", s.turns, k);
                } else {  // a passing chord on the second half is there without changes, too
                    CHECK(std::abs(std::remainder(in, step)) < 1e-9, "change off the grid, case %d", k);
                    finest = finest || std::abs(std::remainder(in, step * 2)) > 1e-9;
                }
            }
            CHECK(std::abs(at - snap.loopLengthBeats) < 1e-9, "the chords fill the loop, case %d", k);
            CHECK(finest, "1/%d is heard, case %d, %d bars", s.turns, k, s.loopBars);
            perBar[g] += double(snap.arrangement.chords.size()) / s.loopBars / 600.0;
            ++n;
        }
    }
    for (int g = 2; g < 5; ++g) CHECK(perBar[g] > perBar[g - 1], "finer means more changes");
    std::printf("changes: %d cases, chords per bar %.1f %.1f %.1f %.1f\n", n, perBar[1], perBar[2], perBar[3], perBar[4]);

    // Thrown again: other changes, same chords on the one. Chosen chords stay, also in between.
    Seed s = makeBaseSeed();
    s.randomSeed = 3;
    s.turns = 8;
    const Seed t = varyTurns(s, 5);
    CHECK(chordLine(t) != chordLine(s) && t.randomSeed == s.randomSeed, "only the changes are new");
    s.fixedChords = {{2, 0, 0, 0}, {2, 7, 3, 0}, {2, 14, 4, 0}};
    int found = 0;
    for (const auto& c : buildSnapshot(vary(s, 77)).arrangement.chords)
        if (c.bar == 2) found += c.startBeat == 8.0 ? c.chord.degree == 0 : c.startBeat == 9.75 ? c.chord.degree == 3 : c.startBeat == 11.5 && c.chord.degree == 4;
    CHECK(found == 3, "chosen chords inside a bar");
    const auto back = seedFromJsonText(toJson(s).dump());
    CHECK(back && back->turns == 8 && back->turnSeed == s.turnSeed && chordLine(*back) == chordLine(s), "saved and loaded");
}

static void testQuantize() {
    CHECK(quantizeGrids().size() == 25 && quantizeGrids()[size_t(quantizeIndex("1/128"))].beats == 1.0 / 32.0, "the list");
    CHECK(std::abs(quantizeGrids()[size_t(quantizeIndex("1/8T"))].beats - 1.0 / 3.0) < 1e-12 && quantizeGrids()[size_t(quantizeIndex("1/8."))].beats == 0.75, "triplet and dotted");
    for (int k = 0; k < 400; ++k) {
        Seed s = makeBaseSeed();
        s.genome = dice(uint64_t(k) + 100);
        s.randomSeed = uint64_t(k) + 1;
        s.turns = k % 2 ? 16 : 0;
        for (auto& st : s.stages) st.swing = 0.0f;
        s.quantize = 1 + k % 24;
        const double raster = quantizeGrids()[size_t(s.quantize)].beats;
        const auto snap = buildSnapshot(s, Stage::Bluehen);
        std::set<std::tuple<int, int, double>> seen;
        for (const auto& n : snap.notes) {
            const bool line = std::abs(std::remainder(n.startBeat, raster)) < 1e-6;
            const bool chord = std::any_of(snap.arrangement.chords.begin(), snap.arrangement.chords.end(), [&](const auto& c) { return std::abs(c.startBeat - n.startBeat) < 1e-6; });
            CHECK(line || chord, "note at %f, raster %s, case %d", n.startBeat, quantizeGrids()[size_t(s.quantize)].id.c_str(), k);
            CHECK(seen.insert({int(n.part), n.pitch, n.startBeat}).second, "a note twice, case %d", k);
        }
        CHECK(!snap.notes.empty(), "case %d", k);
    }
    Seed s = makeBaseSeed();
    s.quantize = quantizeIndex("1/16T");
    const auto back = seedFromJsonText(toJson(s).dump());
    CHECK(back && back->quantize == s.quantize, "quantize saved and loaded");
}

int main() {
    testFullDensity();
    testDensitySteps();
    testVariations();
    testFixedChordsStay();
    testTurns();
    testQuantize();
    testScaleFollowsProgression();
    testThrownGenes();
    testSpeed();
    std::printf(failures ? "%d failures\n" : "all variation tests passed\n", failures);
    return failures ? 1 : 0;
}
