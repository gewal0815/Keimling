// Plain asserts, no test framework. Run: ctest or ./test_seed
#include "keimling/seed/SeedBank.h"
#include <keimling/Sequencer.h>

#include <clocale>
#include <cstdio>
#include <filesystem>
#include <set>

using namespace keimling;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static fs::path tempDir() {
    fs::path d = fs::temp_directory_path() / ("keimling_seed_test_" + generateUuid());
    fs::create_directories(d);
    return d;
}

static void testUuid() {
    std::set<std::string> seen;
    for (int i = 0; i < 2000; ++i) {
        auto u = generateUuid();
        CHECK(isValidUuid(u));
        CHECK(u[14] == '4');
        CHECK(u[19] == '8' || u[19] == '9' || u[19] == 'a' || u[19] == 'b');
        seen.insert(u);
    }
    CHECK(seen.size() == 2000);
    CHECK(!isValidUuid("../../etc/passwd"));
    CHECK(!isValidUuid(""));
}

static void testBaseSeed() {
    Seed s = makeBaseSeed();
    CHECK(isValidUuid(s.uuid));
    for (float g : s.genome) CHECK(g == 0.5f);
    CHECK(s.currentStage == Stage::Keimen);
    CHECK(s.stage(Stage::Keimen).density < s.stage(Stage::Wachsen).density);
    CHECK(s.stage(Stage::Wachsen).density < s.stage(Stage::Bluehen).density);
    s.stage(Stage::Bluehen).geneOffsets[0] = 0.8f;
    CHECK(s.genomeFor(Stage::Bluehen)[0] == 1.0f);  // clamped
    CHECK(s.genomeFor(Stage::Keimen)[0] == 0.5f);
}

static void testRoundTrip() {
    Seed s = makeBaseSeed("Test \"Sonnenblume\" äöü");
    s.genome[3] = 0.125f;
    s.randomSeed = 0xFEDCBA9876543210ull;
    s.currentStage = Stage::Wachsen;
    s.stage(Stage::Bluehen).lengthBars = 128;
    s.stage(Stage::Keimen).geneOffsets[23] = -0.25f;
    s.soundJson = "{\"name\":\"Klang\",\"genes\":{\"o1w\":0.5,\"f1c\":0.25}}";
    std::string err;
    auto back = seedFromJsonText(toJson(s).dump(), &err);
    CHECK(back.has_value());
    if (!back) { std::printf("  %s\n", err.c_str()); return; }
    CHECK(back->uuid == s.uuid);
    CHECK(back->name == s.name);
    {
        auto snd = json::parse(back->soundJson);
        CHECK(snd && snd->isObject());
        if (snd) CHECK(snd->find("genes") && snd->find("genes")->find("f1c") && snd->find("genes")->find("f1c")->asNumber() == 0.25);
    }
    CHECK(back->genome[3] == 0.125f);
    CHECK(back->randomSeed == s.randomSeed);
    CHECK(back->currentStage == Stage::Wachsen);
    CHECK(back->stage(Stage::Bluehen).lengthBars == 128);
    CHECK(back->stage(Stage::Keimen).geneOffsets[23] == -0.25f);
}

static void testIncompleteAndBadFiles() {
    // Only one stage and out-of-range values: must come back complete and clamped.
    auto s = seedFromJsonText(R"({"format":"keimling-seed","version":1,"name":"alt",
        "genome":[2,-1],"stages":[{"stage":"Wachsen","lengthBars":999,"swing":3}]})");
    CHECK(s.has_value());
    if (s) {
        CHECK(isValidUuid(s->uuid));
        CHECK(s->genome[0] == 1.0f && s->genome[1] == 0.0f && s->genome[2] == 0.5f);
        CHECK(s->stage(Stage::Wachsen).lengthBars == 128);
        CHECK(s->stage(Stage::Wachsen).swing == 0.5f);
        CHECK(s->stage(Stage::Keimen).lengthBars == baseStage(Stage::Keimen).lengthBars);
        CHECK(s->stage(Stage::Bluehen).density == baseStage(Stage::Bluehen).density);
    }
    CHECK(!seedFromJsonText("{"));
    CHECK(!seedFromJsonText(R"({"format":"other"})"));
    CHECK(!seedFromJsonText(R"({"format":"keimling-seed","version":99})"));
}

static void testStore() {
    fs::path dir = tempDir();
    SeedStore store(dir);
    Seed s = makeBaseSeed("Speicher");
    s.genome[7] = 0.9f;
    std::string err;
    CHECK(store.save(s, &err));
    CHECK(fs::exists(dir / (s.uuid + ".json")));
    CHECK(!fs::exists(dir / (s.uuid + ".json.tmp")));
    auto loaded = store.load(s.uuid, &err);
    CHECK(loaded && loaded->genome[7] == 0.9f && loaded->name == "Speicher");
    s.name = "Umbenannt";
    CHECK(store.save(s));  // overwrite existing file
    CHECK(store.load(s.uuid)->name == "Umbenannt");
    { std::ofstream(dir / (generateUuid() + ".json")) << "kaputt"; }  // broken file is skipped
    CHECK(store.list().size() == 1);
    CHECK(!store.load("../x"));
    CHECK(!store.load(generateUuid()));
    CHECK(store.remove(s.uuid));
    CHECK(store.list().empty());
    fs::remove_all(dir);
}

static void testBankAndClock() {
    fs::path dir = tempDir();
    SeedBank bank{SeedStore(dir)};
    for (int i = 0; i < kNumSeedSlots; ++i) {
        CHECK(bank.seed(i).genome[0] == 0.5f);
        CHECK(bank.seed(i).currentStage == Stage::Keimen);
    }
    bank.seed(2).genome[0] = 0.1f;
    CHECK(bank.saveSlot(2));
    std::string id = bank.seed(2).uuid;

    SeedBank fresh{SeedStore(dir)};  // "startup": base values again
    CHECK(fresh.seed(2).genome[0] == 0.5f);
    CHECK(fresh.loadIntoSlot(5, id));
    CHECK(fresh.seed(5).genome[0] == 0.1f && fresh.seed(5).uuid == id);

    // DAW state round trip
    fresh.setActiveSlot(5);
    SeedBank restored{SeedStore(dir)};
    CHECK(restored.setState(fresh.getState()));
    CHECK(restored.activeSlot() == 5 && restored.seed(5).uuid == id);
    CHECK(!restored.setState("garbage") && restored.seed(5).genome[0] == 0.5f);

    // Clock: Keimen 8 bars -> Wachsen 16 -> Wuchern 8 -> Bluehen 16 -> Welken 8 -> Keimen
    Seed s = makeBaseSeed();
    StageClock c;
    int changes = 0;
    for (int bar = 0; bar < 8 + 16 + 8 + 16 + 8; ++bar) changes += c.onBarEnd(s);
    CHECK(changes == 5 && s.currentStage == Stage::Keimen);
    s.loopStages = false;
    for (int bar = 0; bar < 100; ++bar) c.onBarEnd(s);
    CHECK(s.currentStage == Stage::Welken);
    fs::remove_all(dir);
}

static void testGermanLocale() {
    // Decimal comma locales must not break files. Skip silently if not installed.
    if (!std::setlocale(LC_NUMERIC, "de_DE.UTF-8") && !std::setlocale(LC_NUMERIC, "German_Germany.1252")) {
        std::printf("(de locale not installed, locale test skipped)\n");
        return;
    }
    Seed s = makeBaseSeed();
    s.genome[0] = 0.25f;
    std::string text = toJson(s).dump();
    CHECK(text.find("0,25") == std::string::npos);
    auto back = seedFromJsonText(text);
    CHECK(back && back->genome[0] == 0.25f);
    std::setlocale(LC_NUMERIC, "C");
}

static void testVersion2Fields() {
    Seed s = makeBaseSeed("Zwei");
    s.progression = progressionIndex("jazz");
    s.fixedChords = {{3, 8, 4, 10}, {0, 0, 0, 8}, {3, 8, 5, 9}, {200, 0, 0, 0}, {1, 0, 9, 0}};
    s.layerSounds = {"Sub-Bass", "", "Harfe"};
    sanitise(s);
    CHECK(s.fixedChords.size() == 2);                       // out of range dropped, same place: last one wins
    CHECK(s.fixedChords[1].degree == 5 && s.fixedChords[1].typeIndex == 9);
    auto t = seedFromJsonText(toJson(s).dump(2));
    CHECK(t.has_value());
    CHECK(t->progression == s.progression && t->stableChords && t->layerSounds == s.layerSounds);
    CHECK(t->fixedChords.size() == 2 && t->fixedChords[1].bar == 3 && t->fixedChords[1].pos == 8 && t->fixedChords[1].typeIndex == 9);

    // A written progression: one chord per bar, a broken one is dropped as a whole.
    CHECK(t->composed.empty());
    s.composed = {{0, 0, 0, 0}, {7, 1, 5, 1}, {2, 0, 3, 0}};
    sanitise(s);
    CHECK(s.composed.size() == 3 && s.composed[1].bar == 1 && s.composed[1].pos == 0);
    t = seedFromJsonText(toJson(s).dump());
    CHECK(t && t->composed.size() == 3 && t->composed[1].degree == 5 && t->composed[1].typeIndex == 1);
    s.stableChords = s.phrased = true;
    s.fixedChords.clear();
    s.loopBars = 7;
    const auto written = buildSnapshot(s, Stage::Keimen).arrangement.chords;
    CHECK(written.size() == 7 && written[3].chord.degree == 0 && written[4].chord.degree == 5 && written[5].chord.degree == 3);
    // More chords in a bar: kept in their bar, out of order or a wrong place becomes a bar of its own.
    s.composed = {{0, 0, 0, 0}, {0, 6, 3, 0}, {0, 12, 4, 0}, {1, 0, 5, 1}};
    sanitise(s);
    CHECK(s.composed.size() == 4 && s.composed[2].bar == 0 && s.composed[2].pos == 12 && s.composed[3].bar == 1);
    t = seedFromJsonText(toJson(s).dump());
    CHECK(t && t->composed.size() == 4 && t->composed[1].pos == 6);
    const auto inside = buildSnapshot(s, Stage::Keimen).arrangement.chords;
    CHECK(inside.size() == 7 + 2 * 4 && inside[1].startBeat == 1.5 && inside[1].chord.degree == 3 && inside[4].bar == 2);
    s.composed.resize(3);
    s.composed = {{0, 0, 0, 0}, {1, 0, 5, 1}, {2, 0, 3, 0}};
    s.composed[2].degree = 9;
    sanitise(s);
    CHECK(s.composed.empty());

    // Version 1: the last 8 genes had no effect, so they are neutral now, and the chords stay as they were.
    auto old = seedFromJsonText(R"({"format":"keimling-seed","version":1,"genome":[0.1,0.2,0.3,0.4,0.5,0.6,0.7,0.8,0.9,1,0,0.1,0.2,0.3,0.4,0.5,0.9,0.9,0.9,0.9,0.9,0.9,0.9,0.9]})");
    CHECK(old.has_value() && !old->stableChords && old->genome[16] == 0.5f && old->genome[23] == 0.5f && old->genome[9] == 1.0f);
}

int main() {
    testVersion2Fields();
    testUuid();
    testBaseSeed();
    testRoundTrip();
    testIncompleteAndBadFiles();
    testStore();
    testBankAndClock();
    testGermanLocale();
    std::printf(failures ? "%d failure(s)\n" : "all seed tests passed\n", failures);
    return failures ? 1 : 0;
}
