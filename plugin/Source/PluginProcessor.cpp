#include "PluginProcessor.h"

#include "PluginEditor.h"

#include <cmath>

using namespace km;
using keimling::kNumSeedSlots;
using keimling::PlaySnapshot;
using keimling::Sequencer;

namespace {
const char* kStageNames[keimling::kNumStages] = {"Keimen", "Wachsen", "Blühen"};
const char* kLayerIds[3] = {"lvlBass", "lvlPad", "lvlArp"};

uint64_t slotVariation(int slot) { return uint64_t(slot + 1) * uint64_t{0x9E3779B97F4A7C15}; }
double r4(float x) { return std::round(double(x) * 10000.0) / 10000.0; }
}  // namespace

static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout() {
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    StringArray names{"Samen"};
    for (int i = 1; i <= numBranches; ++i) names.add("Ast " + String(i));
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{"branch", 1}, "Ast", names, 0));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"growth", 1}, "Wachstum", NormalisableRange<float>(0.0f, 1.0f), 0.0f));
    // Plays without the DAW transport (needed in the standalone app).
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"play", 1}, "Eigener Takt", false));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"tempo", 1}, "Tempo", NormalisableRange<float>(40.0f, 240.0f, 0.1f), 120.0f,
                                                AudioParameterFloatAttributes().withLabel("BPM")));
    l.add(std::make_unique<AudioParameterInt>(ParameterID{"slot", 1}, "Slot", 1, kNumSeedSlots, 1));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"lvlBass", 1}, "Bass", NormalisableRange<float>(0.0f, 1.0f), 0.75f));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"lvlPad", 1}, "Pad", NormalisableRange<float>(0.0f, 1.0f), 0.55f));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"lvlArp", 1}, "Arpeggio", NormalisableRange<float>(0.0f, 1.0f), 0.5f));
    return l;
}

KeimlingProcessor::KeimlingProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      params(*this, nullptr, "KEIMLING", makeLayout()) {
    pBranch = params.getRawParameterValue("branch");
    pGrowth = params.getRawParameterValue("growth");
    pPlay = params.getRawParameterValue("play");
    pTempo = params.getRawParameterValue("tempo");
    pSlot = params.getRawParameterValue("slot");
    for (int i = 0; i < kLayers; ++i) pLevel[i] = params.getRawParameterValue(kLayerIds[i]);

    // Start: every slot has base values; each gets its own variation so the 8
    // slots do not all sound the same. [ANNAHME]
    for (int i = 0; i < kNumSeedSlots; ++i) bank_.seed(i).randomSeed = slotVariation(i);
    changed();
    rebuildSnapshot();
    startTimerHz(30);
}

KeimlingProcessor::~KeimlingProcessor() { stopTimer(); }

bool KeimlingProcessor::isBusesLayoutSupported(const BusesLayout& l) const {
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() ||
           l.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
}

void KeimlingProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    sampleRate_ = sampleRate;
    for (auto& s : synths_) s.prepare(sampleRate);
    layerBuf_.setSize(2 * kLayers, std::max(1, samplesPerBlock));
    uiNotes.reset(sampleRate);
    generated_.ensureSize(8192);
    live_in_.ensureSize(4096);
    audioSeen = 0;
    lastB = -99;
    lastT = -1;
    lastSnap_ = nullptr;
    wasPlaying_ = false;
    lastBar_ = lastLoop_ = -1;
}

void KeimlingProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (n <= 0) return;
    if (layerBuf_.getNumSamples() < n) layerBuf_.setSize(2 * kLayers, n, false, false, true);  // host sent a bigger block

    const auto snap = std::atomic_load(&live_);

    // Sound genome from the message thread, without blocking.
    const int sv = sharedVersion.load();
    bool patchDirty = false;
    if (sv != audioSeen) {
        const juce::SpinLock::ScopedTryLockType lock(sharedLock);
        if (lock.isLocked()) {
            audioCopy = shared;
            audioSeen = sv;
            patchDirty = true;
        }
    }
    const int b = int(pBranch->load()) - 1;
    const float t = pGrowth->load();
    if (patchDirty || b != lastB || t != lastT || snap.get() != lastSnap_) {
        auto patch = patchAt(audioCopy.genes, audioCopy.locks, audioCopy.br, b, t);
        // [ANNAHME] Stage brightness 0.5 = sound as designed; lower/higher moves filter 1 down/up.
        if (snap) patch[F1C] = juce::jlimit(0.0f, 1.0f, patch[F1C] + (snap->brightness - 0.5f) * 0.4f);
        for (auto& s : synths_) s.setPatch(patch);
        lastB = b;
        lastT = t;
        lastSnap_ = snap.get();
    }

    // Live notes (MIDI in + on-screen keyboard) play the pad synth.
    live_in_.clear();
    for (const auto m : midi) live_in_.addEvent(m.getMessage(), m.samplePosition);
    uiNotes.removeNextBlockOfMessages(live_in_, n);
    generated_.clear();

    // Clock: DAW transport when it plays, otherwise the own clock if switched on.
    bool hostPlaying = false;
    double hostBeat = 0.0, bpm = double(pTempo->load());
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition()) {
            if (auto bp = pos->getBpm(); bp && *bp > 1.0) bpm = *bp;
            if (pos->getIsPlaying())
                if (auto ppq = pos->getPpqPosition()) {
                    hostPlaying = true;
                    hostBeat = *ppq;
                }
        }
    const bool run = snap && (hostPlaying || pPlay->load() > 0.5f);
    const double beatsPerSample = bpm / 60.0 / sampleRate_;
    auto emitAt = [this, beatsPerSample, n](double start) {
        return [this, start, beatsPerSample, n](const Sequencer::Event& e) {
            const int pos = juce::jlimit(0, n - 1, int((e.beat - start) / beatsPerSample));
            const int ch = keimling::midiChannelFor(e.part);
            generated_.addEvent(e.on ? juce::MidiMessage::noteOn(ch, e.pitch, juce::uint8(e.velocity))
                                     : juce::MidiMessage::noteOff(ch, e.pitch),
                                pos);
        };
    };
    if (!run) {
        if (wasPlaying_) sequencer_.allNotesOff(0.0, emitAt(0.0));
        wasPlaying_ = false;
        lastBar_ = lastLoop_ = -1;
        running_.store(false);
    } else {
        if (!hostPlaying && !wasPlaying_) internalBeat_ = 0.0;
        const double start = hostPlaying ? hostBeat : internalBeat_;
        const double end = start + n * beatsPerSample;
        sequencer_.process(start, end, *snap, emitAt(start));
        if (!hostPlaying) internalBeat_ = end;
        wasPlaying_ = true;
        running_.store(true);
        const auto bar = int64_t(std::floor(end / double(snap->beatsPerBar)));
        if (lastBar_ >= 0 && bar > lastBar_ && bar - lastBar_ <= 4) pendingBars_ += int(bar - lastBar_);
        lastBar_ = bar;
        const auto loop = int64_t(std::floor(end / snap->loopLengthBeats));
        if (lastLoop_ >= 0 && loop > lastLoop_ && loop - lastLoop_ <= 4) pendingLoops_ += int(loop - lastLoop_);
        lastLoop_ = loop;
        loopBeat_.store(std::fmod(std::max(0.0, end), snap->loopLengthBeats));
    }

    // Render each layer, note starts sample-accurate.
    for (int layer = 0; layer < kLayers; ++layer) {
        auto& syn = synths_[layer];
        float* L = layerBuf_.getWritePointer(2 * layer);
        float* R = layerBuf_.getWritePointer(2 * layer + 1);
        const int ch = layer + 1;
        int pos = 0;
        auto handle = [&](const juce::MidiMessage& msg, int at) {
            at = juce::jlimit(pos, n, at);
            if (at > pos) {
                syn.render(L + pos, R + pos, at - pos);
                pos = at;
            }
            if (msg.isNoteOn()) syn.noteOn(msg.getNoteNumber(), msg.getFloatVelocity());
            else if (msg.isNoteOff()) syn.noteOff(msg.getNoteNumber());
            else if (msg.isAllNotesOff() || msg.isAllSoundOff()) syn.allNotesOff();
        };
        if (layer == 1) {
            // Generated pad notes and live notes, merged in time order.
            auto g = generated_.cbegin(), ge = generated_.cend();
            auto l = live_in_.cbegin(), le = live_in_.cend();
            while (g != ge || l != le) {
                const bool takeLive = g == ge || (l != le && (*l).samplePosition < (*g).samplePosition);
                if (takeLive) {
                    handle((*l).getMessage(), (*l).samplePosition);
                    ++l;
                } else {
                    const auto m = (*g).getMessage();
                    if (m.getChannel() == ch) handle(m, (*g).samplePosition);
                    ++g;
                }
            }
        } else {
            for (const auto meta : generated_) {
                const auto m = meta.getMessage();
                if (m.getChannel() == ch) handle(m, meta.samplePosition);
            }
        }
        if (pos < n) syn.render(L + pos, R + pos, n - pos);
    }

    // Mix the layers.
    float* outL = buffer.getWritePointer(0);
    float* outR = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : nullptr;
    float lv[kLayers];
    for (int i = 0; i < kLayers; ++i) lv[i] = pLevel[i]->load();
    for (int i = 0; i < n; ++i) {
        float l = 0.0f, r = 0.0f;
        for (int k = 0; k < kLayers; ++k) {
            l += lv[k] * layerBuf_.getSample(2 * k, i);
            r += lv[k] * layerBuf_.getSample(2 * k + 1, i);
        }
        l = std::tanh(l);  // safety: three layers can add up
        r = std::tanh(r);
        if (outR) {
            outL[i] = l;
            outR[i] = r;
        } else {
            outL[i] = 0.5f * (l + r);
        }
    }
    for (int c = 2; c < buffer.getNumChannels(); ++c) buffer.clear(c, 0, n);

    midi.swapWith(generated_);  // MIDI out: generated notes (ch 1 bass, 2 pad, 3 arp)
}

// ===========================================================================
// Message thread: slots, stage clock, snapshot
// ===========================================================================
void KeimlingProcessor::timerCallback() {
    if (int bars = pendingBars_.exchange(0); bars > 0) advanceStageClock(bars);
    if (int loops = pendingLoops_.exchange(0); loops > 0) mutateOnLoop(loops);

    const int slot = activeSlot();
    if (slot != lastSlotParam_) {
        lastSlotParam_ = slot;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            storeSoundInSlot(soundSlot_);
            bank_.setActiveSlot(slot);
            loadSoundFromSlot(slot);
        }
        history.clear();
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
        changed();
        markHarmonyDirty();
    }
    if (harmonyDirty_.exchange(false)) rebuildSnapshot();
    retired_.erase(std::remove_if(retired_.begin(), retired_.end(), [](const auto& p) { return p.use_count() <= 1; }),
                   retired_.end());
}

void KeimlingProcessor::rebuildSnapshot() {
    keimling::Seed s;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        s = bank_.active();
    }
    auto snap = std::make_shared<const PlaySnapshot>(keimling::buildSnapshot(s));
    auto old = std::atomic_exchange(&live_, std::shared_ptr<const PlaySnapshot>(std::move(snap)));
    if (old) retired_.push_back(std::move(old));
}

void KeimlingProcessor::advanceStageClock(int bars) {
    bool changedStage = false;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        const int slot = bank_.activeSlot();
        for (int i = 0; i < bars; ++i) changedStage |= bank_.clock(slot).onBarEnd(bank_.seed(slot));
    }
    if (changedStage) markHarmonyDirty();
    else ++harmonyVersion_;  // bar counter in the display
}

// [ANNAHME] mutationRate = chance per loop that one random harmony gene drifts
// by up to +-0.12. It changes the seed itself (saving keeps the grown genome).
void KeimlingProcessor::mutateOnLoop(int loops) {
    bool any = false;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        auto& s = bank_.active();
        const float rate = s.stage(s.currentStage).mutationRate;
        for (int i = 0; i < loops; ++i) {
            if (rng_.nextFloat() >= rate) continue;
            const auto g = size_t(rng_.nextInt(keimling::kNumGenes));
            s.genome[g] = juce::jlimit(0.0f, 1.0f, s.genome[g] + (rng_.nextFloat() * 2.0f - 1.0f) * 0.12f);
            any = true;
        }
    }
    if (any) markHarmonyDirty();
}

int KeimlingProcessor::activeSlot() const { return juce::jlimit(0, kNumSeedSlots - 1, int(pSlot->load()) - 1); }

void KeimlingProcessor::setActiveSlot(int slot) {
    auto* p = params.getParameter("slot");
    p->setValueNotifyingHost(p->convertTo0to1(float(juce::jlimit(0, kNumSeedSlots - 1, slot) + 1)));
    timerCallback();  // switch now, not on the next tick
}

void KeimlingProcessor::storeSoundInSlot(int slot) {
    bank_.seed(slot).soundJson = juce::JSON::toString(seedToVar(seed), true).toStdString();
}

void KeimlingProcessor::loadSoundFromSlot(int slot) {
    Seed s;
    const auto& txt = bank_.seed(slot).soundJson;
    if (txt.empty() || !seedFromVar(juce::JSON::parse(juce::String::fromUTF8(txt.c_str())), s)) s = makeInitSeed();
    seed = s;
    soundSlot_ = slot;
    dirty = false;
}

// ===========================================================================
// Sound seed (63 genes, garden, sound library)
// ===========================================================================
void KeimlingProcessor::changed() {
    {
        const juce::SpinLock::ScopedLockType lock(sharedLock);
        shared.genes = seed.genes;
        shared.locks = seed.locks;
        shared.br = branches;
    }
    ++sharedVersion;
    ++version;
}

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
        seed.branchSeed = juce::uint32(juce::Random::getSystemRandom().nextInt(0x7fffffff)) + 1u;
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
    };

    if (name == "state") return stateVar();
    if (name == "defs") return defsVar();
    if (name == "branches") return branchesVar();
    if (name == "gesture") { pushHistory(); return stateVar(); }
    if (name == "setGene") {
        seed.genes[size_t(gi())] = juce::jlimit(0.0f, 1.0f, float(double(a["v"])));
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
        seed.genes = patchAt(seed.genes, seed.locks, branches, selBranch(), selGrowth());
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
        for (int i = 0; i < NG; ++i)
            if (!seed.locks[size_t(i)] && geneDefs()[size_t(i)].mutates) seed.genes[size_t(i)] = r.nextFloat();
        seed.genes[AS] = std::max(seed.genes[AS], 0.3f);  // do not start too quiet
        seed.genes[O1L] = std::max(seed.genes[O1L], 0.4f);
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
        auto m = name == "noteOn" ? juce::MidiMessage::noteOn(2, nn, float(juce::jlimit(0.05, 1.0, double(a["v"]))))
                                  : juce::MidiMessage::noteOff(2, nn);
        m.setTimeStamp(juce::Time::getMillisecondCounterHiRes() * 0.001);
        uiNotes.addMessageToQueue(m);
        return true;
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
// Harmony: slots, stages, chords ("h." commands)
// ===========================================================================
juce::var KeimlingProcessor::harmonyVar() const {
    using namespace keimling;
    using Seed = keimling::Seed;
    auto snap = std::atomic_load(&live_);
    std::lock_guard<std::mutex> lock(bankMutex_);
    auto& bank = const_cast<SeedBank&>(bank_);
    const int slot = bank.activeSlot();
    const Seed& s = bank.seed(slot);
    auto* o = new juce::DynamicObject();
    o->setProperty("v", harmonyVersion_.load());
    o->setProperty("slot", slot);
    juce::Array<juce::var> slots;
    for (int i = 0; i < kNumSeedSlots; ++i) slots.add(juce::String::fromUTF8(bank.seed(i).name.c_str()));
    o->setProperty("slots", slots);
    o->setProperty("name", juce::String::fromUTF8(s.name.c_str()));
    o->setProperty("strain", juce::String::fromUTF8(s.strain.c_str()));
    o->setProperty("uuid", juce::String(s.uuid));
    juce::Array<juce::var> g;
    for (float x : s.genome) g.add(r4(x));
    o->setProperty("genes", g);
    o->setProperty("stage", int(s.currentStage));
    o->setProperty("autoAdvance", s.autoAdvance);
    o->setProperty("loopStages", s.loopStages);
    o->setProperty("loopBars", s.loopBars);
    o->setProperty("barInStage", bank.clock(slot).barInStage);
    juce::Array<juce::var> stages;
    for (int i = 0; i < kNumStages; ++i) {
        const auto& st = s.stages[size_t(i)];
        auto* x = new juce::DynamicObject();
        x->setProperty("name", juce::String::fromUTF8(kStageNames[i]));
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
    if (snap) {
        juce::Array<juce::var> chords;
        for (const auto& c : snap->arrangement.chords) {
            auto* x = new juce::DynamicObject();
            x->setProperty("s", c.startBeat);
            x->setProperty("l", c.lengthBeats);
            x->setProperty("n", juce::String(c.chord.name()));
            chords.add(juce::var(x));
        }
        o->setProperty("chords", chords);
        o->setProperty("loopLen", snap->loopLengthBeats);
        o->setProperty("bpb", snap->beatsPerBar);
        o->setProperty("key", juce::String(pitchClassName(snap->arrangement.keyPc)) + " " + scaleName(snap->arrangement.scale));
        o->setProperty("notes", int(snap->notes.size()));
    }
    o->setProperty("play", pPlay->load() > 0.5f);
    o->setProperty("tempo", r4(pTempo->load()));
    juce::Array<juce::var> lv;
    for (auto* p : pLevel) lv.add(r4(p->load()));
    o->setProperty("levels", lv);
    o->setProperty("folder", juce::String::fromUTF8(keimling::pathToUtf8(bank.store().directory()).c_str()));
    return juce::var(o);
}

juce::var KeimlingProcessor::positionVar() const {
    auto* o = new juce::DynamicObject();
    o->setProperty("b", r4(float(loopBeat_.load())));
    o->setProperty("r", running_.load());
    return juce::var(o);
}

juce::var KeimlingProcessor::harmonyCommand(const juce::String& name, const juce::var& a, bool& handled) {
    using namespace keimling;
    using Seed = keimling::Seed;
    using Genome = keimling::Genome;
    handled = true;
    auto edit = [this](auto fn, bool resetClock = false) {
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            const int slot = bank_.activeSlot();
            Seed& s = bank_.seed(slot);
            fn(s);
            sanitise(s);
            if (resetClock) bank_.clock(slot).barInStage = 0;
        }
        ++harmonyVersion_;
        harmonyDirty_.store(false);
        rebuildSnapshot();  // the answer already carries the new chords
        return harmonyVar();
    };
    auto setParam = [this](const char* id, float value) {
        auto* p = params.getParameter(id);
        p->setValueNotifyingHost(p->convertTo0to1(value));
        ++harmonyVersion_;
    };
    const auto k = a["k"].toString();
    const double v = double(a["v"]);

    if (name == "h.state") return harmonyVar();
    if (name == "h.slot") {
        setActiveSlot(int(a["i"]));
        return harmonyVar();
    }
    if (name == "h.stage") {
        const int i = juce::jlimit(0, kNumStages - 1, int(a["i"]));
        return edit([i](Seed& s) { s.currentStage = Stage(i); }, true);
    }
    if (name == "h.set") {
        const auto txt = a["v"].toString().substring(0, 80).toStdString();
        const bool flag = bool(a["v"]);
        return edit([&k, v, txt, flag](Seed& s) {
            if (k == "autoAdvance") s.autoAdvance = flag;
            else if (k == "loopStages") s.loopStages = flag;
            else if (k == "loopBars") s.loopBars = int(v);
            else if (k == "name") s.name = txt;
            else if (k == "strain") s.strain = txt;
        });
    }
    if (name == "h.stageSet") {
        return edit([&k, v](Seed& s) {
            auto& st = s.stage(s.currentStage);
            if (k == "lengthBars") st.lengthBars = int(v);
            else if (k == "density") st.density = float(v);
            else if (k == "velocity") st.velocity = float(v);
            else if (k == "octaveShift") st.octaveShift = int(std::lround(v));
            else if (k == "swing") st.swing = float(v);
            else if (k == "mutationRate") st.mutationRate = float(v);
            else if (k == "brightness") st.brightness = float(v);
            else if (k == "chordComplexity") st.chordComplexity = float(v);
        });
    }
    if (name == "h.gene") {
        const auto i = size_t(juce::jlimit(0, kNumGenes - 1, int(a["i"])));
        return edit([i, v](Seed& s) { s.genome[i] = float(v); });
    }
    if (name == "h.variation") {
        const auto r = (uint64_t(uint32_t(rng_.nextInt())) << 32) | uint64_t(uint32_t(rng_.nextInt()));
        return edit([r](Seed& s) { s.randomSeed = r; });
    }
    if (name == "h.randomGenes") {
        Genome g{};
        for (auto& x : g) x = rng_.nextFloat();
        return edit([g](Seed& s) { s.genome = g; });
    }
    if (name == "h.reset") {
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            const int slot = bank_.activeSlot();
            bank_.resetSlotToBase(slot);
            bank_.seed(slot).randomSeed = slotVariation(slot);
            seed = makeInitSeed();
            soundSlot_ = slot;
            dirty = false;
        }
        history.clear();
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
        changed();
        markHarmonyDirty();
        return harmonyVar();
    }
    if (name == "h.dup") {
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            bank_.duplicateAsNew(bank_.activeSlot());
        }
        ++harmonyVersion_;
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
        bool loaded;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            const int slot = bank_.activeSlot();
            loaded = bank_.loadIntoSlot(slot, a["uuid"].toString().trim().toLowerCase().toStdString());
            if (loaded) loadSoundFromSlot(slot);
        }
        if (!loaded) return false;
        history.clear();
        branches = makeBranches(seed.branchSeed);
        setSelection(-1, 0);
        changed();
        markHarmonyDirty();
        return harmonyVar();
    }
    if (name == "h.delete") {
        std::lock_guard<std::mutex> lock(bankMutex_);
        return bank_.store().remove(a["uuid"].toString().toLowerCase().toStdString());
    }
    if (name == "h.play") {
        setParam("play", bool(a["v"]) ? 1.0f : 0.0f);
        return harmonyVar();
    }
    if (name == "h.tempo") {
        setParam("tempo", float(v));
        return harmonyVar();
    }
    if (name == "h.level") {
        const int i = juce::jlimit(0, kLayers - 1, int(a["i"]));
        setParam(kLayerIds[i], float(v));
        return harmonyVar();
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
    auto r = soundCommand(name, a, handled);
    return handled ? r : juce::var();
}

// ===========================================================================
// DAW project state: all 8 slots (each with its sound) + parameters.
// ===========================================================================
void KeimlingProcessor::getStateInformation(juce::MemoryBlock& dest) {
    auto* o = new juce::DynamicObject();
    o->setProperty("format", "keimling-plugin-state");
    o->setProperty("version", 2);
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        storeSoundInSlot(soundSlot_);
        o->setProperty("bank", juce::String::fromUTF8(bank_.getState().c_str()));
    }
    o->setProperty("dirty", dirty);
    o->setProperty("histCap", history.capacity());
    if (auto xml = params.copyState().createXml()) o->setProperty("params", xml->toString());
    juce::MemoryOutputStream out(dest, false);
    out.writeString(juce::JSON::toString(juce::var(o), true));
}

void KeimlingProcessor::setStateInformation(const void* data, int size) {
    juce::MemoryInputStream in(data, size_t(size), false);
    auto v = juce::JSON::parse(in.readString());
    if (!v.isObject()) return;

    if (auto xml = juce::parseXML(v["params"].toString()); xml && xml->hasTagName(params.state.getType()))
        params.replaceState(juce::ValueTree::fromXml(*xml));

    const int slot = activeSlot();
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        if (v["bank"].isString()) bank_.setState(v["bank"].toString().toStdString());
        bank_.setActiveSlot(slot);
        loadSoundFromSlot(slot);
        // State from the synth-only version: one sound seed, no bank.
        Seed old;
        if (!v["bank"].isString() && seedFromVar(v["seed"], old)) {
            seed = old;
            storeSoundInSlot(slot);
        }
    }
    lastSlotParam_ = slot;
    dirty = bool(v["dirty"]);
    history.clear();
    history.setCapacity(int(v["histCap"]));
    branches = makeBranches(seed.branchSeed);
    if (!v["bank"].isString() && !v["branch"].isVoid()) setSelection(int(v["branch"]), float(double(v["growth"])));
    changed();
    markHarmonyDirty();
}

juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return new KeimlingEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KeimlingProcessor(); }
