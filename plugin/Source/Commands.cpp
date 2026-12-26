// Commands of the web UI: sound ("setGene", "lib.*" ...) and harmony ("h.*").
// Everything here runs on the message thread.
#include "PluginProcessor.h"

#include "Factory.h"
#include "Presets.h"
#include "Recipes.h"

#include <cmath>

using namespace km;
using keimling::kNumSeedSlots;
using keimling::kNumStages;

namespace {
const char* kStageNames[kNumStages] = {"Keimen", "Wachsen", "Blühen", "Wuchern", "Welken"};
double r4(float x) { return std::round(double(x) * 10000.0) / 10000.0; }
juce::String u8(const std::string& s) { return juce::String::fromUTF8(s.c_str()); }

// Performance controls the UI may move with h.param.
bool isPerformanceParam(const juce::String& id) {
    static const juce::StringArray ids{"play", "tempo", "transpose", "density", "reverb", "reverbSize", "keys", "bend",
                                       "lvlBass", "lvlPad", "lvlArp", "lvlKeys"};
    return ids.contains(id) || id == "cross" || id == "lvlAst" || id.startsWith("mute") || id.startsWith("solo") || id.startsWith("macro");
}
}  // namespace

// ===========================================================================
// Sound seed (genes, garden, sound library)
// ===========================================================================
int KeimlingProcessor::selBranch() const { return int(pBranch->load()) - 1; }
float KeimlingProcessor::selGrowth() const { return pGrowth->load(); }

void KeimlingProcessor::setSelection(int b, float t) {
    auto* pb = params.getParameter("branch");
    auto* pg = params.getParameter("growth");
    pb->setValueNotifyingHost(pb->convertTo0to1(float(juce::jlimit(-1, numBranches - 1, b) + 1)));
    pg->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, t));
    ++version;
}

juce::var KeimlingProcessor::branchesVar() const {
    juce::Array<juce::var> br;
    for (auto& bb : branches) {
        auto* bo = new juce::DynamicObject();
        bo->setProperty("a0", r4(bb.a0));
        bo->setProperty("curl", r4(bb.curl));
        bo->setProperty("ph", r4(bb.ph));
        bo->setProperty("hue", r4(bb.hue));
        juce::Array<juce::var> d;
        for (auto x : bb.d) d.add(r4(x));
        bo->setProperty("d", d);
        br.add(juce::var(bo));
    }
    auto* o = new juce::DynamicObject();
    o->setProperty("branchSeed", juce::int64(seed.branchSeed));
    o->setProperty("branches", br);
    return juce::var(o);
}

juce::var KeimlingProcessor::defsVar() const {
    juce::Array<juce::var> defs;
    for (auto& d : geneDefs()) {
        auto* x = new juce::DynamicObject();
        x->setProperty("key", d.key);
        x->setProperty("name", juce::String::fromUTF8(d.name));
        x->setProperty("group", d.group);
        x->setProperty("init", r4(d.init));
        x->setProperty("map", int(d.map));
        x->setProperty("a", r4(d.a));
        x->setProperty("b", r4(d.b));
        x->setProperty("unit", d.unit);
        x->setProperty("mutates", d.mutates);
        defs.add(juce::var(x));
    }
    return defs;
}

// Small on purpose: some web views drop large messages.
juce::var KeimlingProcessor::stateVar() const {
    auto* o = new juce::DynamicObject();
    o->setProperty("version", version.load());
    o->setProperty("uuid", seed.uuid);
    o->setProperty("name", seed.name);
    o->setProperty("dirty", dirty);
    juce::Array<juce::var> g, lk;
    for (int i = 0; i < NG; ++i) {
        g.add(r4(seed.genes[size_t(i)]));
        lk.add(seed.locks[size_t(i)]);
    }
    o->setProperty("genes", g);
    o->setProperty("locks", lk);
    o->setProperty("branchSeed", juce::int64(seed.branchSeed));
    auto* sel = new juce::DynamicObject();
    sel->setProperty("b", selBranch());
    sel->setProperty("t", r4(selGrowth()));
    o->setProperty("sel", juce::var(sel));
    o->setProperty("undo", history.undoCount());
    o->setProperty("redo", history.redoCount());
    o->setProperty("histCap", history.capacity());
    o->setProperty("libFolder", library.folder().getFullPathName());
    o->setProperty("song", songVar());
    return juce::var(o);
}

juce::var KeimlingProcessor::soundCommand(const juce::String& name, const juce::var& a, bool& handled) {
    handled = true;
    auto ok = [this] {
        dirty = true;
        changed();
        return stateVar();
    };
    auto gi = [&a] { return juce::jlimit(0, NG - 1, int(a["i"])); };
    auto reseed = [this] {
        seed.branchSeed = newBranchSeed();
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
    };

    if (name == "state") return stateVar();
    if (name == "defs") return defsVar();
    if (name == "branches") return branchesVar();
    if (name == "gesture") { pushHistory(); return stateVar(); }
    if (name == "gestureEnd") {
        while (!openGestures_.empty()) gesture(openGestures_.back().first, false);
        return true;
    }
    if (name == "setGene") {
        const auto i = size_t(gi());
        gesture(geneP_[i].p, true);  // the DAW records the movement as automation
        seed.genes[i] = juce::jlimit(0.0f, 1.0f, float(double(a["v"])));
        dirty = true;
        changed();
        return true;
    }
    if (name == "lock") {
        pushHistory();
        auto i = size_t(gi());
        seed.locks[i] = !seed.locks[i];
        return ok();
    }
    if (name == "select") { setSelection(int(a["b"]), float(double(a["t"]))); return true; }
    if (name == "plant") {
        if (selBranch() < 0) return stateVar();
        pushHistory();
        const float before = soundLevel(seed.genes, 62);
        seed.genes = patchAt(seed.genes, seed.locks, branches, selBranch(), selGrowth());
        if (!seed.locks[VO])  // the new seed keeps the loudness, as far as the volume gene reaches
            seed.genes[VO] = juce::jlimit(0.3f, 1.0f, seed.genes[VO] * std::pow(10.0f, (before - soundLevel(seed.genes, 62)) / 40.0f));
        reseed();
        return ok();
    }
    if (name == "regrow") { pushHistory(); reseed(); return ok(); }
    if (name == "undo" || name == "redo") {
        if (name == "undo" ? history.undo(seed) : history.redo(seed)) {
            branches = makeBranches(seed.branchSeed);
            setSelection(-1, 0);
            return ok();
        }
        return stateVar();
    }
    if (name == "resetGene") {
        pushHistory();
        auto i = size_t(gi());
        seed.genes[i] = geneDefs()[i].init;
        return ok();
    }
    if (name == "resetAll") {
        pushHistory();
        seed.genes = initGenome();
        seed.locks = {};
        return ok();
    }
    if (name == "random") {
        pushHistory();
        auto& r = juce::Random::getSystemRandom();
        // Many random sounds are almost silent: take the first good one of a few throws.
        Genome best = seed.genes;
        float bestDb = -200.0f;
        for (int k = 0; k < 12 && bestDb < -30.0f; ++k) {
            Genome g = seed.genes;
            for (int i = 0; i < NG; ++i)
                if (!seed.locks[size_t(i)] && geneDefs()[size_t(i)].mutates) g[size_t(i)] = r.nextFloat();
            g = inTune(seed.genes, g, seed.locks);
            if (!seed.locks[AS]) g[AS] = std::max(g[AS], 0.3f);
            if (!seed.locks[O1L]) g[O1L] = std::max(g[O1L], 0.4f);
            if (const float db = soundLevel(g, 62); db > bestDb) { best = g; bestDb = db; }
        }
        seed.genes = best;
        return ok();
    }
    if (name == "new") {
        pushHistory();
        seed = makeInitSeed();
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
        changed();
        dirty = false;
        return stateVar();
    }
    if (name == "rename") {
        seed.name = a["name"].toString().trim().substring(0, 80);
        if (seed.name.isEmpty()) seed.name = "Klang";
        return ok();
    }
    if (name == "histCap") {
        history.setCapacity(int(a["n"]));
        ++version;
        return stateVar();
    }
    if (name == "noteOn" || name == "noteOff") {
        const int nn = juce::jlimit(0, 127, int(a["n"]));
        const int ch = bool(a["raw"]) ? 16 : 15;  // 15: never a layer of the track; 16: play exactly this note, no one-finger chord
        auto m = name == "noteOn" ? juce::MidiMessage::noteOn(ch, nn, float(juce::jlimit(0.05, 1.0, double(a["v"]))))
                                  : juce::MidiMessage::noteOff(ch, nn);
        m.setTimeStamp(juce::Time::getMillisecondCounterHiRes() * 0.001);
        uiNotes.addMessageToQueue(m);
        return true;
    }
    if (name == "presets") {
        juce::Array<juce::var> out;
        for (const auto& p : factoryPresets()) {
            auto* x = new juce::DynamicObject();
            x->setProperty("name", juce::String::fromUTF8(p.name.c_str()));
            x->setProperty("cat", juce::String::fromUTF8(p.category.c_str()));
            out.add(juce::var(x));
        }
        return out;
    }
    if (name == "preset") {
        const auto want = a["name"].toString();
        for (const auto& p : factoryPresets()) {
            if (juce::String::fromUTF8(p.name.c_str()) != want) continue;
            pushHistory();
            auto locks = seed.locks;
            const auto song = seed.song;                // the snippets stay on their branches
            const auto ast = seed.ast;
            seed = makeInitSeed();
            seed.song = song;
            seed.ast = ast;
            seed.genes = p.genes;
            seed.name = want;
            seed.locks = locks;
            reseed();
            ok();
            dirty = false;
            return stateVar();
        }
        return false;
    }
    if (name == "lib.list") return juce::var(library.list());
    if (name == "lib.save") {
        if (a["asNew"]) {
            seed.uuid = juce::Uuid().toDashedString();
            if (a["name"].toString().isNotEmpty()) seed.name = a["name"].toString().substring(0, 80);
        }
        const bool saved = library.save(seed);
        if (saved) dirty = false;
        ++version;
        auto s = stateVar();
        s.getDynamicObject()->setProperty("saved", saved);
        return s;
    }
    if (name == "lib.load") {
        Seed s;
        if (!library.load(a["uuid"].toString().trim(), s)) return false;
        pushHistory();
        seed = s;
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
        changed();
        dirty = false;
        return stateVar();
    }
    if (name == "lib.delete") return library.remove(a["uuid"].toString());
    if (name == "export") return juce::JSON::toString(seedToVar(seed));
    if (name == "import") {
        Seed s;
        if (!seedFromVar(juce::JSON::parse(a["json"].toString()), s)) return false;
        pushHistory();
        seed = s;
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
        return ok();
    }
    handled = false;
    return {};
}

// ===========================================================================
// Harmony undo. Fast changes of the same control count as one step.
// ===========================================================================
void KeimlingProcessor::remember(const juce::String& tag, bool withSound) {
    auto& h = hHistory_[size_t(soundSlot_)];
    const auto now = juce::Time::getMillisecondCounter();
    const bool same = tag.isNotEmpty() && tag == h.lastTag && now - h.lastTime < 1000;
    h.lastTag = tag;
    h.lastTime = now;
    if (same) return;
    std::lock_guard<std::mutex> lock(bankMutex_);
    if (withSound) storeSoundInSlot(soundSlot_);
    h.undo.push_back({bank_.active(), withSound});
    if (h.undo.size() > 50) h.undo.pop_front();
    h.redo.clear();
}

bool KeimlingProcessor::undoHarmony(bool redo) {
    auto& h = hHistory_[size_t(soundSlot_)];
    auto& from = redo ? h.redo : h.undo;
    auto& to = redo ? h.undo : h.redo;
    if (from.empty()) return false;
    HEdit e = std::move(from.back());
    from.pop_back();
    h.lastTag = {};
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        storeSoundInSlot(soundSlot_);
        auto& s = bank_.active();
        to.push_back({s, e.withSound});
        if (!e.withSound) e.seed.soundJson = s.soundJson;  // sound has its own undo
        s = std::move(e.seed);
        if (e.withSound) loadSoundFromSlot(soundSlot_);
    }
    if (e.withSound) soundReplaced();
    pushHarmony();
    return true;
}

// ===========================================================================
// Harmony: slots, stages, chords ("h." commands)
// ===========================================================================
juce::var KeimlingProcessor::harmonyVar() const {
    using namespace keimling;
    std::lock_guard<std::mutex> lock(bankMutex_);
    const int slot = bank_.activeSlot();
    const HSeed& s = bank_.seed(slot);
    auto* o = new juce::DynamicObject();
    const juce::var root(o);
    o->setProperty("v", harmonyVersion_.load());
    o->setProperty("cv", chordsVersion_.load());
    o->setProperty("slot", slot);
    o->setProperty("clip", clip_.beats > 0.0 ? clip_.version : 0);  // shows the notes of a linked clip
    o->setProperty("send", bool(onSendToTrack));
    o->setProperty("track", trackMode());                      // plays the notes of its track
    o->setProperty("writes", bool(onChordsEdited));            // new chords go into the track
    juce::Array<juce::var> slots;
    for (int i = 0; i < kNumSeedSlots; ++i) slots.add(u8(bank_.seed(i).name));
    o->setProperty("slots", slots);
    o->setProperty("name", u8(s.name));
    o->setProperty("strain", u8(s.strain));
    o->setProperty("uuid", juce::String(s.uuid));
    juce::Array<juce::var> g;
    for (float x : s.genome) g.add(r4(x));
    o->setProperty("genes", g);
    o->setProperty("key", detail::geneIndex(s.genome[gene::Key], 12));
    o->setProperty("scale", detail::geneIndex(s.genome[gene::Scale], int(ScaleType::Count)));
    o->setProperty("prog", s.progression);
    o->setProperty("fixed", int(s.fixedChords.size()));
    o->setProperty("ai", aiVar());
    o->setProperty("turns", s.turns);                // chord changes inside the bar
    o->setProperty("turnAmount", r4(s.turnAmount));
    o->setProperty("quantize", s.quantize);
    o->setProperty("written", !s.composed.empty());  // chords proposed by the language model
    o->setProperty("stage", int(s.currentStage));
    o->setProperty("autoAdvance", s.autoAdvance);
    o->setProperty("loopStages", s.loopStages);
    o->setProperty("loopBars", s.loopBars);
    juce::Array<juce::var> stages;
    for (int i = 0; i < kNumStages; ++i) {
        const auto& st = s.stages[size_t(i)];
        auto* x = new juce::DynamicObject();
        x->setProperty("on", st.on);
        x->setProperty("lanes", st.lanes);
        x->setProperty("drums", st.drums);
        x->setProperty("lengthBars", st.lengthBars);
        x->setProperty("density", r4(st.density));
        x->setProperty("velocity", r4(st.velocity));
        x->setProperty("octaveShift", st.octaveShift);
        x->setProperty("swing", r4(st.swing));
        x->setProperty("mutationRate", r4(st.mutationRate));
        x->setProperty("brightness", r4(st.brightness));
        x->setProperty("chordComplexity", r4(st.chordComplexity));
        stages.add(juce::var(x));
    }
    o->setProperty("stages", stages);
    juce::Array<juce::var> layers;
    for (const auto& n : s.layerSounds) layers.add(u8(n));
    o->setProperty("layers", layers);
    juce::Array<juce::var> path, voices;
    for (const auto& st : phasePath(s).steps) {
        juce::Array<juce::var> x;
        x.add(st.stage);
        x.add(st.bars);
        path.add(juce::var(x));
    }
    juce::Array<juce::var> parts, lines;
    for (bool b : s.parts) parts.add(b);
    for (const auto& l : s.lines) lines.add(laneOf(size_t(l.part)));
    o->setProperty("parts", parts);                  // do bass, pad and arpeggio play?
    o->setProperty("lines", lines);                  // lanes with a composed line
    // Phases the clip in the track does not reach yet.
    o->setProperty("clipShort", clip_.beats > 0.0 && s.autoAdvance && onFitClip && clip_.beats < double(phasePath(s).bars()) * 4.0 - 0.01 && clip_.beats < 1023.0 ? int(clip_.beats / 4.0 + 0.01) : 0);
    o->setProperty("canJoin", bool(onJoin));
    o->setProperty("path", path);                    // the phases as they follow each other
    o->setProperty("wild", s.phaseShuffle);
    for (const auto& vo : s.voices) {
        auto* x = new juce::DynamicObject();
        x->setProperty("on", vo.on);
        x->setProperty("level", r4(vo.level));
        x->setProperty("density", r4(vo.density));
        x->setProperty("feel", r4(vo.feel));
        x->setProperty("gate", r4(vo.gate));
        x->setProperty("octave", vo.octave);
        x->setProperty("sound", u8(vo.sound));
        voices.add(juce::var(x));
    }
    o->setProperty("voices", voices);
    auto* kick = new juce::DynamicObject();
    o->setProperty("kick", juce::var(kick));
    kick->setProperty("on", s.kick.on);
    kick->setProperty("sample", u8(s.kick.sample));
    kick->setProperty("level", r4(s.kick.level));
    kick->setProperty("tune", r4(s.kick.tune));
    kick->setProperty("decay", r4(s.kick.decay));
    kick->setProperty("keyed", s.kick.keyed);        // tuned to the key of the song
    kick->setProperty("room", r4(s.kick.room));      // how far it pushes the others back
    juce::Array<juce::var> drums, seqs;
    for (const auto& d : s.drums) {
        auto* x = new juce::DynamicObject();
        x->setProperty("on", d.on);
        x->setProperty("level", r4(d.level));
        x->setProperty("density", r4(d.density));
        const auto* rec = kickSample(d.sample, int(&d - s.drums.data()));  // "" = the first one of its kind
        x->setProperty("sample", rec != nullptr ? juce::String(rec->id) : u8(d.sample));
        drums.add(juce::var(x));
    }
    o->setProperty("drums", drums);                  // hat, shaker, clap
    for (const auto& q : s.sequences) seqs.add(u8(q));
    o->setProperty("sequences", seqs);               // one for each lane without the drums
    o->setProperty("hand", int(s.hand.size()));
    const auto mark = chordMark(slot);
    o->setProperty("ask", mark != settled_[size_t(slot)] && mark != later_[size_t(slot)]);  // where shall the new chords be kept?
    auto* p = new juce::DynamicObject();
    o->setProperty("p", juce::var(p));
    for (const auto& w : watched_) p->setProperty(w.p->getParameterID(), r4(w.raw->load()));
    juce::Array<juce::var> macros;
    for (size_t m = 0; m < size_t(numMacros); ++m) {
        auto* x = new juce::DynamicObject();
        auto* t = new juce::DynamicObject();
        x->setProperty("name", macroNames_[m]);
        x->setProperty("t", juce::var(t));
        for (const auto& mt : shared.macros[m])
            if (mt.gene >= 0) t->setProperty(juce::Identifier(juce::String(mt.gene)), r4(mt.depth));
        macros.add(juce::var(x));
    }
    o->setProperty("macros", macros);
    const auto& h = hHistory_[size_t(slot)];
    o->setProperty("undo", int(h.undo.size()));
    o->setProperty("redo", int(h.redo.size()));
    o->setProperty("folder", u8(keimling::pathToUtf8(const_cast<SeedBank&>(bank_).store().directory())));
    return root;
}

// The place of a chord inside its bar in sixteenths, as in FixedChord.
static int posOf(const keimling::BarSlot& c, int beatsPerBar = 4) { return int(std::lround((c.startBeat - c.bar * beatsPerBar) * 4.0)); }

// Chords of one stage: [start, length, name, bar, pos, fixed, 0, stage, notes by hand].
juce::var KeimlingProcessor::chordsVar(int stage) const {
    using namespace keimling;
    std::vector<FixedChord> fixed;
    std::vector<bool> hand(size_t(kMaxBars), false);
    int slot;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        slot = bank_.activeSlot();
        fixed = bank_.seed(slot).fixedChords;
        for (const auto& h : bank_.seed(slot).hand) hand[size_t(h.bar)] = true;
    }
    const auto ls = std::atomic_load(&live_[size_t(slot)]);
    if (!ls) return {};
    const auto& snap = ls->stage[size_t(stage)];
    auto* o = new juce::DynamicObject();
    const juce::var root(o);
    juce::Array<juce::var> chords;
    for (const auto& c : snap.arrangement.chords) {
        const int pos = posOf(c, snap.beatsPerBar);
        const bool f = std::any_of(fixed.begin(), fixed.end(), [&](const auto& x) { return x.bar == c.bar && x.pos == pos; });
        juce::Array<juce::var> x;
        x.add(c.startBeat);
        x.add(c.lengthBeats);
        x.add(juce::String(c.chord.name()));
        x.add(c.bar);
        x.add(pos);
        x.add(f ? 1 : 0);
        x.add(0);
        x.add(stage);
        x.add(hand[size_t(juce::jlimit(0, kMaxBars - 1, c.bar))] ? 1 : 0);
        chords.add(juce::var(x));
    }
    o->setProperty("s", stage);
    o->setProperty("cv", chordsVersion_.load());
    o->setProperty("chords", chords);
    o->setProperty("loopLen", snap.loopLengthBeats);
    o->setProperty("bpb", snap.beatsPerBar);
    o->setProperty("notes", int(snap.notes.size()));
    return root;
}

// Notes that start in [from, to): flat list part, pitch, start * 96, length * 96, velocity.
juce::var KeimlingProcessor::notesVar(int stage, double from, double to) const {
    const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
    juce::Array<juce::var> out;
    if (!ls) return out;
    for (const auto& n : ls->stage[size_t(stage)].notes) {
        if (n.startBeat < from || n.startBeat >= to) continue;
        if (out.size() >= 5 * 3000) break;
        out.add(int(n.part));
        out.add(n.pitch);
        out.add(int(std::lround(n.startBeat * 96)));
        out.add(int(std::lround(n.lengthBeats * 96)));
        out.add(n.velocity);
    }
    return out;
}

// What could stand at this place instead: every playable chord of the key, best
// fit between its neighbours first. The notes are there for listening.
juce::var KeimlingProcessor::choicesVar(int stage, int bar, int pos, const juce::var& draft) const {
    using namespace keimling;
    HSeed s;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        s = bank_.seed(bank_.activeSlot());
    }
    juce::Array<juce::var> out;
    Arrangement arr;
    if (draft.size() > 0) {  // the bar as the note window has it
        applyDraft(s, stage, bar, draft);
        arr = buildSnapshot(s, Stage(stage), 0.0f, false).arrangement;
    } else if (const auto ls = std::atomic_load(&live_[size_t(soundSlot_)])) arr = ls->stage[size_t(stage)].arrangement;
    const auto& chords = arr.chords;
    size_t at = chords.size();
    for (size_t i = 0; i < chords.size(); ++i)
        if (chords[i].bar == bar && posOf(chords[i]) == pos) at = i;
    if (at == chords.size()) return out;
    const auto& cur = chords[at].chord;
    const auto& before = chords[(at + chords.size() - 1) % chords.size()].chord;
    const auto& after = chords[(at + 1) % chords.size()].chord;
    const auto g = playGenome(s, Stage(stage));
    const ChordGenerator gen(arr.keyPc, arr.scale);
    const int centre = 54 + detail::geneIndex(g[gene::Register], 19);
    struct Item { const Chord* c; double fit; std::vector<int> notes; };
    std::vector<Item> items;
    for (const auto& c : gen.playableChords()) {
        auto v = gen.voice(c.rootPc, c.typeIndex, before.notes, centre);
        if (v.empty()) v = gen.voice(c.rootPc, c.typeIndex, {}, centre);
        if (v.empty()) continue;
        items.push_back({&c, Arranger::fit(before.degree, c.degree, after.degree, g[gene::Tension], scaleSteps(ScaleType(detail::geneIndex(g[gene::Scale], int(ScaleType::Count))))[2] == 3), v});
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.fit > b.fit; });
    for (const auto& it : items) {
        auto* x = new juce::DynamicObject();
        x->setProperty("n", juce::String(it.c->name()));
        x->setProperty("d", it.c->degree);
        x->setProperty("t", it.c->typeIndex);
        x->setProperty("f", r4(float(it.fit)));
        x->setProperty("cur", it.c->degree == cur.degree && it.c->typeIndex == cur.typeIndex);
        juce::Array<juce::var> notes;
        for (int n : it.notes) notes.add(n);
        x->setProperty("notes", notes);
        out.add(juce::var(x));
    }
    return out;
}

// One loop as a MIDI file with a track for bass, pad and arpeggio and one for each branch that plays along.
juce::var KeimlingProcessor::exportMidi(int stage) {
    const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
    if (!ls) return false;
    std::string title;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        title = bank_.active().name;
    }
    const auto& snap = ls->stage[size_t(stage)];
    constexpr double tpq = 960.0;
    juce::MidiFile file;
    file.setTicksPerQuarterNote(int(tpq));
    static const char* names[kLanes] = {"Bass", "Pad", "Arpeggio", "Harmonie", "Melodie", "Arpeggio 2", "Schlagzeug"};
    const int transpose = int(pTranspose->load());
    for (int lane = 0; lane < kLanes; ++lane) {
        const int part = int(keimling::partOfLane(lane));
        if (lane >= kLayers && std::none_of(snap.notes.begin(), snap.notes.end(), [&](const auto& n) { return int(n.part) == part; })) continue;
        juce::MidiMessageSequence seq;
        seq.addEvent(juce::MidiMessage::textMetaEvent(3, names[lane]));
        if (part == 0) {
            seq.addEvent(juce::MidiMessage::tempoMetaEvent(int(std::lround(60.0e6 / double(pTempo->load())))));
            seq.addEvent(juce::MidiMessage::timeSignatureMetaEvent(snap.beatsPerBar, 4));
        }
        for (const auto& n : snap.notes) {
            if (int(n.part) != part) continue;
            const int pitch = juce::jlimit(0, 127, n.pitch + (part == kKick ? 0 : transpose));
            const double end = std::min(n.startBeat + n.lengthBeats, snap.loopLengthBeats);
            seq.addEvent(juce::MidiMessage::noteOn(part + 1, pitch, juce::uint8(n.velocity)), n.startBeat * tpq);
            seq.addEvent(juce::MidiMessage::noteOff(part + 1, pitch), std::max(n.startBeat + 0.01, end) * tpq);
        }
        seq.sort();
        seq.updateMatchedPairs();
        file.addTrack(seq);
    }
    for (int b = 0; b < kAst; ++b) {  // branches that play a snippet of a song
        const auto& notes = ls->astNotes[size_t(stage)][size_t(b)].notes;
        if (notes.empty()) continue;
        juce::MidiMessageSequence seq;
        seq.addEvent(juce::MidiMessage::textMetaEvent(3, "Ast " + juce::String(b + 1)));
        const int ch = kAstPart + 1 + b;
        for (const auto& n : notes) {
            const int pitch = juce::jlimit(0, 127, n.pitch + transpose);
            seq.addEvent(juce::MidiMessage::noteOn(ch, pitch, juce::uint8(n.velocity)), n.startBeat * tpq);
            seq.addEvent(juce::MidiMessage::noteOff(ch, pitch), (n.startBeat + n.lengthBeats) * tpq);
        }
        seq.sort();
        seq.updateMatchedPairs();
        file.addTrack(seq);
    }
    auto dir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Keimling").getChildFile("MIDI");
    if (!dir.createDirectory()) return false;
    auto name = juce::File::createLegalFileName(u8(title)).trim();
    if (name.isEmpty()) name = "Keimling";
    const auto f = dir.getNonexistentChildFile(name + " " + juce::String::fromUTF8(kStageNames[stage]), ".mid");
    {
        juce::FileOutputStream out(f);
        if (!out.openedOk() || !file.writeTo(out)) return false;
    }
    return f.getFullPathName();
}

namespace {
// Name of the chord that sounds in a stretch of a clip: the root and type whose
// tones cover the most sounding time. The lowest note counts as a hint for the root.
juce::String chordNameOf(const std::vector<KeimlingProcessor::TrackNote>& notes, double from, double to) {
    std::array<double, 12> w{};
    int lowest = 128;
    double sum = 0.0;
    for (const auto& n : notes) {
        const double len = std::min(to, n.start + n.length) - std::max(from, n.start);
        if (len <= 0.0) continue;
        // Passing notes of bass and arpeggio say less about the chord than the pad.
        if (n.part == int(keimling::Part::Kick)) continue;
        const double x = len * (n.part == 0 || n.part >= 2 ? 0.4 : 1.0);
        w[size_t(((n.pitch % 12) + 12) % 12)] += x;
        sum += x;
        lowest = std::min(lowest, n.pitch);
    }
    if (sum <= 0.0) return juce::String::fromUTF8("–");
    double best = -1e9;
    juce::String name;
    for (int root = 0; root < 12; ++root)
        for (const auto& t : keimling::chordTypes()) {
            double in = 0.0, missing = 0.0;
            for (int iv : t.intervals) {
                const double x = w[size_t((root + iv) % 12)];
                in += x;
                if (x < 0.04 * sum) missing += iv == 7 ? 0.1 : 0.3;  // a missing fifth is common
            }
            const double score = in / sum - missing - 0.03 * double(t.intervals.size()) + (lowest % 12 == root ? 0.12 : 0.0);
            if (score > best) { best = score; name = juce::String(keimling::pitchClassName(root)) + t.suffix; }
        }
    return name;
}
}  // namespace

// Chords of the linked clip: [start, length, name, bar, pos, fixed, edited, stage].
// Bar and pos point into the loop of the stage, so a click edits that chord.
juce::var KeimlingProcessor::clipChordsVar() const {
    using namespace keimling;
    juce::Array<juce::var> chords;
    std::vector<FixedChord> fixed;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        fixed = bank_.seed(bank_.activeSlot()).fixedChords;
    }
    const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
    const int phase = int(phaseP_.raw->load());
    const int bpb = ls ? ls->stage[0].beatsPerBar : 4;
    for (int64_t bar = 0; ls && double(bar * bpb) < clip_.beats - 1e-9; ++bar) {
        const int stage = phase > 0 ? phase - 1 : ls->path.at(bar).stage;
        const auto& snap = ls->stage[size_t(stage)];
        const int inLoop = int(bar % std::max(1, int(std::lround(snap.loopLengthBeats)) / bpb));
        const bool edited = std::find(clip_.edited.begin(), clip_.edited.end(), int(bar)) != clip_.edited.end();
        for (const auto& c : snap.arrangement.chords) {
            if (c.bar != inLoop) continue;
            const double offset = c.startBeat - c.bar * bpb, start = double(bar * bpb) + offset;
            if (start >= clip_.beats) continue;
            const int pos = posOf(c, bpb);
            const double len = std::min(c.lengthBeats, clip_.beats - start);
            const bool f = std::any_of(fixed.begin(), fixed.end(), [&](const auto& x) { return x.bar == c.bar && x.pos == pos; });
            juce::Array<juce::var> x;
            x.add(start);
            x.add(len);
            x.add(edited ? chordNameOf(clip_.notes, start, start + len) : juce::String(c.chord.name()));
            x.add(c.bar);
            x.add(pos);
            x.add(f ? 1 : 0);
            x.add(edited ? 1 : 0);
            x.add(stage);
            chords.add(juce::var(x));
        }
    }
    auto* o = new juce::DynamicObject();
    o->setProperty("chords", chords);
    o->setProperty("loopLen", clip_.beats);
    o->setProperty("bpb", bpb);
    o->setProperty("notes", int(clip_.notes.size()));
    o->setProperty("clip", clip_.version);
    o->setProperty("cv", chordsVersion_.load());
    o->setProperty("start", clip_.start);
    return juce::var(o);
}

juce::var KeimlingProcessor::clipNotesVar(double from, double to) const {
    juce::Array<juce::var> out;
    for (const auto& n : clip_.notes) {
        if (n.start < from || n.start >= to) continue;
        if (out.size() >= 5 * 3000) break;
        out.add(n.part);
        out.add(n.pitch);
        out.add(int(std::lround(n.start * 96)));
        out.add(int(std::lround(n.length * 96)));
        out.add(n.velocity);
    }
    return out;
}

juce::var KeimlingProcessor::positionVar() const {
    auto* o = new juce::DynamicObject();
    o->setProperty("b", r4(float(loopBeat_.load())));
    o->setProperty("r", running_.load());
    o->setProperty("s", playStage_.load());
    o->setProperty("bar", playBar_.load());
    o->setProperty("st", playStep_.load());               // which step of the path
    o->setProperty("au", r4(float(auditionBeat_.load())));  // listening to a bar between its neighbours, -1 = no
    o->setProperty("a", r4(float(songBeat_.load())));  // beat of the song, or of the preview
    o->setProperty("h", hostPlaying_.load());
    return juce::var(o);
}

juce::var KeimlingProcessor::editHarmony(const juce::String& tag, const std::function<void(HSeed&)>& fn) {
    remember(tag);  // the same tag in quick succession is the same undo step
    edited();
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        HSeed& s = bank_.active();
        fn(s);
        keimling::sanitise(s);
    }
    pushHarmony();
    ++harmonyVersion_;
    harmonyDirty_.store(false);
    rebuildSlot(soundSlot_);
    return harmonyVar();
}

// ---------------------------------------------------------------------------
// Variations and sounds, made here or with a language model
// ---------------------------------------------------------------------------
static std::array<std::string, 3> grownFor(const keimling::Seed& s, uint64_t dice, const ai::Scene& now) {
    std::array<Character, 3> want;
    for (int i = 0; i < 3; ++i) want[size_t(i)] = characterOf(i, now.dna, s, juce::uint32(dice >> 16));
    return growLayers(now.dna, want, juce::uint32(dice), now.sound);
}

// Layers that play a snippet of a song keep it when everything else is thrown again.
std::array<std::string, 3> KeimlingProcessor::keepSnippets(const std::array<std::string, 3>& now, std::array<std::string, 3> next) const {
    for (size_t i = 0; i < now.size(); ++i) {
        int b = -1;
        float t = 0;
        if (seed.song.isNotEmpty() && parseBranch(now[i], b, t) && seed.ast[size_t(b)].snippet.isNotEmpty()) next[i] = now[i];
    }
    return next;
}

void KeimlingProcessor::localVariation(bool everything) {
    const auto r = dice();
    editHarmony({}, [&](HSeed& s) {
        keimling::Rng rng(r);
        if (everything) keimling::throwGenes(s.genome, rng);  // the song's key stays
        s = keimling::vary(s, everything ? rng.next() : r);
        for (auto& q : s.sequences) if (q.rfind("grown:", 0) == 0) q = keimling::sequences::growId(rng.next());  // a grown one grows anew
        keimling::shapeSong(s, r);
        if (everything) s.layerSounds = keepSnippets(s.layerSounds, grownFor(s, r, *scene({true, true, true})));
    });
}

juce::String KeimlingProcessor::growVoice(int lane, const HSeed& s) {
    return u8(grownFor(s, dice(), *scene({true, true, true}))[size_t(kindOf(lane))]);
}

void KeimlingProcessor::growHere(const std::array<bool, 3>& layers) {
    const auto now = scene(layers);
    const auto r = dice();
    editHarmony({}, [&](HSeed& s) {
        const auto grown = grownFor(s, r, *now);
        for (size_t i = 0; i < grown.size(); ++i)
            if (layers[i]) s.layerSounds[i] = grown[i];
    });
}

// The same steps as updatePatches() on the audio thread.
std::shared_ptr<ai::Scene> KeimlingProcessor::scene(const std::array<bool, 3>& layers) const {
    auto out = std::make_shared<ai::Scene>();
    auto& sc = *out;
    sc.dna = seed.genes;
    sc.grow = layers;
    const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
    if (!ls) return out;
    const double bpm = double(hostPlaying_.load() ? songBpm_.load() : pTempo->load());
    const auto stage = size_t(juce::jlimit(0, int(ls->stage.size()) - 1, playStage_.load()));
    const Genome own = patchAt(seed.genes, seed.locks, branches, selBranch(), selGrowth());
    for (size_t i = 0; i < size_t(kLayers); ++i) {
        Genome g = ls->hasSound[i] ? ls->sound[i] : own;
        sc.source[i] = ls->hasSound[i] ? "a factory sound" : "the DNA of the seed itself";
        if (const auto& ob = ls->onBranch[i]; ob.branch >= 0) {
            g = patchAt(seed.genes, seed.locks, branches, ob.branch, ob.growth);
            sc.source[i] = "a mutation of the DNA";
        } else if (ls->grown[i].on) {
            g = grownSound(ls->grown[i], seed.genes);
            sc.source[i] = "grown from the DNA";
        }
        g[F1C] = juce::jlimit(0.0f, 1.0f, g[F1C] + (ls->stage[stage].brightness - 0.5f) * 0.4f);
        fitLane(g, int(i), bpm, ls->kick.on);
        for (size_t m = 0; m < size_t(numMacros); ++m)
            for (const auto& t : shared.macros[m])
                if (t.gene >= 0) g[size_t(t.gene)] = juce::jlimit(0.0f, 1.0f, g[size_t(t.gene)] + pMacro[m]->load() * t.depth);
        sc.sound[i] = g;
        sc.gain[i] = laneAudible(int(i)) ? pLevel[i]->load() * ls->trim[i] * branchGain_[i].load() : 0.0f;
    }
    for (size_t m = 0; m < size_t(numMacros); ++m)
        if (const float v = pMacro[m]->load(); v > 0.01f)
            sc.macros << (sc.macros.isEmpty() ? "" : ", ") << macroNames_[m] << " " << juce::roundToInt(v * 100.0f) << " %";
    static const char* const names[] = {"harmony voice", "melody", "second arpeggio"};
    for (size_t i = 0; i < size_t(keimling::kNumVoices); ++i) {
        const size_t s = size_t(kExtra) + i;
        if (!ls->extra[i].on || !ls->hasSound[s] || !laneAudible(kLayers + int(i))) continue;
        Genome g = ls->grown[s].on ? grownSound(ls->grown[s], seed.genes)
                 : ls->onBranch[s].branch >= 0 ? patchAt(seed.genes, seed.locks, branches, ls->onBranch[s].branch, ls->onBranch[s].growth) : ls->sound[s];
        fitLane(g, kindOf(kLayers + int(i)), bpm, ls->kick.on);
        sc.more.push_back({int(s), g, ls->extra[i].level * branchGain_[s].load(), names[i]});
    }
    sc.kick = ls->kick.on && laneAudible(6);
    // An early stage may leave a layer out; then the last one shows them all.
    auto complete = [](const keimling::PlaySnapshot& p) {
        std::array<bool, 3> has{};
        for (const auto& n : p.notes) if (size_t(n.part) < 3) has[size_t(n.part)] = true;
        return has[0] && has[1] && has[2];
    };
    const auto& snap = complete(ls->stage[stage]) ? ls->stage[stage] : ls->stage[size_t(keimling::Stage::Bluehen)];
    for (const auto& n : snap.notes) if (n.part != keimling::Part::Kick) sc.notes.push_back(n);
    sc.loopBeats = snap.loopLengthBeats;
    sc.bpm = bpm;
    sc.reverb = pReverb->load();
    sc.reverbSize = pRevSize->load();
    sc.transpose = int(pTranspose->load());
    return out;
}

// Null when parts of a song play along: they never leave this computer.
std::shared_ptr<ai::Player> KeimlingProcessor::player() const {
    const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
    if (!ls || seed.song.isNotEmpty()) return nullptr;
    auto out = std::make_shared<ai::Player>();
    out->dna = seed.genes;
    out->own.fill(patchAt(seed.genes, seed.locks, branches, selBranch(), selGrowth()));
    for (int lane = 0; lane < 6; ++lane) {
        const auto i = size_t(keimling::partOfLane(lane));
        if (ls->hasSound[i]) out->own[size_t(lane)] = ls->onBranch[i].branch >= 0 ? patchAt(seed.genes, seed.locks, branches, ls->onBranch[i].branch, ls->onBranch[i].growth) : ls->sound[i];
        if (lane < kLayers) out->level[i] = laneAudible(lane) ? pLevel[i]->load() * branchGain_[i].load() : 0.0f;
    }
    out->bpm = double(hostPlaying_.load() ? songBpm_.load() : pTempo->load());
    out->reverb = pReverb->load();
    out->reverbSize = pRevSize->load();
    out->density = pDensity->load();
    out->transpose = int(pTranspose->load());
    return out;
}

bool KeimlingProcessor::askEar(const std::array<bool, 3>& layers) {
    // Parts of a song never leave this computer. The model would also hear the oscillators instead of the snippets.
    if (seed.song.isNotEmpty()) return false;
    if (!ai::loadSettings().on || !ai::key::present()) return false;
    ai::Request q;
    q.listen = true;
    q.dice = dice();
    q.scene = scene(layers);
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        q.seed = bank_.active();
    }
    asked_ = {true, false, true, false, false, layers, soundSlot_, editCount_.load()};
    ai_.start(std::move(q));
    ++harmonyVersion_;
    return true;
}

int KeimlingProcessor::lanesInUse() const {
    const auto s = activeSeed();
    int bits = s.kick.on ? 1 << 6 : 0;
    for (size_t i = 0; i < 3; ++i) bits |= (s.parts[i] ? 1 << i : 0) | (s.voices[i].on ? 8 << i : 0);
    return bits;
}

bool KeimlingProcessor::askParts(std::vector<int> lanes) {
    const auto set = ai::loadSettings();
    if (!set.on || !ai::key::present()) return false;
    if (asked_.open && asked_.slot == soundSlot_ && !asked_.parts.empty())  // two tracks added in a row are one question
        lanes.insert(lanes.end(), asked_.parts.begin(), asked_.parts.end());
    const auto s = activeSeed();
    const int bits = lanesInUse();
    std::sort(lanes.begin(), lanes.end());
    lanes.erase(std::unique(lanes.begin(), lanes.end()), lanes.end());
    lanes.erase(std::remove_if(lanes.begin(), lanes.end(), [&](int l) { return l < 0 || l >= kLanes || !(bits >> l & 1) || !keimling::canHaveLine(keimling::partOfLane(l)); }), lanes.end());
    if (lanes.empty()) return false;
    ai::Request q;
    q.model = set.model;
    q.dice = dice();
    q.seed = s;
    q.parts.lanes = lanes;
    const auto& prog = keimling::progressions()[size_t(s.progression)];
    q.parts.style = *prog.group ? juce::String::fromUTF8(prog.group) : u8(s.strain == "Basis" ? std::string("electronic") : s.strain);
    if (onAround) q.parts.around = onAround();
    q.player = player();
    asked_ = {true, false, false, false, false, {}, soundSlot_, editCount_.load()};
    asked_.parts = lanes;
    ai_.start(std::move(q));
    ++harmonyVersion_;
    return true;
}

// Harmony, melody and second arpeggio, and every part that already has a composed line.
bool KeimlingProcessor::adaptParts() {
    std::vector<int> lanes{3, 4, 5};
    for (const auto& l : activeSeed().lines) lanes.push_back(keimling::laneOf(l.part));
    return askParts(lanes);
}

void KeimlingProcessor::joinSong(const HSeed& song, bool fresh, int taken) {
    const auto r = dice();
    editHarmony({}, [&](HSeed& s) {
        s.genome = song.genome;
        s.randomSeed = song.randomSeed;
        s.progression = song.progression;
        s.fixedChords = song.fixedChords;
        s.composed = song.composed;
        s.stableChords = song.stableChords;
        s.phrased = song.phrased;
        s.turns = song.turns;
        s.turnAmount = song.turnAmount;
        s.turnSeed = song.turnSeed;
        s.quantize = song.quantize;
        s.loopBars = song.loopBars;
        s.hand.clear();  // was written over other chords
        for (size_t i = 0; i < s.stages.size(); ++i) {
            const int lanes = s.stages[i].lanes;
            s.stages[i] = song.stages[i];
            s.stages[i].lanes = fresh ? keimling::kAllLanes : lanes;
        }
        s.currentStage = song.currentStage;
        s.autoAdvance = song.autoAdvance;
        s.loopStages = song.loopStages;
        s.phaseShuffle = song.phaseShuffle;
        s.phaseSeed = song.phaseSeed;
        if (!fresh) return;
        // Two parts the song does not have yet. When it has them all: another melody, an octave up.
        s.parts = {false, false, false};
        s.lines.clear();
        int want = 2;
        for (int lane : {0, 1, 2, 4, 3, 5}) {
            if (want == 0 || (taken >> lane & 1)) continue;
            --want;
            if (lane < 3) s.parts[size_t(lane)] = true;
            else s.voices[size_t(lane - 3)].on = true;
        }
        const bool all = want == 2;
        if (all) { s.voices[1].on = true; s.voices[1].octave = 1; s.voices[1].density = 0.35f; }
        static const char* const sounds[3][4] = {{"Streicher", "Orgelnebel", "Glas-Pad", "Warmes Pad"},
                                                 {"Falter-Lead", "Weicher Lead", "Vibraphon", "Rechteck-Lead"},
                                                 {"Pluck", "Marimba", "Tropen-Zupfer", "Spieluhr"}};
        for (size_t i = 0; i < 3; ++i) {
            auto& x = s.voices[i];
            if (!x.on) continue;
            x.dice = r + i + 1;
            for (size_t k = 0; k < 4; ++k) {
                x.sound = sounds[i][(k + size_t(r >> 8)) % 4];
                if (x.sound != song.voices[i].sound) break;
            }
        }
    });
    settle(soundSlot_);  // the chords of the song, nobody has to answer for them
    if (fresh) hHistory_[size_t(soundSlot_)] = {};
}

bool KeimlingProcessor::askAi(bool everything, bool turnsOnly) {
    const auto set = ai::loadSettings();
    if (!set.on || !ai::key::present()) return false;
    ai::Request q;  // the key is read on the other thread, the keychain may ask the user first
    q.model = set.model;
    q.everything = everything;
    q.turnsOnly = turnsOnly;
    q.dice = dice();
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        q.seed = bank_.active();
    }
    if (!turnsOnly) {  // the whole song: who plays when, and what is missing
        q.song = true;
        q.mayTime = !trackMode();  // on a track the clip has its length already
        if (onTaken) q.mayPlay &= ~(onTaken() & 63) | keimling::elementsOf(q.seed);
        if (onTaken && (onTaken() >> 6 & 1) && !q.seed.kick.on) q.mayPlay &= 63;
        if (onAround) q.parts.around = onAround();
        q.player = player();
        const auto& prog = keimling::progressions()[size_t(q.seed.progression)];
        q.parts.style = *prog.group ? juce::String::fromUTF8(prog.group) : u8(q.seed.strain == "Basis" ? std::string("electronic") : q.seed.strain);
    }
    if (everything) {
        keimling::Rng rng(q.dice);
        keimling::throwGenes(q.seed.genome, rng);  // for the genes the model is not asked about
    }
    if (everything) q.scene = scene({true, true, true});
    asked_ = {true, everything, false, turnsOnly, false, {}, soundSlot_, editCount_.load()};
    ai_.start(std::move(q));
    ++harmonyVersion_;
    return true;
}

void KeimlingProcessor::takeAi() {
    ai::Result r;
    if (!ai_.take(r)) return;
    if (!asked_.open) {  // the key was checked
        tell(r.note);
        return;
    }
    asked_.open = false;
    if (asked_.slot != soundSlot_ || asked_.edit != editCount_) {
        tell(u8("Du hast inzwischen etwas geändert, der KI-Vorschlag wurde verworfen."));
        return;
    }
    if (!asked_.parts.empty()) {
        if (r.ok) {
            editHarmony({}, [&](HSeed& s) {
                for (auto& l : r.lines) {
                    if (const int lane = keimling::laneOf(l.part); lane >= 0 && lane < int(s.sequences.size())) s.sequences[size_t(lane)].clear();
                    s.lines.push_back(std::move(l));  // sanitise() keeps the last one of a part
                }
                if (!r.mended) return;
                s.lines = r.seed.lines;
                s.sequences = r.seed.sequences;
                s.trim = r.seed.trim;
                s.voices = r.seed.voices;
                s.layerSounds = keepSnippets(s.layerSounds, r.seed.layerSounds);
            });
            tell(r.note);
        } else tell(r.note + " " + u8("Es bleibt bei der Linie von Keimling."));
        return;
    }
    if (asked_.node) {  // only shown, the user chooses
        juce::Array<juce::var> list;
        for (const auto& i : r.ideas) {
            auto* x = new juce::DynamicObject();
            list.add(juce::var(x));
            x->setProperty("name", i.name);
            x->setProperty("jev", r4(float(i.jev)));
            juce::Array<juce::var> chords, pitches;
            for (const auto& c : i.chords) {
                auto* y = new juce::DynamicObject();
                chords.add(juce::var(y));
                y->setProperty("pos", c.pos);
                y->setProperty("d", c.degree);
                y->setProperty("t", c.typeIndex);
            }
            for (int p : i.pitches) pitches.add(p);
            x->setProperty("chords", chords);
            x->setProperty("pitches", pitches);
        }
        nodeIdeas_ = list;
        ++nodeIdeasId_;
        tell(r.note);
        return;
    }
    if (!r.ok && asked_.listen) {
        growHere(asked_.layers);
        tell(r.note + " " + u8("Die neuen Klänge kommen von Keimling selbst."));
        return;
    }
    if (asked_.listen) {
        editHarmony({}, [&](HSeed& s) { s.layerSounds = r.seed.layerSounds; });
        juce::Array<juce::var> layers;
        for (size_t i = 0; i < r.heard.size(); ++i) {
            auto* x = new juce::DynamicObject();
            layers.add(juce::var(x));
            x->setProperty("heard", r.heard[i]);
            x->setProperty("issue", r.issue[i]);
        }
        auto* o = new juce::DynamicObject();
        aiReport_ = juce::var(o);
        o->setProperty("text", r.note);
        o->setProperty("jev", r.jev);
        o->setProperty("layers", layers);
        tell(r.note);
        return;
    }
    if (asked_.turns) {  // our own changes play already
        if (r.ok) editHarmony({}, [&](HSeed& s) { s.composed = r.seed.composed; });
        const bool more = r.ok && adaptParts();
        tell(more ? r.note + ". " + u8("Die weiteren Spuren passen sich noch an.") : r.ok ? r.note : r.note + " " + u8("Es bleibt bei den Akkordwechseln von Keimling."));
        return;
    }
    if (!r.ok) {
        localVariation(asked_.everything);
        tell(r.note + " Diese Variation kommt von Keimling selbst.");
        return;
    }
    editHarmony({}, [&](HSeed& s) {  // name, phase and everything else that was not asked stay
        s.genome = r.seed.genome;
        s.composed = r.seed.composed;
        s.randomSeed = r.seed.randomSeed;
        s.turnSeed = r.seed.turnSeed;
        s.stableChords = r.seed.stableChords;
        s.phrased = r.seed.phrased;
        s.stages = r.seed.stages;
        s.layerSounds = keepSnippets(s.layerSounds, r.seed.layerSounds);
        s.parts = r.seed.parts;
        s.voices = r.seed.voices;
        s.kick = r.seed.kick;
        s.drums = r.seed.drums;
        s.lines = r.seed.lines;
        s.sequences = r.seed.sequences;
        s.trim = r.seed.trim;
    });
    tell(r.check.isNotEmpty() ? r.check + (r.check.endsWithChar('.') ? " " : ". ") + r.note : r.note);
}

juce::var KeimlingProcessor::aiVar() const {
    auto* o = new juce::DynamicObject();
    o->setProperty("busy", asked_.open);
    o->setProperty("listen", asked_.open && asked_.listen);
    o->setProperty("hears", asked_.open && ai_.listening());   // the finished song is played to the AI
    o->setProperty("node", asked_.open && asked_.node);
    juce::Array<juce::var> parts;
    if (asked_.open) for (int l : asked_.parts) parts.add(l);
    o->setProperty("parts", parts);                 // lanes that wait for a line
    o->setProperty("ideas", nodeIdeas_);            // for the bar in the note window
    o->setProperty("ideasId", nodeIdeasId_);
    o->setProperty("report", aiReport_);
    o->setProperty("note", aiNote_);
    o->setProperty("n", aiNoteId_);
    return juce::var(o);
}

// The key only ever goes in, never back out to the page.
juce::var KeimlingProcessor::aiSettings(const juce::var& a) {
    auto set = ai::loadSettings();
    if (a.hasProperty("on")) set.on = bool(a["on"]);
    if (a.hasProperty("model")) set.model = a["model"].toString();
    if (a.hasProperty("on") || a.hasProperty("model")) {
        ai::saveSettings(set);
        set = ai::loadSettings();
    }
    bool saved = true;
    if (a.hasProperty("key")) {
        const auto k = a["key"].toString().trim();
        saved = ai::key::save(k);
        if (saved && k.isNotEmpty()) {
            if (asked_.open) asked_.open = false;
            ai_.check(k);
        }
    }
    auto* o = new juce::DynamicObject();
    const juce::var root(o);
    o->setProperty("has", ai::key::present());
    o->setProperty("on", set.on);
    o->setProperty("model", set.model);
    o->setProperty("saved", saved);
    juce::Array<juce::var> list;
    for (const auto& m : ai::models()) {
        auto* x = new juce::DynamicObject();
        x->setProperty("id", m.id);
        x->setProperty("name", juce::String::fromUTF8(m.name));
        list.add(juce::var(x));
    }
    o->setProperty("models", list);
    return root;
}

juce::var KeimlingProcessor::recipesVar() const {
    auto* o = new juce::DynamicObject();
    const juce::var root(o);
    juce::Array<juce::var> fac, own;
    for (const auto& f : recipe::factory()) {
        auto* x = new juce::DynamicObject();
        x->setProperty("name", juce::String::fromUTF8(f.name));
        x->setProperty("group", juce::String::fromUTF8(f.group));
        fac.add(juce::var(x));
    }
    for (const auto& f : recipe::list()) {
        auto* x = new juce::DynamicObject();
        x->setProperty("id", f.id);
        x->setProperty("name", f.name);
        own.add(juce::var(x));
    }
    o->setProperty("factory", fac);
    o->setProperty("own", own);
    o->setProperty("opened", openedRecipe_);
    return root;
}

// The dialog behind "Neue Variation". Every choice plays at once; with "ai" the language
// model writes its own chord changes afterwards.
juce::var KeimlingProcessor::recipeCommand(const juce::String& name, const juce::var& a, bool& handled) {
    using namespace keimling;
    handled = true;
    auto askTurns = [&] {
        bool moves;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            moves = bank_.active().turns > 0;
        }
        if (moves && bool(a["ai"])) askAi(false, true);
        return harmonyVar();
    };
    if (name == "h.turns") {  // v: 0, 2, 4, 8 or 16; amount 0..1. The chords on the one stay.
        const auto r = dice();
        editHarmony(a.hasProperty("v") ? juce::String() : juce::String("turnAmount"), [&](HSeed& s) {
            if (a.hasProperty("v")) s.turns = turnGrid(int(a["v"]));
            if (a.hasProperty("amount")) s.turnAmount = juce::jlimit(0.0f, 1.0f, float(a["amount"]));
            s = varyTurns(s, r);
        });
        return askTurns();
    }
    if (name == "h.quantize") {
        const int i = juce::jlimit(0, int(quantizeGrids().size()) - 1, int(a["i"]));
        return editHarmony({}, [&](HSeed& s) { s.quantize = i; });
    }
    if (name == "h.recipes") return recipesVar();
    if (name == "h.recipe") {
        if (a.hasProperty("id")) {
            const auto own = recipe::read(recipe::fileOf(a["id"].toString()));
            if (!own) return false;
            return editHarmony({}, [&](HSeed& s) { recipe::applyOwn(*own, s); });
        }
        const int i = int(a["i"]);
        if (i < 0 || i >= int(recipe::factory().size())) return false;
        const auto r = dice();
        editHarmony({}, [&](HSeed& s) {
            recipe::apply(recipe::factory()[size_t(i)], s);
            s = vary(s, r);
        });
        return askTurns();
    }
    if (name == "h.recipeSave") {
        HSeed s;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            s = bank_.active();
        }
        const auto id = recipe::save(a["name"].toString(), s);
        auto r = recipesVar();
        r.getDynamicObject()->setProperty("saved", id);
        return r;
    }
    if (name == "h.recipeDelete") {
        recipe::remove(a["id"].toString());
        return recipesVar();
    }
    if (name == "h.recipeOpen") {  // a file from somewhere else becomes one of the user's own
        auto take = [this](const juce::File& f) {
            juce::String called;
            const auto s = recipe::read(f, &called);
            if (!s) { tell(u8("Das ist keine Keimling-Vorlage.")); return false; }
            if (called.isEmpty()) called = f.getFileNameWithoutExtension();
            const auto id = f.getParentDirectory() == recipe::folder() ? f.getFileNameWithoutExtension() : recipe::save(called, *s);
            editHarmony({}, [&](HSeed& to) { recipe::applyOwn(*s, to); });
            openedRecipe_ = id;
            tell("Vorlage geladen: " + called);
            return true;
        };
        if (a.hasProperty("path")) {
            const auto path = a["path"].toString();
            return juce::File::isAbsolutePath(path) && take(juce::File(path));
        }
        recipe::folder().createDirectory();
        chooser_ = std::make_unique<juce::FileChooser>(u8("Vorlage laden"), recipe::folder(), "*.json");
        using F = juce::FileBrowserComponent;
        chooser_->launchAsync(F::openMode | F::canSelectFiles, [take](const juce::FileChooser& c) {
            if (c.getResult() != juce::File()) take(c.getResult());
        });
        return true;
    }
    handled = false;
    return {};
}

juce::var KeimlingProcessor::harmonyCommand(const juce::String& name, const juce::var& a, bool& handled) {
    using namespace keimling;
    handled = true;
    auto edit = [this](const juce::String& tag, auto fn) { return editHarmony(tag, fn); };
    // The whole slot was replaced, sound included.
    auto slotReplaced = [this] {
        edited();
        soundReplaced();
        pushHarmony();
        ++harmonyVersion_;
        harmonyDirty_.store(false);
        rebuildSlot(soundSlot_);
        settle(soundSlot_);
        return harmonyVar();
    };
    auto newVariation = [this] { return dice(); };
    const auto k = a["k"].toString();
    const double v = double(a["v"]);
    const int stage = juce::jlimit(0, kNumStages - 1, int(a["s"]));
    const int bar = juce::jlimit(0, kMaxBars - 1, int(a["bar"])), pos = juce::jlimit(0, 15, int(a["pos"]));

    if (name == "h.state") return harmonyVar();
    if (name == "h.chords") return chordsVar(stage);
    if (name == "h.notes") return notesVar(stage, double(a["from"]), double(a["to"]));
    if (name == "h.choices") return choicesVar(stage, bar, pos, a["draft"]);
    if (name == "h.clipChords") return clipChordsVar();
    if (name == "h.clipNotes") return clipNotesVar(double(a["from"]), double(a["to"]));
    if (name == "h.send") {
        if (onSendToTrack) onSendToTrack();
        return bool(onSendToTrack);
    }
    if (name == "h.transport") {
        if (onTransport) onTransport();
        return bool(onTransport);
    }
    if (name == "h.midi") return exportMidi(stage);
    if (name == "h.reveal") {
        const juce::File f(a["path"].toString());
        if (f.existsAsFile() && f.hasFileExtension("mid")) f.revealToUser();
        return true;
    }
    if (name == "h.info") {
        auto* o = new juce::DynamicObject();
        juce::Array<juce::var> prog, genes, fac;
        for (const auto& p : progressions()) {
            auto* x = new juce::DynamicObject();
            x->setProperty("name", juce::String::fromUTF8(p.name));
            x->setProperty("group", juce::String::fromUTF8(p.group));
            prog.add(juce::var(x));
        }
        for (int i = 0; i < kNumGenes; ++i) genes.add(harmonyGeneName(i));
        for (const auto& f : factorySeeds()) {
            auto* x = new juce::DynamicObject();
            x->setProperty("name", juce::String::fromUTF8(f.name));
            x->setProperty("cat", juce::String::fromUTF8(f.style));
            x->setProperty("info", juce::String(pitchClassName(f.key)) + " " + harmonyGeneText(gene::Scale, (float(int(f.scale)) + 0.5f) / 7.0f));
            fac.add(juce::var(x));
        }
        o->setProperty("progs", prog);
        o->setProperty("genes", genes);
        o->setProperty("factory", fac);
        juce::Array<juce::var> grids;
        for (const auto& q : quantizeGrids()) grids.add(u8(q.id));
        o->setProperty("quantize", grids);
        juce::Array<juce::var> kicks;
        std::array<juce::Array<juce::var>, kNumDrums> pieces;
        for (const auto& s : kickSamples()) {
            auto* x = new juce::DynamicObject();
            x->setProperty("id", s.id);
            x->setProperty("name", juce::String::fromUTF8(s.name));
            x->setProperty("group", s.group);
            (s.piece < 0 ? kicks : pieces[size_t(s.piece)]).add(juce::var(x));
        }
        o->setProperty("kicks", kicks);
        juce::Array<juce::var> drumList, seqList;
        for (const auto& p : pieces) drumList.add(p);
        o->setProperty("drums", drumList);
        for (const auto& q : sequences::list()) {
            auto* x = new juce::DynamicObject();
            x->setProperty("id", q.id);
            x->setProperty("name", juce::String::fromUTF8(q.name));
            x->setProperty("group", juce::String::fromUTF8(q.group));
            x->setProperty("lanes", q.lanes);
            seqList.add(juce::var(x));
        }
        o->setProperty("sequences", seqList);
        juce::Array<juce::var> sources;
        for (int i = 0; i < numSources; ++i) sources.add(geneText(INS, float(i) / float(numSources - 1)));
        o->setProperty("instruments", sources);
        return juce::var(o);
    }
    if (name == "h.geneText") return harmonyGeneText(juce::jlimit(0, kNumGenes - 1, int(a["i"])), juce::jlimit(0.0f, 1.0f, float(v)));

    if (name == "h.slot") {
        edited();
        setActiveSlot(int(a["i"]));
        return harmonyVar();
    }
    if (name == "h.goto") {  // to the first place of a phase (s) or to a step of the path (step)
        const auto path = phasePath(activeSeed());
        double beat = 0.0;
        for (size_t i = 0; i < path.steps.size(); ++i) {
            if (a.hasProperty("step") ? int(i) == int(a["step"]) : path.steps[i].stage == stage) {
                if (trackMode() && onLocate && hostPlaying_.load()) onLocate(beat);
                else if (hostPlaying_.load()) return false;  // the DAW has its own transport
                else seekTo_.store(beat);
                return true;
            }
            beat += std::max(1, path.steps[i].bars) * 4.0;
        }
        return false;
    }
    if (name == "h.fitClip") {
        if (onFitClip) onFitClip();
        return bool(onFitClip);
    }
    if (name == "h.join") return onJoin && onJoin() && (adaptParts() || true);
    if (name == "h.stage")  // stay in this phase
        return edit("stage", [&](HSeed& s) { s.currentStage = Stage(juce::jlimit(0, kNumStages - 1, int(a["i"]))); s.autoAdvance = false; });
    if (name == "h.set") {
        const auto txt = a["v"].toString().substring(0, 80).toStdString();
        const bool flag = bool(a["v"]);
        const bool asks = chordMark(soundSlot_) != settled_[size_t(soundSlot_)];
        const auto done = edit("set" + k, [&](HSeed& s) {
            if (k == "autoAdvance") s.autoAdvance = flag;
            else if (k == "loopStages") s.loopStages = flag;
            else if (k == "loopBars") s.loopBars = int(v);
            else if (k == "progression") {  // with the scale its numerals are meant in; the key note stays
                s.progression = juce::jlimit(0, int(progressions().size()) - 1, int(v));
                s.composed.clear();
                const auto now = ScaleType(detail::geneIndex(s.genome[gene::Scale], int(ScaleType::Count)));
                const auto fit = scaleFor(progressions()[size_t(s.progression)], now);
                if (fit != now) s.genome[gene::Scale] = (float(int(fit)) + 0.5f) / 7.0f;
            }
            else if (k == "name") s.name = txt;
            else if (k == "strain") s.strain = txt;
            else if (k == "key") s.genome[gene::Key] = (float(juce::jlimit(0, 11, int(v))) + 0.5f) / 12.0f;
            else if (k == "scale") s.genome[gene::Scale] = (float(juce::jlimit(0, 6, int(v))) + 0.5f) / 7.0f;
        });
        if (k != "loopBars" || asks) return done;
        settle(soundSlot_);  // a longer loop has more chords, but nobody chose new ones
        return harmonyVar();
    }
    if (name == "h.stageSet") {
        return edit("st" + k + juce::String(stage), [&](HSeed& s) {
            auto& st = s.stage(Stage(stage));
            if (k == "lengthBars") st.lengthBars = int(v);
            else if (k == "density") st.density = float(v);
            else if (k == "velocity") st.velocity = float(v);
            else if (k == "octaveShift") st.octaveShift = int(std::lround(v));
            else if (k == "swing") st.swing = float(v);
            else if (k == "mutationRate") st.mutationRate = float(v);
            else if (k == "brightness") st.brightness = float(v);
            else if (k == "chordComplexity") st.chordComplexity = float(v);
            else if (k == "on") st.on = bool(a["v"]);
            else if (k == "lanes") st.lanes = int(v);
            else if (k == "drums") st.drums = int(v);
        });
    }
    if (name == "h.gene") {
        const auto i = size_t(juce::jlimit(0, kNumGenes - 1, int(a["i"])));
        gesture(harmP_[i].p, true);
        return edit("gene" + juce::String(int(i)), [&](HSeed& s) { s.genome[i] = float(v); });
    }
    if (name == "h.variation" || name == "h.randomGenes") {  // "ai": may ask the language model, the answer comes later
        const bool everything = name == "h.randomGenes";
        if (!bool(a["ai"]) || !askAi(everything)) localVariation(everything);
        return harmonyVar();
    }
    if (name == "h.grow") {  // new sounds out of the DNA for one layer (i) or all; "ai": the AI listens first
        if (const int lane = int(a["i"]); a.hasProperty("i") && lane >= kLayers && lane < kLanes - 1) {
            const auto now = activeSeed();
            const auto text = growVoice(lane, now).toStdString();
            return edit({}, [&](HSeed& s) { s.voices[size_t(lane - kLayers)].sound = text; });
        }
        std::array<bool, 3> layers{true, true, true};
        if (a.hasProperty("i"))
            for (size_t i = 0; i < layers.size(); ++i) layers[i] = int(a["i"]) == int(i);
        if (!bool(a["ai"]) || !askEar(layers)) growHere(layers);
        return harmonyVar();
    }
    if (auto r = recipeCommand(name, a, handled); handled) return r;
    handled = true;
    if (auto r = nodeCommand(name, a, handled); handled) return r;
    handled = true;
    if (name == "h.ki") return aiSettings(a);
    if (name == "h.kiStop") {
        ai_.stop();
        if (asked_.open) { asked_.open = false; tell("KI abgebrochen"); }
        return harmonyVar();
    }

    // ---- Single chords ----
    auto chordAt = [&](Chord& out) {
        const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
        if (!ls) return false;
        for (const auto& c : ls->stage[size_t(stage)].arrangement.chords)
            if (c.bar == bar && posOf(c) == pos) { out = c.chord; return true; }
        return false;
    };
    if (name == "h.fix")  // one place, or several: places = [[bar, pos], ...]
        return edit({}, [&](HSeed& s) {
            const auto* many = a["places"].getArray();
            if (many == nullptr) return setChords(s, stage, {{bar, pos, int(a["d"]), int(a["t"])}});
            std::vector<FixedChord> list;
            for (int i = 0; i < std::min(256, many->size()); ++i) {
                const auto& p = many->getReference(i);
                list.push_back({juce::jlimit(0, kMaxBars - 1, int(p[0])), juce::jlimit(0, 15, int(p[1])), int(a["d"]), int(a["t"])});
            }
            setChords(s, stage, list);
        });
    if (name == "h.lock") {
        Chord c;
        if (!chordAt(c)) return false;
        return edit({}, [&](HSeed& s) { setChords(s, stage, {{bar, pos, c.degree, c.typeIndex}}); });
    }
    if (name == "h.unlock")
        return edit({}, [&](HSeed& s) {
            auto& f = s.fixedChords;
            f.erase(std::remove_if(f.begin(), f.end(), [&](const auto& x) { return x.bar == bar && x.pos == pos; }), f.end());
            s.hand.erase(std::remove_if(s.hand.begin(), s.hand.end(), [&](const auto& x) { return x.bar == bar; }), s.hand.end());
        });
    if (name == "h.lockAll") {
        const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
        if (!ls) return false;
        return edit({}, [&](HSeed& s) {
            for (const auto& c : ls->stage[size_t(stage)].arrangement.chords)
                s.fixedChords.push_back({c.bar, posOf(c), c.chord.degree, c.chord.typeIndex});
        });
    }
    if (name == "h.unlockAll") return edit({}, [](HSeed& s) { s.fixedChords.clear(); s.hand.clear(); });
    if (name == "h.reroll") {  // another fitting chord for this place
        const auto list = choicesVar(stage, bar, pos);
        std::vector<double> w;
        if (auto* arr = list.getArray())
            for (const auto& x : *arr) w.push_back(bool(x["cur"]) ? 0.0 : double(x["f"]));
        Rng r(newVariation());
        const int i = r.weighted(w);
        if (i < 0) return harmonyVar();
        const auto x = list[i];
        return edit({}, [&](HSeed& s) { setChords(s, stage, {{bar, pos, int(x["d"]), int(x["t"])}}); });
    }

    // ---- Sound of a layer, macros, performance controls ----
    if (name == "h.layer") {
        const auto i = size_t(juce::jlimit(0, kLanes - 2, int(a["i"])));
        const auto txt = a["name"].toString().toStdString();
        const bool drag = txt.rfind("ast:", 0) == 0;  // pulling a layer along the plant is one step
        return edit(drag ? "layer" + juce::String(int(i)) : juce::String(), [&](HSeed& s) { (i < size_t(kLayers) ? s.layerSounds[i] : s.voices[i - size_t(kLayers)].sound) = txt; });
    }
    if (name == "h.scatter") {  // each layer on its own branch
        std::array<int, km::numBranches> order;
        for (int i = 0; i < km::numBranches; ++i) order[size_t(i)] = i + 1;
        for (int i = km::numBranches - 1; i > 0; --i) std::swap(order[size_t(i)], order[size_t(rng_.nextInt(i + 1))]);
        return edit({}, [&](HSeed& s) {
            for (size_t i = 0; i < size_t(kLayers); ++i)
                s.layerSounds[i] = ("ast:" + juce::String(order[i]) + ":" + juce::String(0.3f + 0.6f * rng_.nextFloat(), 2)).toStdString();
        });
    }
    if (name == "h.param") {
        const auto id = a["id"].toString();
        if (!isPerformanceParam(id)) return false;
        auto* p = params.getParameter(id);
        if (p == nullptr) return false;
        if (!a["v"].isVoid()) {
            gesture(p, true);
            setParam(id, float(v));
        }
        if (bool(a["end"])) gesture(p, false);
        ++harmonyVersion_;
        if (id == "density") {
            edited();
            harmonyDirty_.store(false);
            rebuildSlot(soundSlot_);
        }
        return true;
    }
    if (name == "h.macro") {  // assign a gene to a macro; depth 0 removes it
        const auto m = size_t(juce::jlimit(0, numMacros - 1, int(a["m"])));
        {
            const juce::SpinLock::ScopedLockType lock(sharedLock);
            if (!a["name"].isVoid()) macroNames_[m] = a["name"].toString().trim().substring(0, 24);
            if (bool(a["clear"])) shared.macros[m] = {};
            if (!a["gene"].isVoid()) {
                const int g = juce::jlimit(0, NG - 1, int(a["gene"]));
                const float depth = juce::jlimit(-1.0f, 1.0f, float(double(a["depth"])));
                MacroTarget* free = nullptr;
                for (auto& t : shared.macros[m]) {
                    if (t.gene == g) { free = &t; break; }
                    if (t.gene < 0 && free == nullptr) free = &t;
                }
                if (free != nullptr) *free = depth == 0.0f ? MacroTarget{} : MacroTarget{g, depth};
            }
        }
        ++sharedVersion;
        ++harmonyVersion_;
        return harmonyVar();
    }
    if (name == "h.macroReset") {
        resetMacros();
        ++harmonyVersion_;
        return harmonyVar();
    }

    // ---- Undo, slots, library ----
    if (name == "h.undo" || name == "h.redo") {
        edited();
        if (undoHarmony(name == "h.redo")) {
            ++harmonyVersion_;
            harmonyDirty_.store(false);
            rebuildSlot(soundSlot_);
        }
        return harmonyVar();
    }
    if (name == "h.factory") {
        const int i = int(a["i"]);
        if (i < 0 || i >= int(factorySeeds().size())) return false;
        const auto& f = factorySeeds()[size_t(i)];
        remember({}, true);
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            auto s = makeFactorySeed(f);
            km::Seed snd = makeInitSeed();
            if (const auto* g = balancedSound(f.sounds[1], 1)) {
                snd.genes = *g;
                snd.name = juce::String::fromUTF8(f.sounds[1]);
            }
            s.soundJson = juce::JSON::toString(seedToVar(snd), true).toStdString();
            bank_.active() = std::move(s);
            loadSoundFromSlot(soundSlot_);
        }
        if (pReverb->load() == 0.0f) setParam("reverb", 0.2f);  // made with a little room in mind; the drums stay dry
        if (!trackMode() && !hostPlaying_.load()) setParam("tempo", f.bpm);
        return slotReplaced();
    }
    if (name == "h.reset") {
        remember({}, true);
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            const int slot = bank_.activeSlot();
            bank_.resetSlotToBase(slot);
            bank_.seed(slot).randomSeed = uint64_t(slot + 1) * uint64_t{0x9E3779B97F4A7C15};
            loadSoundFromSlot(slot);
        }
        return slotReplaced();
    }
    if (name == "h.dup") {
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            bank_.duplicateAsNew(bank_.activeSlot());
        }
        ++harmonyVersion_;
        return harmonyVar();
    }
    if (name == "h.copyTo") {  // this Keimling with its sound into another slot
        const int to = juce::jlimit(0, kNumSeedSlots - 1, int(a["i"]));
        if (to == soundSlot_) return harmonyVar();
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            storeSoundInSlot(soundSlot_);
            hHistory_[size_t(to)].undo.push_back({bank_.seed(to), true});
            bank_.seed(to) = bank_.seed(soundSlot_);
            bank_.duplicateAsNew(to);
        }
        ++harmonyVersion_;
        rebuildSlot(to);
        settle(to);
        return harmonyVar();
    }
    if (name == "h.save") {
        std::string err;
        bool saved;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            const int slot = bank_.activeSlot();
            storeSoundInSlot(slot);
            saved = bank_.saveSlot(slot, &err);
        }
        if (saved) settle(soundSlot_);
        ++harmonyVersion_;
        auto r = harmonyVar();
        r.getDynamicObject()->setProperty("saved", saved);
        r.getDynamicObject()->setProperty("error", juce::String(err));
        return r;
    }
    if (name == "h.list") {
        std::vector<SeedInfo> list;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            list = bank_.store().list();
        }
        juce::Array<juce::var> out;
        for (const auto& i : list) {
            auto* x = new juce::DynamicObject();
            x->setProperty("uuid", juce::String(i.uuid));
            x->setProperty("name", juce::String::fromUTF8(i.name.c_str()));
            x->setProperty("strain", juce::String::fromUTF8(i.strain.c_str()));
            x->setProperty("modified", juce::int64(i.modifiedAt) * 1000);
            out.add(juce::var(x));
        }
        return out;
    }
    if (name == "h.load") {
        HEdit before;
        bool loaded;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            const int slot = bank_.activeSlot();
            storeSoundInSlot(slot);
            before = {bank_.seed(slot), true};
            loaded = bank_.loadIntoSlot(slot, a["uuid"].toString().trim().toLowerCase().toStdString());
            if (loaded) loadSoundFromSlot(slot);
        }
        if (!loaded) return false;
        auto& h = hHistory_[size_t(soundSlot_)];
        h.undo.push_back(std::move(before));
        h.redo.clear();
        h.lastTag = {};
        return slotReplaced();
    }
    if (name == "h.delete") {
        std::lock_guard<std::mutex> lock(bankMutex_);
        return bank_.store().remove(a["uuid"].toString().toLowerCase().toStdString());
    }
    handled = false;
    return {};
}

juce::var KeimlingProcessor::command(const juce::String& name, const juce::var& a) {
    bool handled = false;
    if (name.startsWith("h.")) {
        auto r = harmonyCommand(name, a, handled);
        if (handled) return r;
    }
    if (name.startsWith("song.")) return songCommand(name, a, handled);
    auto r = soundCommand(name, a, handled);
    return handled ? r : juce::var();
}
