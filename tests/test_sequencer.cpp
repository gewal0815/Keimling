// Plain asserts, no test framework. Run: ctest or ./test_sequencer
#include "keimling/Listen.h"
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
    CHECK(p.steps.size() == 5 && p.steps[2].stage == int(Stage::Wuchern) && p.steps[3].stage == int(Stage::Bluehen) && p.steps[4].stage == int(Stage::Welken) && p.bars() == 56);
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
        s.kick.on = true;  // the drums put the others on their grid, so they are there from the start
        auto plain = buildSnapshot(s, stage);
        plain.notes.erase(std::remove_if(plain.notes.begin(), plain.notes.end(), [](const PlayNote& n) { return n.part == Part::Kick; }), plain.notes.end());
        for (auto& v : s.voices) { v.on = true; v.density = float(rng.uniform()); v.feel = float(rng.uniform()); v.dice = rng.next(); }
        const auto all = buildSnapshot(s, stage);
        std::vector<PlayNote> rest;
        std::array<int, kNumLanes> count{};
        double arpAt = -1;
        for (const auto& n : all.notes) {
            const int lane = laneOf(n.part);
            if (lane < 0) { CHECK(false); continue; }
            if (n.part != Part::Kick || n.pitch == kKickNote) ++count[size_t(lane)];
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

// A composed line follows whatever the chords do, and only takes the place of its own part.
static void testLines() {
    Rng rng(77);
    for (int k = 0; k < 300; ++k) {
        Seed s = makeBaseSeed();
        for (auto& g : s.genome) g = float(rng.uniform());
        s.loopBars = 1 + k % 20;
        s.turns = k % 2 ? 8 : 0;
        s.voices[1].on = true;
        for (Part p : {Part::Bass, Part::Melody}) {
            Line l{p, 4, {}};
            for (int b = 0; b < 4; ++b)
                for (double at = 0; at < 4; at += 0.75) l.notes.push_back({b, at, rng.uniform() * 3, (p == Part::Bass ? 40 : 72) + rng.range(-6, 6), 0.7f});
            s.lines.push_back(l);
        }
        sanitise(s);
        for (int turn = 0; turn < 3; ++turn) {
            s.randomSeed = rng.next();
            const auto snap = buildSnapshot(s, Stage::Bluehen);
            int bass = 0, melody = 0;
            for (const auto& n : snap.notes) {
                if (n.part == Part::Bass) ++bass;
                if (n.part == Part::Melody) ++melody;
            }
            CHECK(bass >= s.loopBars * 4 && melody >= s.loopBars * 4);
            for (const auto& n : voices::composed(snap.arrangement, s.lines[1], 1.0, 1)) {
                const auto& c = snap.arrangement.chords[voices::chordAt(snap.arrangement, n.startBeat)];
                CHECK(voices::inKey(snap.arrangement, n.pitch) || voices::inChord(c.chord, n.pitch));
                if (std::abs(n.startBeat - std::round(n.startBeat)) < 0.01) CHECK(voices::inChord(c.chord, n.pitch));
                CHECK(n.startBeat + n.lengthBeats <= snap.loopLengthBeats + 1e-6);
            }
            CHECK(buildSnapshot(s, Stage::Keimen).notes.size() <= snap.notes.size());
        }
        const auto back = seedFromJsonText(toJson(s).dump());
        CHECK(back && back->lines.size() == 2 && toJson(*back).dump() == toJson(s).dump());
        s.parts = {false, true, false};
        for (const auto& n : buildSnapshot(s, Stage::Bluehen).notes) CHECK(n.part != Part::Bass && n.part != Part::Arp);
        s.lines.clear();
        s.parts = {true, true, true};
        for (float gate : {0.0f, 0.3f, 1.0f}) {
            s.voices[1].gate = gate;
            for (const auto& n : buildSnapshot(s, Stage::Bluehen).notes) CHECK(n.lengthBeats > 0.0);
        }
    }
}

// Key and chords come out of the notes of another instrument.
static void testListen() {
    int right = 0, all = 0;
    for (int key = 0; key < 12; ++key)
        for (int minor = 0; minor < 2; ++minor) {
            // I V vi IV and i VI III VII, bass and triads, twice
            const std::vector<std::vector<int>> song = minor ? std::vector<std::vector<int>>{{0, 3, 7}, {8, 0, 3}, {3, 7, 10}, {10, 2, 5}}
                                                             : std::vector<std::vector<int>>{{0, 4, 7}, {7, 11, 2}, {9, 0, 4}, {5, 9, 0}};
            std::vector<HeardNote> notes;
            for (int bar = 0; bar < 8; ++bar) {
                const auto& c = song[size_t(bar % 4)];
                for (int n : c) notes.push_back({60 + (key + n) % 12, bar * 4.0, 4.0});
                notes.push_back({36 + (key + c[0]) % 12, bar * 4.0, 4.0});
            }
            Seed s = makeBaseSeed();
            CHECK(hearHarmony(notes, s));
            CHECK(s.loopBars == 4 && s.composed.size() == 4);
            const auto p = buildSnapshot(s);
            ++all;
            bool same = true;
            for (int bar = 0; bar < 4; ++bar) {
                const auto& c = song[size_t(bar)];
                bool root = false;
                for (const auto& n : p.arrangement.notes)
                    if (n.part == Part::Bass && n.startBeat >= bar * 4.0 && n.startBeat < bar * 4.0 + 0.5 && n.pitch % 12 == (key + c[0]) % 12) root = true;
                same &= root;
            }
            right += same;
        }
    CHECK(right == all);
    Seed s = makeBaseSeed();
    CHECK(!hearHarmony({}, s) && !hearHarmony({{60, 0.0, 1.0}}, s));
    CHECK(hearHarmony({{60, 0.0, 1.0}, {60, 1.0, 1.0}, {60, 2.0, 1.0}, {60, 3.0, 1.0}, {60, 40.0, 1.0}, {61, 4000.0, 1.0}}, s));  // odd input stays in range
}

// Whatever the tracks come from: with drums they stand on the sixteenths, belong to the
// chord and never rub.
static void testAccord() {
    for (int k = 0; k < 600; ++k) {
        Seed s = makeBaseSeed();
        Rng rng(uint64_t(k) + 77);
        for (auto& g : s.genome) g = float(rng.uniform());
        s.loopBars = 4 + k % 13;
        s.randomSeed = rng.next();
        s.turns = k % 4 == 0 ? 8 : 0;
        s.kick.on = true;
        for (auto& v : s.voices) { v.on = rng.chance(0.8); v.density = float(rng.uniform()); v.feel = float(rng.uniform()); v.dice = rng.next(); }
        for (int lane = 0; lane < 6; ++lane) if (rng.chance(0.4)) s.sequences[size_t(lane)] = sequences::growId(rng.next());
        if (k % 3 == 0) {  // a line that knows neither chord nor grid
            Line l{Part::Melody, 2, {}};
            for (int i = 0; i < 14; ++i) l.notes.push_back({i % 2, 4.0 * rng.uniform(), 0.2 + 2.0 * rng.uniform(), 60 + int(24.0 * rng.uniform()), 0.8f});
            std::sort(l.notes.begin(), l.notes.end(), [](const LineNote& a, const LineNote& b) { return a.bar != b.bar ? a.bar < b.bar : a.at < b.at; });
            s.lines.push_back(l);
        }
        for (int st = 0; st < kNumStages; ++st) {
            const auto snap = buildSnapshot(s, Stage(st));
            const auto r = accord::measure(snap.notes, snap.arrangement, 0.0, snap.loopLengthBeats);
            CHECK(r.notes > 0 && r.late < 1e-9 && r.rub < 1e-9 && r.foreign < 1e-9);
            int low = 0;
            for (const auto& n : snap.notes) low += n.part != Part::Kick && n.part != Part::Bass && n.pitch < 48;
            CHECK(low == 0);
        }
    }
    // Written notes stay where they were put, the others make room.
    Seed s = makeBaseSeed();
    s.kick.on = true;
    s.voices[1].on = true;
    s.hand.push_back({0, Part::Melody, {{61, 0.1, 3.0, 0.8f}}});
    const auto snap = buildSnapshot(s, Stage::Bluehen);
    int mine = 0;
    for (const auto& n : snap.notes) {
        if (n.part == Part::Melody && n.startBeat < 4.0) { ++mine; CHECK(std::abs(n.startBeat - 0.1) < 1e-9); continue; }
        if (n.part != Part::Kick && n.startBeat < 3.0) CHECK(!accord::rubs(n.pitch, 61 + handKey(snap.arrangement.keyPc)));
    }
    CHECK(mine == 1);
}

// Hat, shaker and clap: in every phase, each on its own switch, and they listen to the song.
static void testDrums() {
    Seed s = makeBaseSeed();
    s.kick.on = true;
    auto count = [&](Stage st, int pitch) { int n = 0; for (const auto& x : buildSnapshot(s, st).notes) n += x.part == Part::Kick && x.pitch == pitch; return n; };
    for (int i = 0; i < kNumStages; ++i) {
        const Stage st = Stage(i);
        CHECK(count(st, kKickNote) == s.loopBars * 4);
        CHECK(count(st, kHatNote) >= s.loopBars * 3 && count(st, kShakerNote) > 0 && count(st, kClapNote) >= s.loopBars * 2);
    }
    CHECK(count(Stage::Bluehen, kHatNote) > count(Stage::Keimen, kHatNote) && count(Stage::Bluehen, kOpenHatNote) > 0);
    auto hats = [&] { std::vector<long> v; for (const auto& x : buildSnapshot(s, Stage::Bluehen).notes) if (x.part == Part::Kick && x.pitch == kHatNote) v.push_back(std::lround(x.startBeat * 96)); return v; };
    const auto was = hats();
    s.voices[1].on = true;
    s.genome[gene::ArpRate] = 0.5f;
    CHECK(hats() != was);  // another song, other hats
    s.stage(Stage::Bluehen).drums = 1 | 8;
    CHECK(count(Stage::Bluehen, kHatNote) == 0 && count(Stage::Bluehen, kShakerNote) == 0 && count(Stage::Bluehen, kClapNote) > 0 && count(Stage::Bluehen, kKickNote) > 0);
    s.drums[2].on = false;
    CHECK(count(Stage::Bluehen, kClapNote) == 0);
    s.hand.push_back({0, Part::Kick, {{kClapNote, 0.5, 0.25, 0.8f}, {kKickNote, 0.0, 0.25, 0.8f}, {17, 1.0, 0.25, 0.8f}}});
    CHECK(count(Stage::Bluehen, kClapNote) == 1 && count(Stage::Bluehen, kKickNote) == (s.loopBars - 1) * 4 + 2);
    const auto back = seedFromJson(toJson(s));
    CHECK(back && !back->drums[2].on && back->stage(Stage::Bluehen).drums == 9 && back->hand[0].notes.size() == 3 && !back->kick.keyed && back->kick.room == 0.0f);
    // A file from before the drums keeps its kick alone.
    auto old = toJson(s);
    auto kick = json::Value::object();
    kick["on"] = true;
    old["kick"] = std::move(kick);
    const auto was4 = seedFromJson(old);
    CHECK(was4 && was4->kick.on && !was4->drums[0].on && !was4->kick.keyed && was4->kick.room == 0.0f);
}

// Every sequence, listed or grown, in every lane, over chords that change inside the bar.
static void testSequences() {
    int odd = 0, first = 0, all = 0;
    std::vector<std::string> ids;
    for (const auto& q : sequences::list()) {
        ids.push_back(q.id);
        int steps = 0;
        for (const char* c = q.steps; *c; ++c) steps += *c != '!';
        CHECK(steps % 16 == 0 && steps <= 64);
        CHECK(int(std::count_if(sequences::list().begin(), sequences::list().end(), [&](const auto& x) { return std::string(x.id) == q.id; })) == 1);
    }
    for (uint64_t n = 1; n < 40; ++n) ids.push_back(sequences::growId(n * 7919));
    for (size_t k = 0; k < ids.size(); ++k)
        for (int lane = 0; lane < 6; ++lane) {
            Seed s = makeBaseSeed();
            s.randomSeed = k * 31;
            s.genome[gene::Key] = float(k % 12) / 12.0f + 0.01f;
            s.genome[gene::Scale] = float(k % 7) / 7.0f + 0.01f;
            s.turns = k % 3 ? 4 : 0;
            s.turnSeed = k;
            if (lane >= 3) s.voices[size_t(lane - 3)].on = true;
            s.sequences[size_t(lane)] = ids[k];
            sanitise(s);
            CHECK(s.sequences[size_t(lane)] == ids[k]);
            const auto snap = buildSnapshot(s, Stage::Wachsen);
            int notes = 0;
            for (const auto& n : snap.notes) {
                if (laneOf(n.part) != lane) continue;
                ++notes;
                if (n.pitch < 24 || n.pitch > 110) ++odd;
                if (n.lengthBeats >= 0.9 && !voices::inChord(snap.arrangement.chords[voices::chordAt(snap.arrangement, n.startBeat)].chord, n.pitch)) ++odd;
                if (!voices::inKey(snap.arrangement, n.pitch) && !voices::inChord(snap.arrangement.chords[voices::chordAt(snap.arrangement, n.startBeat)].chord, n.pitch)) ++odd;
            }
            ++all;
            first += notes > 0;
            CHECK(seedFromJson(toJson(s))->sequences[size_t(lane)] == ids[k]);
        }
    CHECK(odd == 0);
    CHECK(first == all);
    if (odd || first != all) std::printf("  sequences: %d odd notes, %d of %d play\n", odd, first, all);
}

int main() {
    testListen();
    testAccord();
    testDrums();
    testSequences();
    testLines();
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
