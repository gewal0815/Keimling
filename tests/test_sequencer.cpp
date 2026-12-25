// Plain asserts, no test framework. Run: ctest or ./test_sequencer
#include "keimling/Sequencer.h"

#include <cstdio>
#include <map>
#include <utility>
#include <vector>

using namespace keimling;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

using Events = std::vector<Sequencer::Event>;

// Plays `beats` beats in blocks of `block` beats.
static Events run(Sequencer& sq, const PlaySnapshot& s, double from, double beats, double block) {
    Events ev;
    for (double t = from; t < from + beats - 1e-12; t += block)
        sq.process(t, std::min(t + block, from + beats), s, [&](const Sequencer::Event& e) { ev.push_back(e); });
    return ev;
}

static void testSnapshotAppliesStage() {
    Seed seed = makeBaseSeed();
    seed.loopBars = 8;
    seed.randomSeed = 7;
    for (int i = 0; i < kNumStages; ++i) {
        seed.currentStage = Stage(i);
        auto s = buildSnapshot(seed);
        CHECK(!s.notes.empty());
        CHECK(s.loopLengthBeats == 32.0);
        for (size_t k = 1; k < s.notes.size(); ++k) CHECK(s.notes[k - 1].startBeat <= s.notes[k].startBeat);
        for (const auto& n : s.notes) {
            CHECK(n.pitch >= 0 && n.pitch <= 127);
            CHECK(n.velocity >= 1 && n.velocity <= 127);
            CHECK(n.startBeat >= 0.0 && n.startBeat < s.loopLengthBeats);
            CHECK(n.lengthBeats > 0.0);
        }
    }
    // Same seed -> same snapshot (deterministic).
    seed.currentStage = Stage::Wachsen;
    auto a = buildSnapshot(seed), b = buildSnapshot(seed);
    CHECK(a.notes.size() == b.notes.size());

    // Density 0 plays fewer notes than density 1; bass is never thinned.
    seed.stage(Stage::Wachsen).density = 0.0f;
    auto sparse = buildSnapshot(seed);
    seed.stage(Stage::Wachsen).density = 1.0f;
    auto full = buildSnapshot(seed);
    CHECK(sparse.notes.size() < full.notes.size());
    auto bassCount = [](const PlaySnapshot& s) {
        int c = 0;
        for (const auto& n : s.notes) c += n.part == Part::Bass;
        return c;
    };
    CHECK(bassCount(sparse) == bassCount(full));

    // Octave shift moves the pad up by 12.
    seed.stage(Stage::Wachsen).octaveShift = 0;
    auto mid = buildSnapshot(seed);
    seed.stage(Stage::Wachsen).octaveShift = 1;
    auto up = buildSnapshot(seed);
    int padMid = 0, padUp = 0;
    for (const auto& n : mid.notes) if (n.part == Part::Pad) { padMid = n.pitch; break; }
    for (const auto& n : up.notes) if (n.part == Part::Pad) { padUp = n.pitch; break; }
    CHECK(padMid == 0 || padUp == padMid + 12);
}

static void testLoopPlaysEveryNoteEachLoop() {
    Seed seed = makeBaseSeed();
    seed.loopBars = 2;
    seed.randomSeed = 3;
    seed.stage(Stage::Keimen).density = 1.0f;
    auto s = buildSnapshot(seed);
    Sequencer sq;
    // Three loops in odd-sized blocks (like 512 samples at 120 bpm / 44.1 kHz).
    auto ev = run(sq, s, 0.0, 3 * s.loopLengthBeats, 0.0232199546);
    int ons = 0, offs = 0;
    for (const auto& e : ev) (e.on ? ons : offs)++;
    CHECK(ons == int(3 * s.notes.size()));
    // Every note-on gets a note-off (after releasing the rest).
    sq.allNotesOff(1000.0, [&](const Sequencer::Event& e) { ev.push_back(e); offs += !e.on; });
    CHECK(ons == offs);
    // Balanced per pitch/layer and never a double note-on.
    std::map<std::pair<int, int>, int> open;
    for (const auto& e : ev) {
        auto& c = open[{e.pitch, int(e.part)}];
        if (e.on) { CHECK(c == 0); ++c; } else { CHECK(c == 1); --c; }
    }
    // Events come in time order.
    for (size_t i = 1; i < ev.size() - size_t(sq.activeCount()); ++i)
        if (ev[i].beat < 999.0) CHECK(ev[i - 1].beat <= ev[i].beat + 1e-9);
}

static void testBlockSizeDoesNotMatter() {
    Seed seed = makeBaseSeed();
    seed.loopBars = 4;
    seed.randomSeed = 11;
    auto s = buildSnapshot(seed);
    Sequencer a, b;
    auto ea = run(a, s, 0.0, 40.0, 0.01);
    auto eb = run(b, s, 0.0, 40.0, 1.37);
    CHECK(ea.size() == eb.size());
    for (size_t i = 0; i < std::min(ea.size(), eb.size()); ++i) {
        CHECK(std::abs(ea[i].beat - eb[i].beat) < 1e-9);
        CHECK(ea[i].pitch == eb[i].pitch && ea[i].on == eb[i].on);
    }
}

static void testJumpEndsNotes() {
    Seed seed = makeBaseSeed();
    auto s = buildSnapshot(seed);
    Sequencer sq;
    Events ev;
    auto emit = [&](const Sequencer::Event& e) { ev.push_back(e); };
    sq.process(0.0, 0.5, s, emit);
    CHECK(sq.activeCount() > 0);
    ev.clear();
    sq.process(10.0, 10.5, s, emit);  // DAW jumped
    CHECK(!ev.empty() && !ev.front().on && ev.front().beat == 10.0);
}

static void testSwing() {
    CHECK(seq_detail::swingShift(1.5, 0.2) > 0.09);
    CHECK(seq_detail::swingShift(2.0, 0.2) == 0.0);
    CHECK(seq_detail::swingShift(2.25, 0.2) > 0.04);
    CHECK(seq_detail::swingShift(1.5, 0.0) == 0.0);
}

static void testStageFollowsSongPosition() {
    PhasePath p{{{0, 8}, {1, 16}, {2, 4}}, true};
    CHECK(p.at(-3).stage == 0);
    CHECK(p.at(7).stage == 0 && p.at(7).bar == 7);
    CHECK(p.at(8).stage == 1 && p.at(8).bar == 0);
    CHECK(p.at(24).stage == 2 && p.at(27).bar == 3);
    CHECK(p.at(28).stage == 0 && p.at(28 * 1000 + 9).stage == 1);
    p.loop = false;
    CHECK(p.at(5000).stage == 2);  // no repeat: stays in the last one
}

static void testPhasePath() {
    Seed s = makeBaseSeed();
    auto p = phasePath(s);
    CHECK(p.steps.size() == 4 && p.steps[2].stage == int(Stage::Wuchern) && p.steps[3].stage == int(Stage::Bluehen) && p.bars() == 48);
    s.stage(Stage::Welken).on = true;
    s.phaseShuffle = true;
    int different = 0;
    std::vector<int> before;
    for (uint64_t k = 0; k < 500; ++k) {
        s.phaseSeed = k;
        s.stage(Stage::Wachsen).on = k % 3 != 0;
        const auto x = phasePath(s), y = phasePath(s);
        std::vector<int> order;
        std::array<int, kNumStages> seen{};
        for (size_t i = 0; i < x.steps.size(); ++i) {
            CHECK(x.steps[i].stage == y.steps[i].stage && x.steps[i].bars == y.steps[i].bars);
            CHECK(x.steps[i].stage != x.steps[(i + 1) % x.steps.size()].stage);  // also over the seam
            CHECK(x.steps[i].bars >= 2 && s.stages[size_t(x.steps[i].stage)].on);
            ++seen[size_t(x.steps[i].stage)];
            order.push_back(x.steps[i].stage);
        }
        CHECK(x.steps[0].stage == 0 && x.bars() <= kMaxBars);
        for (int i = 0; i < kNumStages; ++i) CHECK((seen[size_t(i)] > 0) == s.stages[size_t(i)].on);
        different += order != before;
        before = order;
    }
    CHECK(different > 400);
    // The length of the loop and the lengths of the phases have nothing to do with each other.
    const auto lengths = phasePath(s).bars();
    for (int bars : {4, 24, 32, 128}) { s.loopBars = bars; sanitise(s); CHECK(phasePath(s).bars() == lengths); }
}

static void testVoices() {
    int melodies = 0, harmonies = 0, arps = 0;
    for (int k = 0; k < 400; ++k) {
        Seed s = makeBaseSeed();
        Rng rng(uint64_t(k) + 1);
        for (auto& g : s.genome) g = float(rng.uniform());
        s.loopBars = 1 + k % 24;
        s.randomSeed = rng.next();
        s.turns = k % 3 == 0 ? 8 : 0;
        const auto stage = Stage(k % kNumStages);
        const auto plain = buildSnapshot(s, stage);
        for (auto& v : s.voices) { v.on = true; v.density = float(rng.uniform()); v.feel = float(rng.uniform()); v.dice = rng.next(); }
        s.kick.on = true;
        const auto all = buildSnapshot(s, stage);
        std::vector<PlayNote> rest;
        std::array<int, kNumLanes> count{};
        double arpAt = -1;
        for (const auto& n : all.notes) {
            const int lane = laneOf(n.part);
            if (lane < 0) { CHECK(false); continue; }
            ++count[size_t(lane)];
            if (lane < 3) rest.push_back(n);
            else if (n.part != Part::Kick) {
                CHECK(voices::inKey(all.arrangement, n.pitch));
                CHECK(n.pitch > 40 && n.pitch < 115 && n.startBeat < all.loopLengthBeats);
            }
            if (n.part == Part::Arp2) { CHECK(n.startBeat > arpAt); arpAt = n.startBeat; }
        }
        CHECK(rest.size() == plain.notes.size());  // a new voice leaves the others alone
        for (size_t i = 0; i < rest.size() && i < plain.notes.size(); ++i) CHECK(rest[i].pitch == plain.notes[i].pitch && rest[i].startBeat == plain.notes[i].startBeat);
        CHECK(count[6] == s.loopBars * 4);
        harmonies += count[3] > 0; melodies += count[4] > 0; arps += count[5] > 0;
        // A phase may leave a lane out.
        s.stage(stage).lanes = kAllLanes & ~(1 << 6) & ~(1 << 1);
        for (const auto& n : buildSnapshot(s, stage).notes) CHECK(n.part != Part::Kick && n.part != Part::Pad);
    }
    CHECK(harmonies > 395 && melodies > 395 && arps > 340);
}

static void testHandNotes() {
    Seed s = makeBaseSeed();
    s.randomSeed = 5;
    s.hand.push_back({1, Part::Pad, {{60, 0.0, 1.0, 0.8f}, {64, 2.5, 0.5, 0.8f}}});
    s.hand.push_back({2, Part::Bass, {}});  // emptied by hand
    for (int key : {0, 3, 9}) {
        s.genome[gene::Key] = (float(key) + 0.5f) / 12.0f;
        const auto snap = buildSnapshot(s, Stage::Wachsen);
        int pads = 0;
        for (const auto& n : snap.notes) {
            const bool two = n.startBeat >= 4.0 && n.startBeat < 8.0;
            if (two && n.part == Part::Pad) { ++pads; CHECK(n.pitch == (n.startBeat == 4.0 ? 60 : 64) + (key == 9 ? -3 : key)); }
            CHECK(!(n.part == Part::Bass && n.startBeat >= 8.0 && n.startBeat < 12.0));
        }
        CHECK(pads == 2);
    }
    s.voices[1].on = true; s.voices[1].sound = "Pluck"; s.voices[1].dice = 99; s.kick.sample = "808-tief"; s.kick.on = true;
    s.phaseShuffle = true; s.phaseSeed = 0xFFFFFFFFFFFFFFFFull; s.stage(Stage::Wuchern).lanes = 5;
    const auto back = seedFromJsonText(toJson(s).dump());
    CHECK(back && toJson(*back).dump() == toJson(s).dump());
    CHECK(back && back->hand.size() == 2 && back->hand[0].notes.size() == 2 && back->voices[1].dice == 99 && back->phaseSeed == s.phaseSeed);
    // A file from before the new phases keeps its three.
    auto old = toJson(s);
    auto stages = json::Value::array();
    int i = 0;
    for (const auto& x : old.find("stages")->items()) if (i++ < 3) stages.push(x);
    old["stages"] = std::move(stages);
    const auto o = seedFromJson(old);
    CHECK(o && !o->stage(Stage::Wuchern).on && !o->stage(Stage::Welken).on && o->stage(Stage::Bluehen).on);
}

int main() {
    testStageFollowsSongPosition();
    testPhasePath();
    testVoices();
    testHandNotes();
    testSnapshotAppliesStage();
    testLoopPlaysEveryNoteEachLoop();
    testBlockSizeDoesNotMatter();
    testJumpEndsNotes();
    testSwing();
    std::printf(failures ? "%d failure(s)\n" : "all sequencer tests passed\n", failures);
    return failures ? 1 : 0;
}
