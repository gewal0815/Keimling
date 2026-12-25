// Keimling seed: one strain (24-gene genome) with its growth stages,
// play settings, base values and JSON (de)serialisation.
// Header-only, C++17, no dependencies. Reuses keimling::Genome from ChordEngine.h.
//
// [ANNAHME] markers flag guesses that must be checked against the real plugin.
#pragma once

#include "../Drums.h"
#include "../Sequences.h"
#include "../Voices.h"  // Genome, kNumGenes, kMinBars, kMaxBars, VoiceSettings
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

// The stages of a seed. The numbers are fixed (files, host parameter); they grow in the
// order of kStageOrder: germinate, grow, grow rampant, bloom, wilt.
enum class Stage : int { Keimen = 0, Wachsen = 1, Bluehen = 2, Wuchern = 3, Welken = 4 };
constexpr int kNumStages = 5;
constexpr std::array<int, kNumStages> kStageOrder{0, 1, 3, 2, 4};
constexpr int kSeedFormatVersion = 2;

inline const char* stageName(Stage s) {
    switch (s) {
        case Stage::Keimen: return "Keimen";
        case Stage::Wachsen: return "Wachsen";
        case Stage::Bluehen: return "Bluehen";
        case Stage::Wuchern: return "Wuchern";
        case Stage::Welken: return "Welken";
    }
    return "?";
}

// Per-stage settings. Every field has a fixed range; sanitise() clamps to it.
// [ANNAHME] The concrete parameter set ("more settings") is a first proposal.
struct StageSettings {
    bool on = true;                // takes part when the stages follow each other
    int lanes = kAllLanes;         // bit per lane (Voices.h): who plays in this stage
    int drums = 15;                // bit 0 kick, 1 hat, 2 shaker, 3 clap: which drums play in this stage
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

// Notes written by hand: they take the place of what one part would play in one bar.
struct HandNote {
    int pitch;          // from the key note (-6..+5 around C), so that it follows the key
    double at, length;  // beats in the bar
    float velocity;     // 0..1, before the loudness of the stage
};
struct HandPart { int bar; Part part; std::vector<HandNote> notes; };

struct Kick {
    bool on = false;
    std::string sample = "909-klassisch";
    float level = 0.8f;    // 0..1
    float tune = 0.0f;     // -12..+12 semitones
    float decay = 1.0f;    // 0..1, 1 = as recorded
    bool keyed = false;    // tuned to the key of the song; off = the sample as it is
    float room = 0.0f;     // 0..1, how far the other parts step back for a moment when it hits
};

struct Seed {
    std::string uuid;                 // set on creation, stable across save/load
    std::string name = "Neuer Keimling";
    std::string strain = "Basis";     // [ANNAHME] strain/variety label
    Genome genome{};                  // 24 genes, 0..1
    std::array<StageSettings, kNumStages> stages{};
    Stage currentStage = Stage::Keimen;
    bool autoAdvance = true;          // move to the next stage after lengthBars
    bool loopStages = true;           // after the last stage start again at the first
    bool phaseShuffle = false;        // the order is thrown, see Phases.h
    uint64_t phaseSeed = 0;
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
    std::array<float, 3> trim{1.0f, 1.0f, 1.0f};  // 0.3..1.6, balance of bass, pad and arpeggio after listening
    std::array<bool, 3> parts{true, true, true};   // do bass, pad and arpeggio play at all?
    std::array<VoiceSettings, kNumVoices> voices;  // Harmony, Melody, Arp2
    std::vector<Line> lines;                       // composed lines take the place of what a part would play
    Kick kick;                                     // on = the drum lane plays
    std::array<DrumPiece, kNumDrums> drums;        // hat, shaker, clap
    // Per lane an id from Sequences.h, "" = the part plays in its own way. A composed line goes before it.
    std::array<std::string, 6> sequences;
    std::vector<HandPart> hand;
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

    // The next stage in growing order that is switched on.
    Stage nextStage(Stage s) const {
        size_t i = size_t(std::find(kStageOrder.begin(), kStageOrder.end(), int(s)) - kStageOrder.begin());
        for (int k = 0; k < kNumStages; ++k) {
            i = (i + 1) % kStageOrder.size();
            if (stages[size_t(kStageOrder[i])].on) return Stage(kStageOrder[i]);
        }
        return s;
    }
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

// Base values for each stage. [ANNAHME] Keimen is sparse and soft, Wachsen is medium,
// Wuchern pushes on, Bluehen is full and bright, Welken lets go. Tune by ear.
inline StageSettings baseStage(Stage s) {
    StageSettings st;
    switch (s) {
        case Stage::Keimen:
            st.lengthBars = 8;  st.density = 0.25f; st.velocity = 0.55f; st.octaveShift = 0;
            st.swing = 0.0f;    st.mutationRate = 0.02f; st.attackMs = 120.0f; st.releaseMs = 800.0f;
            st.brightness = 0.3f; st.chordComplexity = 0.2f;
            break;
        case Stage::Wachsen:
            st.lengthBars = 16; st.density = 0.5f;  st.velocity = 0.7f;  st.octaveShift = 0;
            st.swing = 0.0f;   st.mutationRate = 0.05f; st.attackMs = 30.0f;  st.releaseMs = 400.0f;
            st.brightness = 0.5f; st.chordComplexity = 0.5f;
            break;
        case Stage::Bluehen:
            st.lengthBars = 16; st.density = 0.8f;  st.velocity = 0.85f; st.octaveShift = 0;
            st.swing = 0.0f;   st.mutationRate = 0.1f;  st.attackMs = 5.0f;   st.releaseMs = 250.0f;
            st.brightness = 0.8f; st.chordComplexity = 0.8f;
            break;
        case Stage::Wuchern:
            st.lengthBars = 8;  st.density = 0.65f; st.velocity = 0.78f; st.octaveShift = 0;
            st.swing = 0.0f;    st.mutationRate = 0.07f; st.attackMs = 15.0f;  st.releaseMs = 320.0f;
            st.brightness = 0.65f; st.chordComplexity = 0.65f;
            break;
        case Stage::Welken:
            st.lengthBars = 8;  st.density = 0.3f;  st.velocity = 0.6f;  st.octaveShift = 0;
            st.swing = 0.0f;   st.mutationRate = 0.03f; st.attackMs = 80.0f;  st.releaseMs = 900.0f;
            st.brightness = 0.35f; st.chordComplexity = 0.6f;
            break;
    }
    return st;
}

// A fresh seed with base values: all genes 0.5, the base stages, new UUID.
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
        st.lanes &= kAllLanes;
        st.drums &= 15;
    }
    if (std::none_of(s.stages.begin(), s.stages.end(), [](const auto& st) { return st.on; })) s.stages[0].on = true;
    for (auto& v : s.voices) {
        v.level = clampf(v.level, 0.0f, 1.0f);
        v.density = clampf(v.density, 0.0f, 1.0f);
        v.feel = clampf(v.feel, 0.0f, 1.0f);
        v.gate = clampf(v.gate, 0.0f, 1.0f);
        v.octave = std::clamp(v.octave, -2, 2);
    }
    for (auto& t : s.trim) t = clampf(t, 0.3f, 1.6f);
    s.kick.level = clampf(s.kick.level, 0.0f, 1.0f);
    s.kick.tune = clampf(s.kick.tune, -12.0f, 12.0f);
    s.kick.decay = clampf(s.kick.decay, 0.0f, 1.0f);
    s.kick.room = clampf(s.kick.room, 0.0f, 1.0f);
    for (auto& d : s.drums) {
        d.level = clampf(d.level, 0.0f, 1.0f);
        d.density = clampf(d.density, 0.0f, 1.0f);
    }
    for (auto& q : s.sequences) if (!sequences::known(q)) q.clear();
    std::vector<Line> lines;
    for (auto& l : s.lines) {
        if (!canHaveLine(l.part) || l.notes.empty()) continue;
        l.bars = std::clamp(l.bars, 1, 32);
        if (l.notes.size() > 1024) l.notes.resize(1024);
        for (auto& n : l.notes) {
            n.bar = std::clamp(n.bar, 0, l.bars - 1);
            n.pitch = std::clamp(n.pitch, 0, 127);
            n.at = std::isfinite(n.at) ? std::clamp(n.at, 0.0, 3.99) : 0.0;
            n.length = std::isfinite(n.length) ? std::clamp(n.length, 0.05, 16.0) : 0.25;
            n.velocity = clampf(n.velocity, 0.01f, 1.0f);
        }
        std::stable_sort(l.notes.begin(), l.notes.end(), [](const LineNote& x, const LineNote& y) { return x.bar * 4.0 + x.at < y.bar * 4.0 + y.at; });
        lines.erase(std::remove_if(lines.begin(), lines.end(), [&](const Line& x) { return x.part == l.part; }), lines.end());
        lines.push_back(std::move(l));
    }
    s.lines = std::move(lines);
    std::vector<HandPart> hand;
    for (auto& h : s.hand) {
        if (h.bar < 0 || h.bar >= kMaxBars || laneOf(h.part) < 0) continue;
        hand.erase(std::remove_if(hand.begin(), hand.end(), [&](const HandPart& x) { return x.bar == h.bar && x.part == h.part; }), hand.end());
        if (h.notes.size() > 128) h.notes.resize(128);
        for (auto& n : h.notes) {
            n.pitch = std::clamp(n.pitch, 0, 127);
            n.at = std::isfinite(n.at) ? std::clamp(n.at, 0.0, 3.99) : 0.0;
            n.length = std::isfinite(n.length) ? std::clamp(n.length, 0.02, 16.0) : 0.25;
            n.velocity = clampf(n.velocity, 0.01f, 1.0f);
        }
        std::sort(h.notes.begin(), h.notes.end(), [](const HandNote& x, const HandNote& y) { return x.at < y.at || (x.at == y.at && x.pitch < y.pitch); });
        hand.push_back(std::move(h));
    }
    s.hand = std::move(hand);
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

inline const char* drumId(int i) { return i == 0 ? "hat" : i == 1 ? "shaker" : "clap"; }
inline const char* voiceId(int i) { return i == 0 ? "harmony" : i == 1 ? "melody" : "arp2"; }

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
    auto trims = json::Value::array();
    for (const float t : s.trim) trims.push(double(t));
    o["trim"] = std::move(trims);
    auto hex = [&buf](uint64_t x) { std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(x)); return std::string(buf); };
    if (s.phaseShuffle) {
        o["phaseOrder"] = "wild";
        o["phaseSeed"] = hex(s.phaseSeed);
    }
    auto vs = json::Value::array();
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& v = s.voices[size_t(i)];
        auto j = json::Value::object();
        j["voice"] = voiceId(i);
        j["on"] = v.on;
        j["level"] = double(v.level);
        j["density"] = double(v.density);
        j["feel"] = double(v.feel);
        j["gate"] = double(v.gate);
        j["octave"] = v.octave;
        j["dice"] = hex(v.dice);
        j["sound"] = v.sound;
        vs.push(std::move(j));
    }
    o["voices"] = std::move(vs);
    auto on = json::Value::array();
    for (bool b : s.parts) on.push(b);
    o["parts"] = std::move(on);
    if (!s.lines.empty()) {
        auto lines = json::Value::array();
        for (const auto& l : s.lines) {
            auto j = json::Value::object();
            j["part"] = int(l.part);
            j["bars"] = l.bars;
            auto notes = json::Value::array();  // flat: bar, start, length, pitch, velocity
            for (const auto& n : l.notes) { notes.push(n.bar); notes.push(n.at); notes.push(n.length); notes.push(n.pitch); notes.push(double(n.velocity)); }
            j["notes"] = std::move(notes);
            lines.push(std::move(j));
        }
        o["lines"] = std::move(lines);
    }
    auto kick = json::Value::object();
    kick["on"] = s.kick.on;
    kick["sample"] = s.kick.sample;
    kick["level"] = double(s.kick.level);
    kick["tune"] = double(s.kick.tune);
    kick["decay"] = double(s.kick.decay);
    kick["raw"] = true;
    kick["keyed"] = s.kick.keyed;
    kick["room"] = double(s.kick.room);
    for (int i = 0; i < kNumDrums; ++i) {
        const auto& d = s.drums[size_t(i)];
        auto j = json::Value::object();
        j["on"] = d.on;
        j["level"] = double(d.level);
        j["density"] = double(d.density);
        j["sample"] = d.sample;
        kick[drumId(i)] = std::move(j);
    }
    o["kick"] = std::move(kick);
    if (std::any_of(s.sequences.begin(), s.sequences.end(), [](const auto& q) { return !q.empty(); })) {
        auto seq = json::Value::array();
        for (const auto& q : s.sequences) seq.push(q);
        o["sequences"] = std::move(seq);
    }
    if (!s.hand.empty()) {
        auto hand = json::Value::array();
        for (const auto& h : s.hand) {
            auto j = json::Value::object();
            j["bar"] = h.bar;
            j["part"] = int(h.part);
            auto notes = json::Value::array();  // flat: pitch, start, length, velocity
            for (const auto& n : h.notes) { notes.push(n.pitch); notes.push(n.at); notes.push(n.length); notes.push(double(n.velocity)); }
            j["notes"] = std::move(notes);
            hand.push(std::move(j));
        }
        o["handNotes"] = std::move(hand);
    }
    o["createdAt"] = double(s.createdAt);
    o["modifiedAt"] = double(s.modifiedAt);
    auto stages = json::Value::array();
    for (int i = 0; i < kNumStages; ++i) {
        const auto& st = s.stages[size_t(i)];
        auto j = json::Value::object();
        j["stage"] = stageName(Stage(i));
        j["on"] = st.on;
        j["lanes"] = st.lanes;
        j["drums"] = st.drums;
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
// values, so older or hand-edited files still load with all stages.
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
    if (auto* arr = o.find("trim"); arr && arr->isArray()) {
        size_t i = 0;
        for (const auto& t : arr->items()) {
            if (i >= s.trim.size()) break;
            if (t.isNumber()) s.trim[i] = float(t.asNumber());
            ++i;
        }
    }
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
    if (auto* p = o.find("phaseOrder"); p && p->isString()) s.phaseShuffle = p->asString() == "wild";
    if (auto* r = o.find("phaseSeed"); r && r->isString()) s.phaseSeed = std::strtoull(r->asString().c_str(), nullptr, 16);
    if (auto* arr = o.find("voices"); arr && arr->isArray())
        for (const auto& j : arr->items())
            for (int i = 0; i < kNumVoices; ++i) {
                std::string id, dice;
                readS(j, "voice", id);
                if (id != voiceId(i)) continue;
                auto& v = s.voices[size_t(i)];
                readB(j, "on", v.on);
                readF(j, "level", v.level);
                readF(j, "density", v.density);
                readF(j, "feel", v.feel);
                readF(j, "gate", v.gate);
                readI(j, "octave", v.octave);
                readS(j, "dice", dice);
                v.dice = std::strtoull(dice.c_str(), nullptr, 16);
                readS(j, "sound", v.sound);
            }
    if (auto* k = o.find("kick"); k && k->isObject()) {
        readB(*k, "on", s.kick.on);
        readS(*k, "sample", s.kick.sample);
        readF(*k, "level", s.kick.level);
        readF(*k, "tune", s.kick.tune);
        readF(*k, "decay", s.kick.decay);
        // Files from before the drums: a song that had only its kick keeps it, as it was.
        if (s.kick.on && k->find("hat") == nullptr) {
            for (auto& d : s.drums) d.on = false;
            s.kick.keyed = false;
            s.kick.room = 0.0f;
        }
        readB(*k, "keyed", s.kick.keyed);
        readF(*k, "room", s.kick.room);
        // Until 0.5.0 tuning and ducking were on without anyone asking. The drums are raw now.
        bool raw = false;
        readB(*k, "raw", raw);
        if (!raw) { s.kick.keyed = false; s.kick.room = 0.0f; }
        for (int i = 0; i < kNumDrums; ++i)
            if (auto* j = k->find(drumId(i)); j && j->isObject()) {
                auto& d = s.drums[size_t(i)];
                readB(*j, "on", d.on);
                readF(*j, "level", d.level);
                readF(*j, "density", d.density);
                readS(*j, "sample", d.sample);
            }
    }
    if (auto* arr = o.find("parts"); arr && arr->isArray()) {
        size_t i = 0;
        for (const auto& b : arr->items()) if (i < s.parts.size()) s.parts[i++] = b.asBool(true);
    }
    if (auto* arr = o.find("sequences"); arr && arr->isArray()) {
        size_t i = 0;
        for (const auto& q : arr->items()) if (i < s.sequences.size()) s.sequences[i++] = q.isString() ? q.asString() : std::string();
    }
    if (auto* arr = o.find("lines"); arr && arr->isArray())
        for (const auto& j : arr->items()) {
            if (!j.isObject()) continue;
            Line l;
            int part = -1;
            readI(j, "part", part);
            readI(j, "bars", l.bars);
            if (part < 0 || part >= kNumParts) continue;
            l.part = Part(part);
            if (auto* notes = j.find("notes"); notes && notes->isArray()) {
                std::vector<double> x;
                for (const auto& n : notes->items()) x.push_back(std::clamp(n.asNumber(0.0), -1000.0, 1000.0));
                for (size_t i = 0; i + 4 < x.size(); i += 5) l.notes.push_back({int(x[i]), x[i + 1], x[i + 2], int(x[i + 3]), float(x[i + 4])});
            }
            s.lines.push_back(std::move(l));
        }
    if (auto* arr = o.find("handNotes"); arr && arr->isArray())
        for (const auto& j : arr->items()) {
            if (!j.isObject()) continue;
            HandPart h{-1, Part::Pad, {}};
            int part = -1;
            readI(j, "bar", h.bar);
            readI(j, "part", part);
            if (part < 0 || part >= kNumParts) continue;
            h.part = Part(part);
            if (auto* notes = j.find("notes"); notes && notes->isArray()) {
                std::vector<double> x;
                for (const auto& n : notes->items()) x.push_back(std::clamp(n.asNumber(0.0), -1000.0, 1000.0));
                for (size_t i = 0; i + 3 < x.size(); i += 4) h.notes.push_back({int(x[i]), x[i + 1], x[i + 2], float(x[i + 3])});
            }
            s.hand.push_back(std::move(h));
        }
    if (auto* arr = o.find("stages"); arr && arr->isArray()) {
        // A file from before these stages were there keeps its order.
        for (Stage n : {Stage::Wuchern, Stage::Welken}) s.stage(n).on = false;
        int idx = 0;
        for (const auto& j : arr->items()) {
            int i = idx++;
            if (auto* n = j.find("stage"); n && n->isString())  // match by name if present
                for (int k = 0; k < kNumStages; ++k)
                    if (n->asString() == stageName(Stage(k))) i = k;
            if (i < 0 || i >= kNumStages || !j.isObject()) continue;
            auto& st = s.stages[size_t(i)];
            st.on = true;
            readB(j, "on", st.on);
            readI(j, "lanes", st.lanes);
            readI(j, "drums", st.drums);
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
