// Keimling seed: one strain (24-gene genome) with its three growth stages,
// play settings, base values and JSON (de)serialisation.
// Header-only, C++17, no dependencies. Reuses keimling::Genome from ChordEngine.h.
//
// [ANNAHME] markers flag guesses that must be checked against the real plugin.
#pragma once

#include "../Arranger.h"  // Genome, kNumGenes, kMinBars, kMaxBars
#include "Json.h"
#include "Uuid.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <optional>
#include <string>
#include <vector>

namespace keimling {

// [ANNAHME] The three stages of a seed: germinate -> grow -> bloom.
enum class Stage : int { Keimen = 0, Wachsen = 1, Bluehen = 2 };
constexpr int kNumStages = 3;
constexpr int kSeedFormatVersion = 2;

inline const char* stageName(Stage s) {
    switch (s) {
        case Stage::Keimen: return "Keimen";
        case Stage::Wachsen: return "Wachsen";
        case Stage::Bluehen: return "Bluehen";
    }
    return "?";
}

// Per-stage settings. Every field has a fixed range; sanitise() clamps to it.
// [ANNAHME] The concrete parameter set ("more settings") is a first proposal.
struct StageSettings {
    int lengthBars = 8;            // 1..128, how long the stage plays before the next one
    float density = 0.5f;          // 0..1, how many notes/chords are played
    float velocity = 0.7f;         // 0..1, overall loudness
    int octaveShift = 0;           // -2..+2
    float swing = 0.0f;            // 0..0.5
    float mutationRate = 0.05f;    // 0..1, how much genes drift on each loop
    float attackMs = 10.0f;        // 0..2000
    float releaseMs = 300.0f;      // 0..5000
    float brightness = 0.5f;       // 0..1, filter/tone colour
    float chordComplexity = 0.5f;  // 0..1, triads -> 7ths -> 9ths
    // Added to the seed's genome while this stage plays (result clamped to 0..1).
    std::array<float, kNumGenes> geneOffsets{};  // each -1..+1, default 0
};

struct Seed {
    std::string uuid;                 // set on creation, stable across save/load
    std::string name = "Neuer Keimling";
    std::string strain = "Basis";     // [ANNAHME] strain/variety label
    Genome genome{};                  // 24 genes, 0..1
    std::array<StageSettings, kNumStages> stages{};
    Stage currentStage = Stage::Keimen;
    bool autoAdvance = true;          // move to the next stage after lengthBars
    bool loopStages = true;           // after Bluehen start again at Keimen
    int loopBars = 8;                 // bar selector 1..128 (matches ArrangerSettings::bars)
    uint64_t randomSeed = 0;          // for the arranger's "Randomise"
    int progression = 0;              // index into progressions(), saved by its id
    std::vector<FixedChord> fixedChords;  // chosen or locked chords, survive a new variation
    // See ArrangerSettings::stable. Seeds saved by version 1 keep the old way so
    // they sound as before; the next "new variation" switches them over.
    bool stableChords = true;
    // See ArrangerSettings::phrased. Files without it keep their chords until the next new variation.
    bool phrased = true;
    std::vector<FixedChord> composed;     // a written progression, see ArrangerSettings::composed
    // Chord changes inside the bar, see ArrangerSettings::turns.
    int turns = 0;
    float turnAmount = 0.5f;
    uint64_t turnSeed = 0;
    int quantize = 0;                     // index into quantizeGrids(), saved by its id
    // Sound per layer (bass, pad, arp): name of a factory sound, "" = the seed's own DNA sound.
    std::array<std::string, 3> layerSounds;
    int64_t createdAt = 0;            // unix seconds
    int64_t modifiedAt = 0;
    // Sound of this seed (the plugin's 63-gene sound seed) as JSON text. Opaque
    // here so the engine stays independent of the synth. Empty = synth defaults.
    std::string soundJson;

    StageSettings& stage(Stage s) { return stages[size_t(s)]; }
    const StageSettings& stage(Stage s) const { return stages[size_t(s)]; }

    // Genome as heard in the given stage: base genome + stage offsets, clamped.
    Genome genomeFor(Stage s) const {
        Genome g = genome;
        const auto& off = stage(s).geneOffsets;
        for (size_t i = 0; i < g.size(); ++i) g[i] = std::clamp(g[i] + off[i], 0.0f, 1.0f);
        return g;
    }

    static Stage nextStage(Stage s) { return Stage((int(s) + 1) % kNumStages); }
};

// The note values of the quantize list: straight, triplet and dotted. Index 0 = off.
struct QuantizeGrid { std::string id; double beats; };
inline const std::vector<QuantizeGrid>& quantizeGrids() {
    static const std::vector<QuantizeGrid> list = [] {
        std::vector<QuantizeGrid> g{{"", 0.0}};
        for (const auto& [mark, scale] : {std::pair<const char*, double>{"", 1.0}, {"T", 2.0 / 3.0}, {".", 1.5}})
            for (int n = 1; n <= 128; n *= 2) g.push_back({"1/" + std::to_string(n) + mark, 4.0 / n * scale});
        return g;
    }();
    return list;
}
inline int quantizeIndex(const std::string& id) {
    const auto& g = quantizeGrids();
    for (size_t i = 0; i < g.size(); ++i) if (g[i].id == id) return int(i);
    return 0;
}

namespace seed_detail {
inline float clampf(float v, float lo, float hi) { return std::isfinite(v) ? std::clamp(v, lo, hi) : lo; }
inline int64_t nowSeconds() { return int64_t(std::time(nullptr)); }
}  // namespace seed_detail

// Base values for each stage. [ANNAHME] Keimen is sparse and soft, Wachsen is
// medium, Bluehen is full and bright. Tune by ear.
inline StageSettings baseStage(Stage s) {
    StageSettings st;
    switch (s) {
        case Stage::Keimen:
            st.lengthBars = 8;  st.density = 0.25f; st.velocity = 0.55f; st.octaveShift = -1;
            st.swing = 0.0f;    st.mutationRate = 0.02f; st.attackMs = 120.0f; st.releaseMs = 800.0f;
            st.brightness = 0.3f; st.chordComplexity = 0.2f;
            break;
        case Stage::Wachsen:
            st.lengthBars = 16; st.density = 0.5f;  st.velocity = 0.7f;  st.octaveShift = 0;
            st.swing = 0.08f;   st.mutationRate = 0.05f; st.attackMs = 30.0f;  st.releaseMs = 400.0f;
            st.brightness = 0.5f; st.chordComplexity = 0.5f;
            break;
        case Stage::Bluehen:
            st.lengthBars = 16; st.density = 0.8f;  st.velocity = 0.85f; st.octaveShift = 1;
            st.swing = 0.12f;   st.mutationRate = 0.1f;  st.attackMs = 5.0f;   st.releaseMs = 250.0f;
            st.brightness = 0.8f; st.chordComplexity = 0.8f;
            break;
    }
    return st;
}

// A fresh seed with base values: all genes 0.5, the three base stages, new UUID.
inline Seed makeBaseSeed(const std::string& name = "Neuer Keimling") {
    Seed s;
    s.uuid = generateUuid();
    s.name = name;
    s.genome.fill(0.5f);
    for (int i = 0; i < kNumStages; ++i) s.stages[size_t(i)] = baseStage(Stage(i));
    s.createdAt = s.modifiedAt = seed_detail::nowSeconds();
    return s;
}

// Clamps every value into range and repairs a missing/invalid UUID, so a seed
// is always complete and playable (also after loading an edited file).
inline void sanitise(Seed& s) {
    using seed_detail::clampf;
    if (!isValidUuid(s.uuid)) s.uuid = generateUuid();
    for (char& c : s.uuid) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (s.name.empty()) s.name = "Keimling";
    for (float& g : s.genome) g = clampf(g, 0.0f, 1.0f);
    for (auto& st : s.stages) {
        st.lengthBars = std::clamp(st.lengthBars, kMinBars, kMaxBars);
        st.density = clampf(st.density, 0.0f, 1.0f);
        st.velocity = clampf(st.velocity, 0.0f, 1.0f);
        st.octaveShift = std::clamp(st.octaveShift, -2, 2);
        st.swing = clampf(st.swing, 0.0f, 0.5f);
        st.mutationRate = clampf(st.mutationRate, 0.0f, 1.0f);
        st.attackMs = clampf(st.attackMs, 0.0f, 2000.0f);
        st.releaseMs = clampf(st.releaseMs, 0.0f, 5000.0f);
        st.brightness = clampf(st.brightness, 0.0f, 1.0f);
        st.chordComplexity = clampf(st.chordComplexity, 0.0f, 1.0f);
        for (float& o : st.geneOffsets) o = clampf(o, -1.0f, 1.0f);
    }
    int cs = std::clamp(int(s.currentStage), 0, kNumStages - 1);
    s.currentStage = Stage(cs);
    s.loopBars = std::clamp(s.loopBars, kMinBars, kMaxBars);
    s.progression = std::clamp(s.progression, 0, int(progressions().size()) - 1);
    // One entry per place, sorted; places outside the loop are kept for when it grows again.
    std::vector<FixedChord> f;
    for (const auto& c : s.fixedChords) {
        if (c.bar < 0 || c.bar >= kMaxBars || c.pos < 0 || c.pos > 15 || c.degree < 0 || c.degree > 6) continue;
        if (c.typeIndex < 0 || c.typeIndex >= int(chordTypes().size())) continue;
        f.erase(std::remove_if(f.begin(), f.end(), [&](const FixedChord& x) { return x.bar == c.bar && x.pos == c.pos; }), f.end());
        f.push_back(c);
    }
    std::sort(f.begin(), f.end(), [](const FixedChord& a, const FixedChord& b) { return a.bar * 16 + a.pos < b.bar * 16 + b.pos; });
    s.fixedChords = std::move(f);
    s.turns = turnGrid(s.turns);
    s.turnAmount = clampf(s.turnAmount, 0.0f, 1.0f);
    s.quantize = std::clamp(s.quantize, 0, int(quantizeGrids().size()) - 1);
    // A written progression has a chord on the one of every bar without gaps. What stands
    // behind it in the same bar comes in order.
    int bar = -1, pos = 0;
    for (size_t i = 0; i < s.composed.size(); ++i) {
        auto& c = s.composed[i];
        const bool inside = i > 0 && c.pos > pos && c.pos < 16 && c.bar == s.composed[i - 1].bar;
        if (inside) pos = c.pos;
        else { ++bar; pos = c.pos = 0; }
        if (bar >= kMaxBars) { s.composed.resize(i); break; }
        if (c.degree < 0 || c.degree > 6 || c.typeIndex < 0 || c.typeIndex >= int(chordTypes().size())) { s.composed.clear(); break; }
    }
    bar = -1;  // numbered afterwards, the old number was still needed above
    for (auto& c : s.composed) c.bar = c.pos == 0 ? ++bar : bar;
}

// ---------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------
namespace seed_detail {
inline json::Value floats(const float* v, int n) {
    auto a = json::Value::array();
    for (int i = 0; i < n; ++i) a.push(double(v[i]));
    return a;
}
// Missing keys keep the value already in `out` (the base value) -> forward compatible.
inline void readFloats(const json::Value* a, float* out, int n) {
    if (!a || !a->isArray()) return;
    int i = 0;
    for (const auto& v : a->items()) {
        if (i >= n) break;
        out[i] = float(v.asNumber(out[i]));
        ++i;
    }
}
inline void readF(const json::Value& o, const char* k, float& out) { if (auto* v = o.find(k)) out = float(v->asNumber(out)); }
inline void readI(const json::Value& o, const char* k, int& out) { if (auto* v = o.find(k)) out = int(std::lround(v->asNumber(out))); }
inline void readB(const json::Value& o, const char* k, bool& out) { if (auto* v = o.find(k)) out = v->asBool(out); }
inline void readS(const json::Value& o, const char* k, std::string& out) { if (auto* v = o.find(k); v && v->isString()) out = v->asString(); }
inline void readI64(const json::Value& o, const char* k, int64_t& out) { if (auto* v = o.find(k)) out = int64_t(v->asNumber(double(out))); }
}  // namespace seed_detail

inline json::Value toJson(const Seed& s) {
    using namespace seed_detail;
    auto o = json::Value::object();
    o["format"] = "keimling-seed";
    o["version"] = kSeedFormatVersion;
    o["uuid"] = s.uuid;
    o["name"] = s.name;
    o["strain"] = s.strain;
    o["genome"] = floats(s.genome.data(), kNumGenes);
    o["currentStage"] = stageName(s.currentStage);
    o["autoAdvance"] = s.autoAdvance;
    o["loopStages"] = s.loopStages;
    o["loopBars"] = s.loopBars;
    // uint64 does not fit a JSON double exactly -> store as hex string.
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(s.randomSeed));
    o["randomSeed"] = std::string(buf);
    o["progression"] = progressions()[size_t(std::clamp(s.progression, 0, int(progressions().size()) - 1))].id;
    o["stableChords"] = s.stableChords;
    o["phrased"] = s.phrased;
    auto chords = [](const std::vector<FixedChord>& list) {
        auto out = json::Value::array();
        for (const auto& c : list) {
            auto j = json::Value::object();
            j["bar"] = c.bar;
            j["half"] = c.pos >= 8 ? 1 : 0;
            if (c.pos % 8) j["pos"] = c.pos;
            j["degree"] = c.degree;
            j["type"] = chordTypes()[size_t(std::clamp(c.typeIndex, 0, int(chordTypes().size()) - 1))].suffix;
            out.push(std::move(j));
        }
        return out;
    };
    o["fixedChords"] = chords(s.fixedChords);
    if (!s.composed.empty()) o["composedChords"] = chords(s.composed);
    if (s.turns) {
        std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(s.turnSeed));
        o["chordChange"] = s.turns;
        o["chordChangeAmount"] = double(s.turnAmount);
        o["chordChangeSeed"] = std::string(buf);
    }
    if (s.quantize) o["quantize"] = quantizeGrids()[size_t(s.quantize)].id;
    auto ls = json::Value::array();
    for (const auto& n : s.layerSounds) ls.push(n);
    o["layerSounds"] = std::move(ls);
    o["createdAt"] = double(s.createdAt);
    o["modifiedAt"] = double(s.modifiedAt);
    auto stages = json::Value::array();
    for (int i = 0; i < kNumStages; ++i) {
        const auto& st = s.stages[size_t(i)];
        auto j = json::Value::object();
        j["stage"] = stageName(Stage(i));
        j["lengthBars"] = st.lengthBars;
        j["density"] = double(st.density);
        j["velocity"] = double(st.velocity);
        j["octaveShift"] = st.octaveShift;
        j["swing"] = double(st.swing);
        j["mutationRate"] = double(st.mutationRate);
        j["attackMs"] = double(st.attackMs);
        j["releaseMs"] = double(st.releaseMs);
        j["brightness"] = double(st.brightness);
        j["chordComplexity"] = double(st.chordComplexity);
        j["geneOffsets"] = floats(st.geneOffsets.data(), kNumGenes);
        stages.push(std::move(j));
    }
    o["stages"] = std::move(stages);
    if (!s.soundJson.empty())
        if (auto snd = json::parse(s.soundJson); snd && snd->isObject()) o["sound"] = std::move(*snd);
    return o;
}

// Builds a complete seed from JSON. Anything missing falls back to the base
// values, so older or hand-edited files still load with all 3 stages.
inline std::optional<Seed> seedFromJson(const json::Value& o, std::string* error = nullptr) {
    using namespace seed_detail;
    auto failWith = [&](const char* m) -> std::optional<Seed> { if (error) *error = m; return std::nullopt; };
    if (!o.isObject()) return failWith("not an object");
    if (auto* f = o.find("format"); !f || f->asString() != "keimling-seed") return failWith("not a keimling seed");
    if (auto* v = o.find("version"); v && v->asNumber() > kSeedFormatVersion) return failWith("seed file is from a newer version");

    Seed s = makeBaseSeed();
    std::string newUuid = s.uuid;
    s.uuid.clear();
    readS(o, "uuid", s.uuid);
    readS(o, "name", s.name);
    readS(o, "strain", s.strain);
    readFloats(o.find("genome"), s.genome.data(), kNumGenes);
    if (auto* cs = o.find("currentStage"); cs && cs->isString())
        for (int i = 0; i < kNumStages; ++i)
            if (cs->asString() == stageName(Stage(i))) s.currentStage = Stage(i);
    readB(o, "autoAdvance", s.autoAdvance);
    readB(o, "loopStages", s.loopStages);
    readI(o, "loopBars", s.loopBars);
    if (auto* r = o.find("randomSeed"); r && r->isString())
        s.randomSeed = std::strtoull(r->asString().c_str(), nullptr, 16);
    if (auto* v = o.find("version"); !v || v->asNumber() < 2) {
        for (size_t i = gene::PadRhythm; i < size_t(kNumGenes); ++i) s.genome[i] = 0.5f;  // had no effect in version 1
        s.stableChords = false;
    }
    readB(o, "stableChords", s.stableChords);
    s.phrased = false;
    readB(o, "phrased", s.phrased);
    if (auto* p = o.find("progression"); p && p->isString()) s.progression = progressionIndex(p->asString());
    auto readChords = [&o](const char* key, std::vector<FixedChord>& out) {
        auto* arr = o.find(key);
        if (!arr || !arr->isArray()) return;
        for (const auto& j : arr->items()) {
            if (!j.isObject()) continue;
            FixedChord c;
            readI(j, "bar", c.bar);
            readI(j, "half", c.pos);
            c.pos *= 8;
            readI(j, "pos", c.pos);
            readI(j, "degree", c.degree);
            std::string type;
            readS(j, "type", type);
            c.typeIndex = -1;  // unknown type: dropped by sanitise()
            for (size_t t = 0; t < chordTypes().size(); ++t) if (type == chordTypes()[t].suffix) c.typeIndex = int(t);
            out.push_back(c);
        }
    };
    readChords("fixedChords", s.fixedChords);
    readChords("composedChords", s.composed);
    readI(o, "chordChange", s.turns);
    readF(o, "chordChangeAmount", s.turnAmount);
    if (auto* r = o.find("chordChangeSeed"); r && r->isString()) s.turnSeed = std::strtoull(r->asString().c_str(), nullptr, 16);
    if (auto* q = o.find("quantize"); q && q->isString()) s.quantize = quantizeIndex(q->asString());
    if (auto* arr = o.find("layerSounds"); arr && arr->isArray()) {
        size_t i = 0;
        for (const auto& n : arr->items()) {
            if (i >= s.layerSounds.size()) break;
            if (n.isString()) s.layerSounds[i] = n.asString();
            ++i;
        }
    }
    readI64(o, "createdAt", s.createdAt);
    readI64(o, "modifiedAt", s.modifiedAt);
    if (auto* arr = o.find("stages"); arr && arr->isArray()) {
        int idx = 0;
        for (const auto& j : arr->items()) {
            int i = idx++;
            if (auto* n = j.find("stage"); n && n->isString())  // match by name if present
                for (int k = 0; k < kNumStages; ++k)
                    if (n->asString() == stageName(Stage(k))) i = k;
            if (i < 0 || i >= kNumStages || !j.isObject()) continue;
            auto& st = s.stages[size_t(i)];
            readI(j, "lengthBars", st.lengthBars);
            readF(j, "density", st.density);
            readF(j, "velocity", st.velocity);
            readI(j, "octaveShift", st.octaveShift);
            readF(j, "swing", st.swing);
            readF(j, "mutationRate", st.mutationRate);
            readF(j, "attackMs", st.attackMs);
            readF(j, "releaseMs", st.releaseMs);
            readF(j, "brightness", st.brightness);
            readF(j, "chordComplexity", st.chordComplexity);
            readFloats(j.find("geneOffsets"), st.geneOffsets.data(), kNumGenes);
        }
    }
    if (auto* snd = o.find("sound"); snd && snd->isObject()) s.soundJson = snd->dump(0);
    if (!isValidUuid(s.uuid)) s.uuid = newUuid;
    sanitise(s);
    return s;
}

inline std::optional<Seed> seedFromJsonText(const std::string& text, std::string* error = nullptr) {
    auto v = json::parse(text, error);
    if (!v) return std::nullopt;
    return seedFromJson(*v, error);
}

}  // namespace keimling
