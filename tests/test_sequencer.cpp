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
    const std::array<int, kNumStages> len{8, 16, 4};
    CHECK(stageAtBar(len, true, -3).stage == 0);
    CHECK(stageAtBar(len, true, 7).stage == 0 && stageAtBar(len, true, 7).bar == 7);
    CHECK(stageAtBar(len, true, 8).stage == 1 && stageAtBar(len, true, 8).bar == 0);
    CHECK(stageAtBar(len, true, 24).stage == 2 && stageAtBar(len, true, 27).bar == 3);
    CHECK(stageAtBar(len, true, 28).stage == 0 && stageAtBar(len, true, 28 * 1000 + 9).stage == 1);
    CHECK(stageAtBar(len, false, 5000).stage == 2);  // no repeat: stays in bloom
}

int main() {
    testStageFollowsSongPosition();
    testSnapshotAppliesStage();
    testLoopPlaysEveryNoteEachLoop();
    testBlockSizeDoesNotMatter();
    testJumpEndsNotes();
    testSwing();
    std::printf(failures ? "%d failure(s)\n" : "all sequencer tests passed\n", failures);
    return failures ? 1 : 0;
}
