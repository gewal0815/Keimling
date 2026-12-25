// Phases, the added voices and the kick, and work on single bars and notes: the note
// window, moves for one bar, listening to a bar between its neighbours. Message thread.
#include "PluginProcessor.h"

#include <cmath>

using keimling::Arrangement;
using keimling::Chord;
using keimling::FixedChord;
using keimling::HandNote;
using keimling::HandPart;
using keimling::kMaxBars;
using keimling::kNumStages;
using keimling::Part;
using keimling::PlaySnapshot;
using keimling::StageSettings;

namespace {
juce::String u8(const std::string& s) { return juce::String::fromUTF8(s.c_str()); }
double r4(double x) { return std::round(x * 10000.0) / 10000.0; }
const char* const laneNames[] = {"bass line", "chord pad", "arpeggio", "harmony voice", "melody", "second arpeggio", "drums"};

struct Placed { int pos; const Chord* chord; };
// The chords that sound in a bar. One that rings on from the bar before stands at 0.
std::vector<Placed> chordsOf(const Arrangement& a, int bar) {
    std::vector<Placed> out;
    const double from = bar * a.beatsPerBar, to = from + a.beatsPerBar;
    for (const auto& c : a.chords)
        if (c.startBeat < to - 1e-6 && c.startBeat + c.lengthBeats > from + 1e-6)
            out.push_back({std::max(0, int(std::lround((c.startBeat - from) * 4.0))), &c.chord});
    return out;
}
const Chord* chordAt(const std::vector<Placed>& list, double beat) {
    const Chord* c = list.empty() ? nullptr : list.front().chord;
    for (const auto& p : list) if (p.pos * 0.25 <= beat + 0.02) c = p.chord;
    return c;
}
int above(const Chord& c, int pitch) { return ((pitch - c.rootPc) % 12 + 12) % 12; }
// The nearest pitch with this distance above the root.
int nearestTone(int pitch, int rootPc, int interval) {
    int d = ((rootPc + interval - pitch) % 12 + 12) % 12;
    return pitch + (d > 6 ? d - 12 : d);
}
// The note keeps its part in the chord: the root stays the root, the third the third.
int follow(const Arrangement& a, const Chord& before, const Chord& after, int pitch) {
    const auto& was = keimling::chordTypes()[size_t(before.typeIndex)].intervals;
    const auto& is = keimling::chordTypes()[size_t(after.typeIndex)].intervals;
    for (size_t i = 0; i < was.size(); ++i)
        if (was[i] % 12 == above(before, pitch)) return nearestTone(pitch, after.rootPc, is[i < is.size() ? i : 0]);
    return keimling::voices::nearest(pitch, true, [&](int p) { return keimling::voices::inKey(a, p); });
}
void hold(keimling::Seed& s, const Arrangement& now, int bar) {
    for (const auto& c : chordsOf(now, bar))
        if (std::none_of(s.fixedChords.begin(), s.fixedChords.end(), [&](const auto& f) { return f.bar == bar && f.pos == c.pos; }))
            s.fixedChords.push_back({bar, c.pos, c.chord->degree, c.chord->typeIndex});
}
// How a written note and the note that plays belong together in a phase.
struct Scale {
    int up; double loud;
    Scale(const keimling::Seed& s, const Arrangement& a, int stage, int lane)
        : up(lane == 6 ? 0 : keimling::handKey(a.keyPc) + 12 * keimling::stageOctave(s.stages[size_t(stage)], lane)),
          loud(127.0 * keimling::stageVelocity(s.stages[size_t(stage)])) {}
    HandNote write(int pitch, double at, double length, double velocity) const {
        return {pitch - up, at, length, float(juce::jlimit(0.01, 1.0, velocity / loud))};
    }
};
void dropLine(keimling::Seed& s, int lane) {
    s.lines.erase(std::remove_if(s.lines.begin(), s.lines.end(), [&](const auto& l) { return keimling::laneOf(l.part) == lane; }), s.lines.end());
}
HandPart* written(keimling::Seed& s, int bar, Part part) {
    for (auto& h : s.hand) if (h.bar == bar && h.part == part) return &h;
    return nullptr;
}
// The notes of one part in one bar, from now on written by hand: at first as they play now.
HandPart& byHand(keimling::Seed& s, const PlaySnapshot& now, int stage, int bar, int lane) {
    const auto part = keimling::partOfLane(lane);
    if (auto* h = written(s, bar, part)) return *h;
    HandPart h{bar, part, {}};
    const Scale scale(s, now.arrangement, stage, lane);
    const double from = bar * now.beatsPerBar;
    for (const auto& n : now.notes)
        if (n.part == part && n.startBeat >= from - 1e-6 && n.startBeat < from + now.beatsPerBar - 1e-6)
            h.notes.push_back(scale.write(n.pitch, n.startBeat - from, n.lengthBeats, n.velocity));
    s.hand.push_back(std::move(h));
    return s.hand.back();
}
juce::var chordVar(int pos, int degree, int type, const juce::String& name) {
    auto* x = new juce::DynamicObject();
    x->setProperty("pos", pos);
    x->setProperty("d", degree);
    x->setProperty("t", type);
    x->setProperty("n", name);
    return juce::var(x);
}
juce::String nameOf(const Arrangement& a, int degree, int type) {
    return juce::String(keimling::pitchClassName((a.keyPc + keimling::scaleSteps(a.scale)[size_t(degree)]) % 12)) + keimling::chordTypes()[size_t(type)].suffix;
}
std::vector<FixedChord> chordsFrom(const juce::var& list, int bar) {
    std::vector<FixedChord> out;
    if (const auto* arr = list.getArray())
        for (int i = 0; i < std::min(16, arr->size()); ++i) {
            const auto& c = arr->getReference(i);
            const int d = int(c["d"]), t = int(c["t"]);
            if (d >= 0 && d < 7 && t >= 0 && t < int(keimling::chordTypes().size())) out.push_back({bar, juce::jlimit(0, 15, int(c["pos"])), d, t});
        }
    return out;
}
}  // namespace

PlaySnapshot KeimlingProcessor::playing(const HSeed& s, int stage) const {
    return keimling::buildSnapshot(s, keimling::Stage(stage), pDensity->load());
}

uint64_t KeimlingProcessor::chordMark(int slot) const {
    uint64_t h = 1469598103934665603ull;
    auto add = [&h](int64_t x) { h = (h ^ uint64_t(x)) * 1099511628211ull; };
    if (const auto ls = std::atomic_load(&live_[size_t(slot)]))
        for (const auto& c : ls->stage[0].arrangement.chords) { add(std::lround(c.startBeat * 4.0)); add(c.chord.rootPc); }
    const auto& s = bank_.seed(slot);
    for (const auto& f : s.fixedChords) add(((f.bar * 16 + f.pos) * 7 + f.degree) * 64 + f.typeIndex);
    for (const auto& p : s.hand) {
        add(p.bar * 32 + int(p.part));
        for (const auto& n : p.notes) { add(n.pitch); add(std::lround(n.at * 96)); add(std::lround(n.length * 96)); add(std::lround(double(n.velocity) * 127)); }
    }
    return h;
}

void KeimlingProcessor::settle(int slot) {
    std::lock_guard<std::mutex> lock(bankMutex_);
    settled_[size_t(slot)] = later_[size_t(slot)] = chordMark(slot);
}

void KeimlingProcessor::setChords(HSeed& s, int stage, const std::vector<FixedChord>& chords, bool wholeBar) {
    const auto before = keimling::buildSnapshot(s, keimling::Stage(stage), 0.0f, false).arrangement;
    auto& f = s.fixedChords;
    for (const auto& c : chords) {
        if (wholeBar) f.erase(std::remove_if(f.begin(), f.end(), [&](const auto& x) { return x.bar == c.bar; }), f.end());
        else hold(s, before, c.bar);
    }
    f.insert(f.end(), chords.begin(), chords.end());
    keimling::sanitise(s);
    const auto after = keimling::buildSnapshot(s, keimling::Stage(stage), 0.0f, false).arrangement;
    for (auto& h : s.hand) {
        if (h.part == Part::Kick || std::none_of(chords.begin(), chords.end(), [&](const auto& c) { return c.bar == h.bar; })) continue;
        const auto was = chordsOf(before, h.bar), is = chordsOf(after, h.bar);
        const int key = keimling::handKey(after.keyPc);
        for (auto& n : h.notes) {
            const auto *x = chordAt(was, n.at), *y = chordAt(is, n.at);
            if (x != nullptr && y != nullptr && (x->rootPc != y->rootPc || x->typeIndex != y->typeIndex)) n.pitch = follow(after, *x, *y, n.pitch + key) - key;
        }
    }
}

// What the page has in its note window: {chords: [{pos, d, t}], notes: {"<lane>": [[pitch, at, length,
// velocity], ...]}, auto: [lane, ...]}. Lanes without notes play by themselves over the new chords.
// Several changes come as a list and follow one another, so what is written later wins.
void KeimlingProcessor::applyDraft(HSeed& s, int stage, int bar, const juce::var& draft) const {
    if (const auto* steps = draft.getArray()) {
        for (int i = 0; i < std::min(400, steps->size()); ++i)
            if (!steps->getReference(i).isArray()) applyDraft(s, stage, bar, steps->getReference(i));
        return;
    }
    if (const auto* free = draft["auto"].getArray())
        for (const auto& l : *free) {
            const auto part = keimling::partOfLane(juce::jlimit(0, kLanes - 1, int(l)));
            s.hand.erase(std::remove_if(s.hand.begin(), s.hand.end(), [&](const auto& h) { return h.bar == bar && h.part == part; }), s.hand.end());
        }
    auto chords = chordsFrom(draft["chords"], bar);
    if (!chords.empty()) {
        std::stable_sort(chords.begin(), chords.end(), [](const auto& x, const auto& y) { return x.pos < y.pos; });
        chords.front().pos = 0;
        const auto arr = keimling::buildSnapshot(s, keimling::Stage(stage), 0.0f, false).arrangement;
        const auto now = chordsOf(arr, bar);
        if (!std::equal(now.begin(), now.end(), chords.begin(), chords.end(), [](const Placed& x, const FixedChord& y) { return x.pos == y.pos && x.chord->degree == y.degree && x.chord->typeIndex == y.typeIndex; }))
            setChords(s, stage, chords, true);
    }
    const auto* lanes = draft["notes"].getDynamicObject();
    if (lanes == nullptr) return;
    const auto arr = keimling::buildSnapshot(s, keimling::Stage(stage), 0.0f, false).arrangement;
    for (const auto& l : lanes->getProperties()) {
        const int lane = l.name.toString().getIntValue();
        const auto* list = l.value.getArray();
        if (list == nullptr || lane < 0 || lane >= kLanes) continue;
        const auto part = keimling::partOfLane(lane);
        const Scale scale(s, arr, stage, lane);
        HandPart h{bar, part, {}};
        for (int i = 0; i < std::min(128, list->size()); ++i) {
            const auto& n = list->getReference(i);
            if (!n.isArray() || n.size() < 4) continue;
            h.notes.push_back(scale.write(juce::jlimit(0, 127, int(n[0])), double(n[1]), double(n[2]), double(n[3])));
        }
        s.hand.erase(std::remove_if(s.hand.begin(), s.hand.end(), [&](const auto& x) { return x.bar == bar && x.part == part; }), s.hand.end());
        s.hand.push_back(std::move(h));
        hold(s, arr, bar);  // the notes were written over these chords
    }
    keimling::sanitise(s);
}

// A bar between its neighbours. Notes per bar: flat list lane, pitch, start * 96, length * 96, velocity.
juce::var KeimlingProcessor::nodeVar(const HSeed& s, int stage, int bar) const {
    const auto snap = playing(s, stage);
    const auto& a = snap.arrangement;
    auto* o = new juce::DynamicObject();
    const juce::var root(o);
    juce::Array<juce::var> bars, chords, notes, hand, scale, lanes;
    for (int k = -1; k <= 1; ++k) {
        const int b = ((bar + k) % a.bars + a.bars) % a.bars;
        bars.add(b);
        juce::Array<juce::var> c, n;
        for (const auto& p : chordsOf(a, b)) {
            auto x = chordVar(p.pos, p.chord->degree, p.chord->typeIndex, juce::String(p.chord->name()));
            juce::Array<juce::var> tones;
            for (int t : keimling::chordTypes()[size_t(p.chord->typeIndex)].intervals) tones.add((p.chord->rootPc + t) % 12);
            x.getDynamicObject()->setProperty("pcs", tones);
            c.add(x);
        }
        const double from = b * snap.beatsPerBar;
        for (const auto& e : snap.notes) {
            const int lane = keimling::laneOf(e.part);
            if (lane < 0 || e.startBeat < from - 1e-6 || e.startBeat >= from + snap.beatsPerBar - 1e-6) continue;
            n.add(lane);
            n.add(e.pitch);
            n.add(int(std::lround((e.startBeat - from) * 96)));
            n.add(int(std::lround(e.lengthBeats * 96)));
            n.add(e.velocity);
        }
        chords.add(juce::var(c));
        notes.add(juce::var(n));
    }
    for (const auto& h : s.hand) if (h.bar == bar) hand.add(keimling::laneOf(h.part));
    for (int st : keimling::scaleSteps(a.scale)) scale.add((a.keyPc + st) % 12);
    const auto& st = s.stages[size_t(stage)];
    for (int l = 0; l < kLanes; ++l) lanes.add((st.lanes >> l & 1) != 0 && (l < kLayers ? s.parts[size_t(l)] : (l == 6 ? s.kick.on : s.voices[size_t(l - kLayers)].on)));
    o->setProperty("s", stage);
    o->setProperty("bar", bar);
    o->setProperty("bars", bars);
    o->setProperty("chords", chords);
    o->setProperty("notes", notes);
    o->setProperty("hand", hand);       // lanes written by hand
    o->setProperty("lanes", lanes);     // lanes that play in this phase
    o->setProperty("scale", scale);     // pitch classes of the key
    o->setProperty("cv", chordsVersion_.load());
    return root;
}

void KeimlingProcessor::audition(const HSeed& s, int stage, int bar) {
    if (hostPlaying_.load()) return;
    if (pPlay->load() > 0.5f) setParam("play", 0.0f);
    const auto snap = playing(s, stage);
    auto out = std::make_shared<PlaySnapshot>();
    out->stage = snap.stage;
    out->beatsPerBar = snap.beatsPerBar;
    out->loopLengthBeats = 3.0 * snap.beatsPerBar;
    const int bars = snap.arrangement.bars;
    for (int k = 0; k < 3; ++k) {
        const double from = ((bar + k - 1) % bars + bars) % bars * snap.beatsPerBar, to = from + snap.beatsPerBar, at = k * snap.beatsPerBar;
        for (auto n : snap.notes) {
            if (n.startBeat < from - 1e-6 || n.startBeat >= to - 1e-6) continue;
            n.startBeat = std::max(0.0, n.startBeat - from) + at;
            n.lengthBeats = std::min(n.lengthBeats, out->loopLengthBeats - n.startBeat);
            out->notes.push_back(n);
        }
    }
    std::stable_sort(out->notes.begin(), out->notes.end(), [](const auto& x, const auto& y) { return x.startBeat < y.startBeat; });
    auditions_.push_back(out);
    if (auditions_.size() > 8) auditions_.pop_front();
    std::atomic_store(&audition_, Snap(out));
    ++auditionId_;
}

void KeimlingProcessor::stopAudition() {
    std::atomic_store(&audition_, Snap());
    ++auditionId_;
}

juce::var KeimlingProcessor::nodeCommand(const juce::String& name, const juce::var& a, bool& handled) {
    using namespace keimling;
    handled = true;
    const auto k = a["k"].toString();
    const double v = double(a["v"]);
    const int stage = juce::jlimit(0, kNumStages - 1, int(a["s"]));
    const int bar = juce::jlimit(0, juce::jlimit(1, kMaxBars, activeSeed().loopBars) - 1, int(a["bar"]));
    auto drafted = [&] {
        auto s = activeSeed();
        applyDraft(s, stage, bar, a["draft"]);
        return s;
    };

    // ---- Phases ----
    if (name == "h.stageReset")
        return editHarmony({}, [&](HSeed& s) {
            auto& st = s.stages[size_t(stage)];
            const bool on = st.on;
            st = baseStage(Stage(stage));
            st.on = on;
        });
    if (name == "h.phaseOrder") {  // wild: thrown again with every press; otherwise in growing order
        const auto r = dice();
        return editHarmony({}, [&](HSeed& s) {
            s.phaseShuffle = bool(a["wild"]);
            if (s.phaseShuffle) { s.phaseSeed = r; s.autoAdvance = true; }
        });
    }

    // ---- Harmony, melody, second arpeggio, kick ----
    if (name == "h.voice") {
        const auto i = size_t(juce::jlimit(0, kNumVoices - 1, int(a["i"])));
        const auto r = dice();
        const auto text = a["v"].toString().toStdString();
        const bool drag = k == "level" || k == "density" || k == "feel" || k == "gate";
        auto done = editHarmony(drag ? "voice" + k + juce::String(int(i)) : juce::String(), [&](HSeed& s) {
            auto& x = s.voices[i];
            if (k == "on") {
                x.on = bool(a["v"]);
                static const char* const first[] = {"Streicher", "Trance-Zupfer", "Glitzer-Arp"};
                if (x.on && x.sound.empty()) x.sound = first[i];
                if (x.on && x.dice == 0) x.dice = r;
            }
            else if (k == "level") x.level = float(v);
            else if (k == "density") x.density = float(v);
            else if (k == "feel") x.feel = float(v);
            else if (k == "gate") x.gate = float(v);
            else if (k == "octave") x.octave = int(v);
            else if (k == "dice") {  // thrown here, no longer the line of the AI
                x.dice = r;
                dropLine(s, 3 + int(i));
                if (auto& q = s.sequences[3 + i]; !q.empty()) q = sequences::growId(r);
            }
            else if (k == "sound") x.sound = text;
        });
        // A new track plays at once and then finds its place in the whole song.
        if (k == "on" && bool(a["v"]) && bool(a["ai"]) && askParts({3 + int(i)})) return harmonyVar();
        return done;
    }
    if (name == "h.part") {  // bass, pad or arpeggio on or off
        const auto i = size_t(juce::jlimit(0, 2, int(a["i"])));
        return editHarmony({}, [&](HSeed& s) { s.parts[i] = bool(a["v"]); });
    }
    if (name == "h.partDice") {  // another way to play for bass, pad or arpeggio; chords and sounds stay
        const int lane = juce::jlimit(0, 2, int(a["i"]));
        Rng r(dice());
        return editHarmony({}, [&](HSeed& s) {
            if (auto& q = s.sequences[size_t(lane)]; !q.empty()) {  // a lane with a sequence gets a new one
                q = sequences::growId(r.next());
                dropLine(s, lane);
                return;
            }
            static const std::vector<int> of[] = {{gene::BassStyle, gene::BassActivity}, {gene::PadRhythm, gene::Strum},
                                                  {gene::ArpRate, gene::ArpPattern, gene::ArpDirection, gene::ArpOctaves, gene::ArpGate}};
            const auto before = s.genome;
            for (int tries = 0; tries < 8 && s.genome == before; ++tries)
                for (int g : of[lane]) s.genome[size_t(g)] = g == gene::Strum && r.chance(0.6) ? 0.5f : g == gene::ArpGate ? float(0.15 + 0.6 * r.uniform()) : float(r.uniform());
            dropLine(s, lane);
        });
    }
    if (name == "h.adapt") {  // the AI writes one lane (i), or all added ones, to fit the song
        if (bool(a["all"]) ? !askParts({0, 2, 3, 4, 5}) : a.hasProperty("i") ? !askParts({int(a["i"])}) : !adaptParts()) return false;
        return harmonyVar();
    }
    if (name == "h.lineClear") return editHarmony({}, [&](HSeed& s) { dropLine(s, int(a["i"])); });
    if (name == "h.sequence") {  // id "" = automatic again, "grow" = a new one of its own kind
        const auto lane = size_t(juce::jlimit(0, 5, int(a["i"])));
        auto id = a["id"].toString().toStdString();
        if (id == "grow") id = sequences::growId(dice());
        if (!id.empty() && !sequences::known(id)) return false;
        return editHarmony({}, [&](HSeed& s) {
            s.sequences[lane] = id;
            dropLine(s, int(lane));
            if (id.empty()) return;
            if (lane < 3) s.parts[lane] = true;  // choosing one wants to hear it
            else s.voices[lane - 3].on = true;
        });
    }
    if (name == "h.drum") {  // hat, shaker, clap
        const auto i = size_t(juce::jlimit(0, kNumDrums - 1, int(a["i"])));
        const bool drag = k == "level" || k == "density";
        return editHarmony(drag ? "drum" + k + juce::String(int(i)) : juce::String(), [&](HSeed& s) {
            auto& d = s.drums[i];
            if (k == "on") d.on = bool(a["v"]);
            else if (k == "level") d.level = float(v);
            else if (k == "density") d.density = float(v);
            else if (const auto id = a["v"].toString().toStdString(); k == "sample" && km::kickSample(id, int(i))->id == id) {
                d.sample = id;
                d.on = true;
            }
        });
    }
    if (name == "h.kick") {
        const bool drag = k == "level" || k == "tune" || k == "decay" || k == "room";
        const bool fresh = k == "on" && bool(a["v"]) && !activeSeed().kick.on;
        auto done = editHarmony(drag ? "kick" + k : juce::String(), [&](HSeed& s) {
            if (k == "on") s.kick.on = bool(a["v"]);
            else if (k == "room") s.kick.room = float(v);
            else if (k == "keyed") s.kick.keyed = bool(a["v"]);
            else if (k == "piece")  // the kick alone, the small drums go on
                for (auto& st : s.stages) st.drums = bool(a["v"]) ? st.drums | 1 : st.drums & ~1;
            else if (k == "level") s.kick.level = float(v);
            else if (k == "tune") s.kick.tune = float(v);
            else if (k == "decay") s.kick.decay = float(v);
            else if (k == "sample" && km::kickSample(a["v"].toString().toStdString())->id == a["v"].toString().toStdString()) {
                s.kick.sample = a["v"].toString().toStdString();
                s.kick.on = true;
            }
            if (!fresh) return;
            if (std::none_of(s.drums.begin(), s.drums.end(), [](const auto& d) { return d.on; }))
                for (auto& d : s.drums) d.on = true;  // drums are more than a kick
            // It starts on the one of the song, in every phase, and nobody comes in beside the beat.
            for (auto& st : s.stages) st.lanes |= 1 << keimling::laneOf(Part::Kick);
        });
        // Every other part finds its place around the drums.
        if (fresh && bool(a["ai"]) && askParts({0, 2, 3, 4, 5})) return harmonyVar();
        return done;
    }

    // ---- The note window. The page keeps the draft and sends it along each time. ----
    if (name == "h.node") return nodeVar(drafted(), stage, bar);
    if (name == "h.nodePlay") {
        if (hostPlaying_.load()) return false;
        audition(drafted(), stage, bar);
        return true;
    }
    if (name == "h.nodeStop") { stopAudition(); return true; }
    if (name == "h.nodeTake") return editHarmony({}, [&](HSeed& s) { applyDraft(s, stage, bar, a["draft"]); });
    if (name == "h.ideas") {
        const auto s = drafted();
        const auto arr = buildSnapshot(s, Stage(stage), 0.0f, false).arrangement;
        const auto now = chordsOf(arr, bar), next = chordsOf(arr, (bar + 1) % arr.bars);
        juce::Array<juce::var> out;
        if (now.empty() || next.empty()) return out;
        for (const auto& i : km::ideas()) {
            const auto list = km::resolve(i, bar, now.front().chord->degree, next.front().chord->degree, arr.keyPc, arr.scale);
            if (list.empty()) continue;
            auto* x = new juce::DynamicObject();
            out.add(juce::var(x));
            x->setProperty("name", juce::String::fromUTF8(i.name));
            x->setProperty("group", juce::String::fromUTF8(i.group));
            juce::Array<juce::var> chords;
            for (const auto& c : list) chords.add(chordVar(c.pos, c.degree, c.typeIndex, nameOf(arr, c.degree, c.typeIndex)));
            x->setProperty("chords", chords);
        }
        return out;
    }
    if (name == "h.nodeAi") {  // notes: [[lane, pitch, at, length], ...] of one part, or none for the chords
        const auto set = ai::loadSettings();
        if (!set.on || !ai::key::present()) return false;
        ai::Request q;
        q.model = set.model;
        q.dice = dice();
        q.seed = drafted();
        q.bar.on = true;
        q.bar.style = a["style"].toString().substring(0, 40);
        const auto arr = buildSnapshot(q.seed, Stage(stage), 0.0f, false).arrangement;
        for (int d = -1; d <= 1; ++d)
            for (const auto& c : chordsOf(arr, ((bar + d) % arr.bars + arr.bars) % arr.bars))
                (d < 0 ? q.bar.before : d == 0 ? q.bar.now : q.bar.after).emplace_back(c.pos, *c.chord);
        if (const auto* list = a["notes"].getArray())
            for (int i = 0; i < std::min(48, list->size()); ++i) {
                const auto& n = list->getReference(i);
                q.bar.part = laneNames[juce::jlimit(0, kLanes - 1, int(n[0]))];
                q.bar.notes.push_back({juce::jlimit(0, 127, int(n[1])), juce::jlimit(0.0, 4.0, double(n[2])), juce::jlimit(0.0, 16.0, double(n[3]))});
            }
        if (!q.bar.notes.empty()) {
            const auto snap = playing(q.seed, stage);
            for (int l = 0; l < 6; ++l) {
                if (juce::String(laneNames[l]) == q.bar.part) continue;
                std::vector<ai::TextNote> n;
                for (const auto& e : snap.notes)
                    if (keimling::laneOf(e.part) == l && e.startBeat >= bar * 4 - 0.01 && e.startBeat < bar * 4 + 3.99) n.push_back({e.pitch, e.startBeat - bar * 4, e.lengthBeats});
                if (!n.empty()) q.bar.others << (q.bar.others.isEmpty() ? "" : "; ") << laneNames[l] << " " << ai::notesText(std::move(n), 1, false);
            }
        }
        nodeIdeas_ = juce::var();
        asked_ = {true, false, false, false, true, {}, soundSlot_, editCount_.load()};
        ai_.start(std::move(q));
        ++harmonyVersion_;
        return true;
    }

    // ---- Marked notes: picks = [[lane, pitch, start in the loop], ...] ----
    if (name == "h.notesEdit") {
        const auto* picks = a["picks"].getArray();
        if (picks == nullptr || picks->isEmpty()) return false;
        const auto op = a["op"].toString();
        const int by = juce::jlimit(-48, 48, int(a["v"]));
        const auto now = playing(activeSeed(), stage);
        int found = 0;
        auto change = [&](HSeed& s) {
            std::vector<HandNote*> taken;
            for (int i = 0; i < std::min(2000, picks->size()); ++i) {
                const auto& p = picks->getReference(i);
                const int lane = juce::jlimit(0, kLanes - 1, int(p[0])), pitch = int(p[1]);
                const double at = double(p[2]);
                const int b = int(std::floor((at + 0.012) / now.beatsPerBar));
                if (b < 0 || b >= now.arrangement.bars) continue;
                auto& h = byHand(s, now, stage, b, lane);
                const Scale scale(s, now.arrangement, stage, lane);
                for (auto& n : h.notes) {
                    if (std::abs(n.at - (at - b * now.beatsPerBar)) > 0.012 || (lane == 6 && !isDrumNote(n.pitch) ? pitch != kKickNote : n.pitch + scale.up != pitch) || n.velocity < 0.0f) continue;
                    if (std::find(taken.begin(), taken.end(), &n) != taken.end()) continue;
                    ++found;
                    if (op == "delete") { n.velocity = -1.0f; break; }
                    if (lane == 6) break;
                    const auto in = chordsOf(now.arrangement, b);
                    const Chord* c = chordAt(in, n.at);
                    int next = pitch;
                    if (op == "semi") next += by;
                    else if (op == "step") next = voices::scaleStep(now.arrangement, pitch, by);
                    else if (op == "fit" && c != nullptr) next = voices::nearest(pitch, true, [&](int x) { return voices::inChord(*c, x); });
                    n.pitch = juce::jlimit(0, 127, next) - scale.up;
                    taken.push_back(&n);  // h.notes does not grow any more, its place stays
                    break;
                }
                hold(s, now.arrangement, b);
            }
            for (auto& h : s.hand) h.notes.erase(std::remove_if(h.notes.begin(), h.notes.end(), [](const auto& n) { return n.velocity < 0.0f; }), h.notes.end());
        };
        {   // nothing hit: no undo step
            auto trial = activeSeed();
            change(trial);
            if (found == 0) return false;
        }
        return editHarmony({}, change);
    }

    // ---- Where new chords are kept ----
    if (name == "h.saveCopy") {
        const auto wanted = a["name"].toString().trim().substring(0, 80).toStdString();
        std::string err;
        bool saved;
        remember({}, true);
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            const int slot = bank_.activeSlot();
            storeSoundInSlot(slot);
            bank_.duplicateAsNew(slot);
            if (!wanted.empty()) bank_.seed(slot).name = wanted;
            saved = bank_.saveSlot(slot, &err);
        }
        if (saved) settle(soundSlot_);
        ++harmonyVersion_;
        auto r = harmonyVar();
        r.getDynamicObject()->setProperty("saved", saved);
        r.getDynamicObject()->setProperty("error", juce::String(err));
        return r;
    }
    if (name == "h.later") {
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            later_[size_t(soundSlot_)] = chordMark(soundSlot_);
        }
        ++harmonyVersion_;
        return harmonyVar();
    }
    handled = false;
    return {};
}
