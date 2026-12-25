#include "PluginProcessor.h"

// Audio, slots and parameters. The UI commands are in Commands.cpp, the editor in PluginEditor.cpp.

#include "Factory.h"

#include <cmath>

using namespace km;
using keimling::kNumSeedSlots;
using keimling::kNumStages;
using keimling::kNumVoices;
using keimling::PlaySnapshot;
using keimling::Sequencer;

namespace {
const char* const laneKeys[] = {"Bass", "Pad", "Arp", "Harm", "Mel", "Arp2", "Kick"};
uint64_t slotVariation(int slot) { return uint64_t(slot + 1) * uint64_t{0x9E3779B97F4A7C15}; }

// Clean up to 0.8, then a soft knee that never passes 1.
float softClip(float x) {
    const float a = std::abs(x);
    return a <= 0.8f ? x : std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f), x);
}
}  // namespace

// Layer sound "ast:<branch 1..7>:<growth 0..1>": the layer grows on that branch.
bool KeimlingProcessor::parseBranch(const std::string& s, int& branch, float& growth) {
    if (s.rfind("ast:", 0) != 0) return false;
    const auto parts = juce::StringArray::fromTokens(juce::String(s), ":", "");
    if (parts.size() != 3) return false;
    branch = juce::jlimit(1, numBranches, parts[1].getIntValue()) - 1;
    growth = juce::jlimit(0.0f, 1.0f, parts[2].getFloatValue());
    return true;
}

KeimlingProcessor::KeimlingProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      params(*this, nullptr, "KEIMLING", makeParameterLayout()) {
    auto raw = [this](const juce::String& id) { return params.getRawParameterValue(id); };
    auto bind = [this, raw](const juce::String& id) { return Bound{params.getParameter(id), raw(id), raw(id)->load()}; };
    pBranch = raw("branch");
    pGrowth = raw("growth");
    pPlay = raw("play");
    pTempo = raw("tempo");
    pSlot = raw("slot");
    pTranspose = raw("transpose");
    pDensity = raw("density");
    pReverb = raw("reverb");
    pRevSize = raw("reverbSize");
    pKeys = raw("keys");
    pBend = raw("bend");
    pCross = raw("cross");
    pLvlAst = raw("lvlAst");
    pLevel = {raw("lvlBass"), raw("lvlPad"), raw("lvlArp"), raw("lvlKeys")};
    for (size_t i = 0; i < size_t(kLanes); ++i) {
        pMute[i] = raw("mute" + juce::String(laneKeys[i]));
        pSolo[i] = raw("solo" + juce::String(laneKeys[i]));
    }
    for (int i = 0; i < numMacros; ++i) pMacro[size_t(i)] = raw(macroId(i));
    for (int i = 0; i < NG; ++i) geneP_[size_t(i)] = bind(geneId(i));
    for (int i = 0; i < numHarmonyGenes; ++i) harmP_[size_t(i)] = bind(harmonyId(i));
    phaseP_ = bind("phase");
    for (const char* id : {"play", "tempo", "transpose", "density", "reverb", "reverbSize", "keys", "bend",
                           "lvlBass", "lvlPad", "lvlArp", "lvlKeys", "cross", "lvlAst"})
        watched_.push_back(bind(id));
    for (const char* m : {"mute", "solo"})
        for (const char* l : laneKeys) watched_.push_back(bind(m + juce::String(l)));
    for (int i = 0; i < numMacros; ++i) watched_.push_back(bind(macroId(i)));

    for (auto& g : branchGain_) g.store(1.0f);
    // Start: every slot has base values; each gets its own variation so the 8
    // slots do not all sound the same. [ANNAHME]
    for (int i = 0; i < kNumSeedSlots; ++i) bank_.seed(i).randomSeed = slotVariation(i);
    resetMacros();
    changed();
    pushHarmony();
    for (int i = 0; i < kNumSeedSlots; ++i) { rebuildSlot(i); settle(i); }
    harmonyDirty_.store(false);
    startTimerHz(30);
}

KeimlingProcessor::~KeimlingProcessor() {
    stopTimer();
    import_.cancel();
}

bool KeimlingProcessor::isBusesLayoutSupported(const BusesLayout& l) const {
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() ||
           l.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
}

// The knobs a new instance starts with. Every knob can be assigned anew in the UI.
void KeimlingProcessor::resetMacros() {
    struct Def { const char* name; std::vector<MacroTarget> t; };
    const Def defs[numMacros] = {
        {"Helligkeit", {{F1C, 0.45f}, {F2C, 0.3f}}},
        {"Resonanz", {{F1R, 0.7f}}},
        {"Anschlag", {{AA, 0.6f}, {FA, 0.4f}}},
        {"Ausklang", {{AR, 0.55f}, {FR, 0.4f}, {AD, 0.3f}}},
        {"Bewegung", {{L1C, 0.6f}, {L2N, 0.5f}, {L2W, 0.4f}}},
        {"Breite", {{SP, 0.5f}, {O1D, 0.35f}, {CH, 0.5f}}},
        {"Biss", {{DR, 0.6f}, {F1D, 0.5f}, {F1E, 0.12f}}},
        {"Echo", {{EM, 0.5f}, {EF, 0.35f}}},
    };
    const juce::SpinLock::ScopedLockType lock(sharedLock);
    for (size_t i = 0; i < size_t(numMacros); ++i) {
        macroNames_[i] = juce::String::fromUTF8(defs[i].name);
        shared.macros[i] = {};
        for (size_t k = 0; k < defs[i].t.size(); ++k) shared.macros[i][k] = defs[i].t[k];
    }
    ++sharedVersion;
}

void KeimlingProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    sampleRate_ = sampleRate;
    for (auto& s : synths_) s.prepare(sampleRate);
    preview_.prepare(sampleRate);
    preview_.setPatch(sampledPatch(initGenome()));
    previewLeft_ = 0;
    for (auto& d : drums_) d.prepare(sampleRate);
    drumBuf_.assign(size_t(std::max(1, samplesPerBlock)), 0.0f);
    duck_.assign(size_t(std::max(1, samplesPerBlock)), 0.0f);
    duckNow_ = duckTo_ = 0.0f;
    duckHold_ = 0;
    layerBuf_.setSize(2 * kBuses, std::max(1, samplesPerBlock));
    uiNotes.reset(sampleRate);
    for (auto& o : outOn_) o.fill(false);
    for (auto* b : {&generated_, &live_in_, &midiOut_}) b->ensureSize(8192);
    reverb_.setSampleRate(sampleRate);
    reverb_.reset();
    reverbTail_ = 0;
    audioSeen = 0;
    patchKey_.fill(-99.0f);
    patchSlot_ = nullptr;
    wasPlaying_ = false;
    lastLoop_ = -1;
    auditionNow_ = nullptr;
    auditionBeat_.store(-1.0);
    held_.fill({});
    liveRef_.fill(0);
    for (auto& s : sounding_) s.fill(-1);
    for (auto& s : trackOn_) s.fill(-1);
    for (auto& s : astSounding_) s.fill(-1);
    for (size_t i = 0; i < level_.size(); ++i) level_[i] = 0.0f;
    drumLevel_.fill(0.0f);
    // The sounds now, so that their echo and instruments are there for the first note.
    if (const LivePtr live = std::atomic_load(&live_[size_t(activeSlot())])) updatePatches(*live, activeSlot(), 0, double(pTempo->load()));
    for (auto& y : synths_) y.provide();
    patchSlot_ = nullptr;
}

// ===========================================================================
// Audio thread
// ===========================================================================

// Sound of the four synths: genes, branch, stage brightness, macros.
void KeimlingProcessor::updatePatches(const LiveSlot& ls, int slot, int stage, double bpm) {
    bool fresh = &ls != patchSlot_;
    patchSlot_ = &ls;
    if (const int sv = sharedVersion.load(); sv != audioSeen) {
        const juce::SpinLock::ScopedTryLockType lock(sharedLock);
        if (lock.isLocked()) {
            audioCopy = shared;
            audioSeen = sv;
            fresh = true;
        }
    }
    const bool bound = boundSlot_.load() == slot;
    auto key = patchKey_;
    size_t k = 0;
    for (size_t i = 0; i < size_t(NG); ++i) key[k++] = bound ? geneP_[i].raw->load() : ls.genes[i];
    for (auto* m : pMacro) key[k++] = m->load();
    key[k++] = bound ? pBranch->load() : 0.0f;
    key[k++] = pGrowth->load();
    key[k++] = ls.stage[size_t(stage)].brightness;
    key[k++] = float(slot);
    key[k++] = pCross->load();
    key[k++] = float(bpm);
    if (!fresh && key == patchKey_) return;
    patchKey_ = key;

    Genome own;
    std::copy_n(key.begin(), size_t(NG), own.begin());
    const Genome base = own;
    const int branch = bound ? int(pBranch->load()) - 1 : -1;
    own = patchAt(own, audioCopy.locks, audioCopy.br, branch, pGrowth->load());
    // [ANNAHME] Stage brightness 0.5 = sound as designed; lower/higher moves filter 1 down/up.
    const float bright = (ls.stage[size_t(stage)].brightness - 0.5f) * 0.4f;
    auto applyMacros = [&](Genome& g) {
        for (size_t m = 0; m < size_t(numMacros); ++m) {
            const float v = pMacro[m]->load();
            if (v == 0.0f) continue;
            for (const auto& t : audioCopy.macros[m])
                if (t.gene >= 0) g[size_t(t.gene)] = juce::jlimit(0.0f, 1.0f, g[size_t(t.gene)] + v * t.depth);
        }
    };
    const auto& br = bound ? audioCopy.br : ls.branches;
    const auto& locks = bound ? audioCopy.locks : ls.locks;
    auto place = [this](float t) { return juce::jlimit(0.0f, 1.0f, t + pCross->load()); };
    for (size_t s = 0; s < size_t(kVoices); ++s) {
        if (isAst(s) || (s >= size_t(kExtra) && !ls.extra[s - size_t(kExtra)].on)) continue;
        const bool layer = s != size_t(kLayers);
        Genome g = ls.hasSound[s] ? ls.sound[s] : own;
        if (const auto& ob = ls.onBranch[s]; bound && ob.branch >= 0)
            g = patchAt(base, audioCopy.locks, audioCopy.br, ob.branch, ob.growth);
        else if (bound && ls.grown[s].on) g = grownSound(ls.grown[s], base);
        // On a branch with a snippet the synth plays the snippet, changed by the same mutation.
        const int on = layer ? ls.onBranch[s].branch : branch;
        if (on >= 0 && ls.ast[size_t(on)].body) {
            const auto& a = ls.ast[size_t(on)];
            const float t = place(layer ? a.t : pGrowth->load());
            g = sampledPatch(patchAt(base, locks, br, on, t));
            synths_[s].setBody(a.body, t);
        } else synths_[s].setBody(nullptr, 0.0f);
        if (layer) {
            g[F1C] = juce::jlimit(0.0f, 1.0f, g[F1C] + bright);
            fitLane(g, kindOf(laneOf(s)), bpm, ls.kick.on);
        }
        applyMacros(g);
        synths_[s].setPatch(g);
    }
    for (size_t b = 0; b < size_t(kAst); ++b) {
        const auto& a = ls.ast[b];
        auto& syn = synths_[size_t(kSynths) + b];
        syn.setBody(a.body, place(a.t));
        if (!a.body) continue;
        Genome g = sampledPatch(patchAt(base, locks, br, int(b), place(a.t)));
        g[F1C] = juce::jlimit(0.0f, 1.0f, g[F1C] + bright);
        applyMacros(g);
        syn.setPatch(g);
    }
    if (isNonRealtime()) for (auto& y : synths_) y.provide();   // a bounce does not wait for the timer
    for (size_t i = 0; i < drums_.size(); ++i) drums_[i].set(ls.drums[i].sample, i == 0 ? ls.kick.tune : 0.0f, i == 0 ? ls.kick.decay : 1.0f);
}

// The four pieces of the drum lane into its bus, and how far the kick pushes the others back.
void KeimlingProcessor::renderDrums(const LiveSlot* ls, int n, double bpm, bool& heard, bool& ducks) {
    float* L = layerBuf_.getWritePointer(2 * kKick);
    float* R = layerBuf_.getWritePointer(2 * kKick + 1);
    juce::FloatVectorOperations::clear(L, n);
    juce::FloatVectorOperations::clear(R, n);
    if (int(drumBuf_.size()) < n) { drumBuf_.resize(size_t(n)); duck_.resize(size_t(n)); }
    const float room = ls != nullptr && ls->kick.on && laneAudible(laneOf(size_t(kKick))) ? ls->kick.room : 0.0f;
    const float rise = 1.0f - std::exp(-1.0f / (0.002f * float(sampleRate_)));
    const float fall = std::exp(-1.0f / (float(juce::jlimit(0.05, 0.3, 14.0 / bpm)) * float(sampleRate_)));
    ducks = room > 0.0f && (duckNow_ > 1e-4f || duckTo_ > 0.0f);
    int duckPos = 0;
    auto duckTo = [&](int at) {
        for (; duckPos < at; ++duckPos) {
            if (duckHold_ > 0) { --duckHold_; duckNow_ += (duckTo_ - duckNow_) * rise; }
            else { duckTo_ = 0.0f; duckNow_ *= fall; }
            duck_[size_t(duckPos)] = duckNow_ * room;
        }
    };
    for (size_t p = 0; p < drums_.size(); ++p) {
        auto& player = drums_[p];
        float* x = drumBuf_.data();
        int pos = 0;
        bool here = !player.silent();
        for (const auto meta : generated_) {
            const auto m = meta.getMessage();
            if (m.getChannel() != kKick + 1 || !m.isNoteOn() || size_t(keimling::drumOf(m.getNoteNumber()) + 1) != p) continue;
            const int at = juce::jlimit(pos, n, meta.samplePosition);
            if (at > pos) player.render(x + pos, at - pos);
            pos = at;
            here = true;
            player.noteOn(m.getFloatVelocity(), m.getNoteNumber() == keimling::kOpenHatNote);
            if (p == 0) {
                duckTo(at);
                duckTo_ = m.getFloatVelocity();
                duckHold_ = int(0.03 * sampleRate_);
                ducks |= room > 0.0f;
            }
        }
        const float to = ls != nullptr ? ls->drums[p].level : 0.0f, from = std::exchange(drumLevel_[p], to);
        if (!here) continue;
        heard = true;
        if (n > pos) player.render(x + pos, n - pos);
        for (int i = 0; i < n; ++i) {
            const float v = x[i] * (from + (to - from) * float(i + 1) / float(n));
            L[i] += v;
            R[i] += v;
        }
    }
    duckTo(n);
}

// Live note or controller for the fourth synth. Channel 16 marks notes the UI
// wants to hear exactly as sent (chord preview), without one-finger chords.
void KeimlingProcessor::handleLive(const juce::MidiMessage& m, int at, const LiveSlot* ls) {
    auto& syn = synths_[kLayers];
    if (m.isNoteOnOrOff()) {
        const auto n = size_t(m.getNoteNumber());
        auto release = [&] {
            const bool out = held_[n].out;
            for (auto& x : held_[n].notes) {
                if (x >= 0 && --liveRef_[size_t(x)] <= 0) {
                    liveRef_[size_t(x)] = 0;
                    syn.noteOff(x);
                    if (out) generated_.addEvent(juce::MidiMessage::noteOff(kLayers + 1, x), at);
                }
                x = -1;
            }
        };
        release();
        if (!m.isNoteOn()) return;
        auto& h = held_[n].notes;
        const bool chordMode = pKeys->load() > 0.5f && m.getChannel() != 16 && ls != nullptr;
        if (chordMode) {
            const auto& c = ls->keyChord[n % 12];
            const int shift = 12 * (int(n) / 12 - 5) + int(pTranspose->load());
            size_t k = 0;
            for (int8_t x : c)
                if (const int p = x + shift; x >= 0 && p >= 0 && p <= 127) h[k++] = int8_t(p);
        } else {
            h[0] = int8_t(n);
        }
        const bool chord = h[1] >= 0;
        // Other tracks may take their notes from this one, so a track passes single notes on too.
        const bool out = held_[n].out = chord || (trackMode_.load() && m.getChannel() <= kLayers + 1);
        for (int8_t x : h) {
            if (x < 0) continue;
            ++liveRef_[size_t(x)];
            syn.noteOn(x, m.getFloatVelocity() * (chord ? 0.8f : 1.0f));
            if (out) generated_.addEvent(juce::MidiMessage::noteOn(kLayers + 1, x, m.getVelocity()), at);
        }
    } else if (m.isPitchWheel()) {
        syn.setBend(float(m.getPitchWheelValue() - 8192) / 8192.0f * pBend->load());
    } else if (m.isChannelPressure()) {
        for (auto& s : synths_) s.setPressure(float(m.getChannelPressureValue()) / 127.0f);
    } else if (m.isControllerOfType(1)) {
        for (auto& s : synths_) s.setMod(float(m.getControllerValue()) / 127.0f);
    } else if (m.isSustainPedalOn() || m.isSustainPedalOff()) {
        syn.setSustain(m.isSustainPedalOn());
    } else if (m.isAllNotesOff() || m.isAllSoundOff()) {
        for (int i = 0; i < 128; ++i)
            if (liveRef_[size_t(i)] > 0) generated_.addEvent(juce::MidiMessage::noteOff(kLayers + 1, i), at);
        held_.fill({});
        liveRef_.fill(0);
        syn.setSustain(false);
        syn.allNotesOff();
    }
}

// Solo on any layer silences the others; mute wins. Live notes always sound.
bool KeimlingProcessor::laneAudible(int lane) const {
    if (pMute[size_t(lane)]->load() > 0.5f) return false;
    bool anySolo = false;
    for (auto* s : pSolo) anySolo |= s->load() > 0.5f;
    return !anySolo || pSolo[size_t(lane)]->load() > 0.5f;
}

void KeimlingProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (n <= 0) return;
    if (layerBuf_.getNumSamples() < n) layerBuf_.setSize(2 * kBuses, n, false, false, true);  // host sent a bigger block

    // Bounce faster than real time: the timer is too slow, so follow automation here.
    if (isNonRealtime() && (pullHarmony() || harmonyDirty_.exchange(false))) rebuildSlot(activeSlot());

    const int slot = activeSlot();
    const LivePtr livePtr = std::atomic_load(&live_[size_t(slot)]);
    const LiveSlot* ls = livePtr.get();

    live_in_.clear();
    generated_.clear();
    const bool track = trackMode_.load();
    auto trackOff = [&](size_t part, size_t pitch, int at) {
        auto& p = trackOn_[part][pitch];
        if (p >= 0) generated_.addEvent(juce::MidiMessage::noteOff(int(part) + 1, p), at);
        p = -1;
    };
    auto allTrackOff = [&](int at) {
        for (size_t s = 0; s < trackOn_.size(); ++s)
            for (size_t p = 0; p < 128; ++p) trackOff(s, p, at);
    };
    if (wasTrack_ && !track) allTrackOff(0);
    wasTrack_ = track;
    for (const auto meta : midi) {
        const auto m = meta.getMessage();
        const int at = meta.samplePosition;
        const int ast = m.getChannel() - 1 - kAstPart;
        const bool forAst = ast >= 0 && ast < kAst && ls != nullptr && ls->ast[size_t(ast)].body != nullptr;
        const int extra = m.getChannel() - 1 - kExtra;
        const bool forExtra = ls != nullptr && (extra == kNumVoices ? ls->kick.on : extra >= 0 && extra < kNumVoices && ls->extra[size_t(extra)].on);
        if (track && m.isNoteOnOrOff() && (m.getChannel() <= kLayers || forAst || forExtra || (m.isNoteOff() && extra >= 0 && extra <= kNumVoices))) {
            const auto part = size_t(m.getChannel() - 1), pitch = size_t(m.getNoteNumber());
            trackOff(part, pitch, at);
            if (m.isNoteOn()) {
                trackOn_[part][pitch] = int8_t(juce::jlimit(0, 127, int(pitch) + (part == size_t(kKick) ? 0 : int(pTranspose->load()))));
                generated_.addEvent(juce::MidiMessage::noteOn(int(part) + 1, trackOn_[part][pitch], m.getVelocity()), at);
            }
            continue;
        }
        if (track && (m.isAllNotesOff() || m.isAllSoundOff())) allTrackOff(at);
        live_in_.addEvent(m, at);
    }
    uiNotes.removeNextBlockOfMessages(live_in_, n);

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
    const bool run = ls != nullptr && (hostPlaying || pPlay->load() > 0.5f);
    const bool ownLoop = !(track && hostPlaying);  // on a track the button only previews while the song stands
    hostPlaying_.store(hostPlaying);
    songBpm_.store(float(bpm));
    const double beatsPerSample = bpm / 60.0 / sampleRate_;
    double start = 0.0;
    const int transpose = int(pTranspose->load());
    auto emit = [&](const Sequencer::Event& e) {
        const int at = juce::jlimit(0, n - 1, int((e.beat - start) / beatsPerSample));
        const int ch = keimling::midiChannelFor(e.part);
        // A note ends with the pitch it started with, also when Transpose moved meanwhile.
        auto& map = sounding_[size_t(e.part)][size_t(e.pitch)];
        if (e.on) {
            map = int8_t(juce::jlimit(0, 127, e.pitch + (e.part == keimling::Part::Kick ? 0 : transpose)));
            generated_.addEvent(juce::MidiMessage::noteOn(ch, map, juce::uint8(e.velocity)), at);
        } else {
            generated_.addEvent(juce::MidiMessage::noteOff(ch, map >= 0 ? map : e.pitch), at);
        }
    };
    auto emitAst = [&](size_t b, const Sequencer::Event& e) {
        const int at = juce::jlimit(0, n - 1, int((e.beat - start) / beatsPerSample));
        const int ch = kAstPart + 1 + int(b);
        auto& map = astSounding_[b][size_t(e.pitch)];
        if (e.on) {
            map = int8_t(juce::jlimit(0, 127, e.pitch + transpose));
            generated_.addEvent(juce::MidiMessage::noteOn(ch, map, juce::uint8(e.velocity)), at);
        } else {
            generated_.addEvent(juce::MidiMessage::noteOff(ch, map >= 0 ? map : e.pitch), at);
        }
    };
    auto astOff = [&](double beat) {
        for (size_t b = 0; b < size_t(kAst); ++b)
            if (astSeq_[b].activeCount() > 0) astSeq_[b].allNotesOff(beat, [&](const Sequencer::Event& e) { emitAst(b, e); });
    };
    // Automatic phases follow the song position; a chosen phase stays.
    const int phase = int(phaseP_.raw->load());
    auto stageAt = [&](int64_t bar) {
        return phase > 0 ? keimling::StagePos{phase - 1, 0, 0} : ls->path.at(bar);
    };
    int stage = ls != nullptr ? stageAt(0).stage : 0;
    if (!run) {
        if (wasPlaying_) { sequencer_.allNotesOff(0.0, emit); astOff(0.0); }
        wasPlaying_ = false;
        lastLoop_ = -1;
        running_.store(false);
        playStage_.store(stage);
        playBar_.store(0);
        playStep_.store(0);
    } else {
        if (!hostPlaying && !wasPlaying_) internalBeat_ = 0.0;
        if (const double to = seekTo_.exchange(-1.0); to >= 0.0 && !hostPlaying) internalBeat_ = to;
        start = hostPlaying ? hostBeat : internalBeat_;
        const double end = start + n * beatsPerSample;
        if (!ownLoop && sequencer_.activeCount() > 0) sequencer_.allNotesOff(start, emit);
        if (!ownLoop) astOff(start);
        const double bpb = ls->stage[0].beatsPerBar, loopLen = ls->stage[0].loopLengthBeats;
        stage = stageAt(int64_t(std::floor(start / bpb + 1e-9))).stage;
        // Go on exactly where the block before stopped: the positions of a host are rounded, and a note
        // on the one that falls between two blocks would be lost or come twice.
        double t = wasPlaying_ && std::abs(start - playedTo_) < beatsPerSample ? playedTo_ : start;
        while (t < end - 1e-12) {
            const double bar = std::floor(t / bpb + 1e-9);
            const double segEnd = std::min(end, (bar + 1.0) * bpb);
            const auto sp = stageAt(int64_t(bar));
            if (ownLoop) {
                sequencer_.process(t, segEnd, ls->stage[size_t(sp.stage)], emit);
                for (size_t b = 0; b < size_t(kAst); ++b)
                    if (const auto& notes = ls->astNotes[size_t(sp.stage)][b]; !notes.notes.empty() || astSeq_[b].activeCount() > 0)
                        astSeq_[b].process(t, segEnd, notes, [&](const Sequencer::Event& e) { emitAst(b, e); });
            }
            playStage_.store(sp.stage);
            playBar_.store(sp.bar);
            playStep_.store(sp.step);
            t = segEnd;
        }
        playedTo_ = t;
        if (!hostPlaying) internalBeat_ = end;
        wasPlaying_ = true;
        running_.store(true);
        const auto loop = int64_t(std::floor(end / loopLen));
        if (lastLoop_ >= 0 && loop > lastLoop_ && loop - lastLoop_ <= 4) pendingLoops_ += int(loop - lastLoop_);
        lastLoop_ = loop;
        songBeat_.store(std::max(0.0, end));
        loopBeat_.store(std::fmod(std::max(0.0, end), loopLen));
    }
    // One bar between its neighbours, once. Never over the song.
    if (const int id = auditionId_.load(); id != auditionSeen_) {
        auditionSeen_ = id;
        if (auditionNow_) auditionSeq_.allNotesOff(auditionAt_, [&](const Sequencer::Event& e) { start = auditionAt_; emit(e); });
        auditionNow_ = std::atomic_load(&audition_);
        auditionAt_ = 0.0;
        auditionBeat_.store(auditionNow_ ? 0.0 : -1.0);
    }
    if (auditionNow_) {
        start = auditionAt_;
        const double end = std::min(start + n * beatsPerSample, auditionNow_->loopLengthBeats);
        if (hostPlaying || run || end >= auditionNow_->loopLengthBeats) {
            auditionSeq_.allNotesOff(end, emit);
            auditionNow_ = nullptr;
            auditionBeat_.store(-1.0);
        } else {
            auditionSeq_.process(start, end, *auditionNow_, emit);
            auditionAt_ = end;
            stage = int(auditionNow_->stage);
            auditionBeat_.store(end);
        }
    }
    if (ls != nullptr) updatePatches(*ls, slot, stage, bpm);

    // Render each layer, note starts sample-accurate.
    std::array<bool, kBuses> audible{};
    for (int s = 0; s < kVoices; ++s) {
        auto& syn = synths_[s];
        float* L = layerBuf_.getWritePointer(2 * s);
        float* R = layerBuf_.getWritePointer(2 * s + 1);
        int pos = 0;
        auto renderTo = [&](int at) {
            at = juce::jlimit(pos, n, at);
            if (at > pos) syn.render(L + pos, R + pos, at - pos);
            pos = at;
        };
        audible[size_t(s)] = !syn.silent();
        if (s == kLayers) {
            for (const auto meta : live_in_) {
                renderTo(meta.samplePosition);
                handleLive(meta.getMessage(), meta.samplePosition, ls);
            }
        } else {
            for (const auto meta : generated_) {
                const auto m = meta.getMessage();
                if (m.getChannel() != s + 1) continue;
                renderTo(meta.samplePosition);
                if (m.isNoteOn()) syn.noteOn(m.getNoteNumber(), m.getFloatVelocity());
                else syn.noteOff(m.getNoteNumber());
            }
        }
        renderTo(n);
        audible[size_t(s)] = audible[size_t(s)] || !syn.silent();
    }
    bool ducks = false;
    renderDrums(ls, n, bpm, audible[size_t(kKick)], ducks);

    // Mix the layers; levels glide over the block so automation does not click.
    float* outL = buffer.getWritePointer(0);
    float* outR = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : nullptr;
    for (int c = 0; c < buffer.getNumChannels(); ++c) buffer.clear(c, 0, n);
    if (!outR) outR = layerBuf_.getWritePointer(1);  // mono: mixed down below
    float* mixL = layerBuf_.getWritePointer(0);
    float* mixR = layerBuf_.getWritePointer(1);
    bool any = false;
    bool anySolo = false;
    for (auto* p : pSolo) anySolo |= p->load() > 0.5f;
    for (int s = 0; s < kBuses; ++s) {
        const float from = level_[size_t(s)];
        float to = s < kVoices ? branchGain_[size_t(s)].load() : 1.0f;
        if (isAst(size_t(s))) {
            const auto* a = ls != nullptr ? &ls->ast[size_t(s - kAstPart)] : nullptr;
            // Switched off it stays silent, except for notes of a clip that were written for it.
            to *= a == nullptr || anySolo || (!a->on && !(track && hostPlaying)) ? 0.0f : a->level * pLvlAst->load();
        } else if (s >= kExtra) {
            const bool there = ls != nullptr && laneAudible(laneOf(size_t(s)));
            if (s == kKick) to *= there && ls->kick.on ? 1.0f : 0.0f;
            else to *= there && ls->extra[size_t(s - kExtra)].on ? ls->extra[size_t(s - kExtra)].level : 0.0f;
        } else to *= s < kLayers && !laneAudible(s) ? 0.0f : pLevel[size_t(s)]->load() * (s < kLayers && ls != nullptr ? ls->trim[size_t(s)] : 1.0f);
        level_[size_t(s)] = to;
        any |= s != kKick && audible[size_t(s)];
        layerBuf_.applyGainRamp(2 * s, 0, n, from, to);
        layerBuf_.applyGainRamp(2 * s + 1, 0, n, from, to);
        if (ducks && s != kKick && audible[size_t(s)]) {
            const float deep = s == 0 ? 1.0f : s == 1 ? 0.8f : 0.5f;    // bass and pad make the most room
            for (int c = 0; c < 2; ++c) {
                float* x = layerBuf_.getWritePointer(2 * s + c);
                for (int i = 0; i < n; ++i) x[i] *= 1.0f - deep * duck_[size_t(i)];
            }
        }
        if (s == 0 || s == kKick || !audible[size_t(s)]) continue;   // the drums join behind all effects
        juce::FloatVectorOperations::add(mixL, layerBuf_.getReadPointer(2 * s), n);
        juce::FloatVectorOperations::add(mixR, layerBuf_.getReadPointer(2 * s + 1), n);
    }
    // A snippet from the overview, just as it is
    if (const int id = previewId_.load(); id != previewSeen_) {
        const juce::SpinLock::ScopedTryLockType lock(previewLock_);
        if (lock.isLocked()) {
            previewSeen_ = id;
            preview_.allNotesOff();
            if (previewBody_) {
                preview_.setBody(previewBody_, previewCross_);
                preview_.noteOn(juce::roundToInt(previewBody_->root), 0.9f);
                previewLeft_ = int(juce::jlimit(0.3, 6.0, double(previewBody_->loopA >= 0 ? previewBody_->loopB : previewBody_->size()) / previewBody_->rate) * sampleRate_);
            }
        }
    }
    if (previewLeft_ > 0 && (previewLeft_ -= n) <= 0) preview_.allNotesOff();
    if (!preview_.silent()) {
        float* L = layerBuf_.getWritePointer(2 * kLayers);      // mixed already, free again
        float* R = layerBuf_.getWritePointer(2 * kLayers + 1);
        preview_.render(L, R, n);
        juce::FloatVectorOperations::addWithMultiply(mixL, L, 0.6f, n);
        juce::FloatVectorOperations::addWithMultiply(mixR, R, 0.6f, n);
        any = true;
    }
    // The drums stay raw: no reverb, no saturation, no limiter. They are added at the very end, and
    // where both together would clip, the rest gives way.
    const float* drumL = layerBuf_.getReadPointer(2 * kKick);
    const float* drumR = layerBuf_.getReadPointer(2 * kKick + 1);
    auto withDrum = [](float mix, float drum) { return juce::jlimit(std::min(-1.0f, drum), std::max(1.0f, drum), softClip(mix) + drum); };
    if (any) reverbTail_ = int(sampleRate_ * 8.0);
    const float wet = pReverb->load();
    if (wet > 0.0f && reverbTail_ > 0) {
        juce::Reverb::Parameters rp;
        rp.roomSize = 0.35f + 0.6f * pRevSize->load();
        rp.damping = 0.45f;
        rp.wetLevel = wet * 0.45f;
        rp.dryLevel = 0.5f;  // juce::Reverb doubles the dry signal
        rp.width = 1.0f;
        reverb_.setParameters(rp);
        reverb_.processStereo(mixL, mixR, n);
        reverbTail_ -= n;
    } else if (wet <= 0.0f && reverbTail_ > 0 && !any) {
        reverb_.reset();
        reverbTail_ = 0;
    }
    if (buffer.getNumChannels() > 1) {
        for (int i = 0; i < n; ++i) {
            outL[i] = withDrum(mixL[i], drumL[i]);
            outR[i] = withDrum(mixR[i], drumR[i]);
        }
    } else {
        for (int i = 0; i < n; ++i) outL[i] = 0.5f * (withDrum(mixL[i], drumL[i]) + withDrum(mixR[i], drumR[i]));
    }

    // A silenced layer sends no notes either, and what it holds ends now.
    midiOut_.clear();
    for (size_t s = 0; s < size_t(kLanes); ++s)
        if (!laneAudible(int(s)))
            for (size_t p = 0; p < 128; ++p)
                if (std::exchange(outOn_[s][p], false)) midiOut_.addEvent(juce::MidiMessage::noteOff(int(keimling::partOfLane(int(s))) + 1, int(p)), 0);
    for (const auto meta : generated_) {
        const auto m = meta.getMessage();
        if (const int lane = laneOf(size_t(m.getChannel() - 1)); m.isNoteOnOrOff() && lane >= 0) {
            const auto s = size_t(lane);
            auto& held = outOn_[s][size_t(m.getNoteNumber())];
            if (m.isNoteOn() ? !laneAudible(lane) : !held) continue;
            held = m.isNoteOn();
        }
        midiOut_.addEvent(m, meta.samplePosition);
    }
    midi.swapWith(midiOut_);  // MIDI out: ch 1 bass, 2 pad, 3 arp, 4 one-finger chords, 5 to 11 the branches of a song, 12 harmony, 13 melody, 14 second arp, 15 kick
}

// ===========================================================================
// Message thread: slots, parameters, live data
// ===========================================================================
void KeimlingProcessor::timerCallback() {
    takeAi();
    if (std::exchange(hearing_, ai_.listening()) != ai_.listening()) ++harmonyVersion_;
    takeSong();
    for (auto& y : synths_) if (y.lacking()) y.provide();
    if (preview_.lacking()) preview_.provide();
    if (int loops = pendingLoops_.exchange(0); loops > 0 && !isNonRealtime() && !trackMode()) mutateOnLoop(loops);
    if (const int slot = activeSlot(); slot != soundSlot_) switchSlot(slot);
    if (pullSoundGenes()) {
        dirty = true;
        ++version;
    }
    if (pullHarmony()) markHarmonyDirty();
    for (auto& w : watched_)
        if (const float v = w.raw->load(); v != w.last) {
            w.last = v;
            ++harmonyVersion_;
            if (w.raw == pDensity) harmonyDirty_.store(true);
            if (w.raw == pCross && seed.song.isNotEmpty()) { harmonyDirty_.store(true); edited(); }
        }
    if (harmonyDirty_.exchange(false)) rebuildSlot(activeSlot());

    evenOutBranches();
    if (trackMode() && hostPlaying_.load() && pPlay->load() > 0.5f) setParam("play", 0.0f);  // the preview ends with the song start

    // Tell the arrangement about new notes once a movement has come to rest.
    if (edited_ && juce::Time::getMillisecondCounter() - editTime_ >= 150) {
        edited_ = false;
        if (const auto f = noteFingerprint(); f != knownNotes_) {
            knownNotes_ = f;
            if (onChordsEdited) onChordsEdited();
        }
    }

    // End gestures the UI did not close itself (mouse released outside).
    const auto nowMs = juce::Time::getMillisecondCounter();
    for (size_t i = openGestures_.size(); i-- > 0;)
        if (nowMs - openGestures_[i].second > 1500) {
            openGestures_[i].first->endChangeGesture();
            openGestures_.erase(openGestures_.begin() + long(i));
        }
    std::lock_guard<std::mutex> lock(buildMutex_);
    retired_.erase(std::remove_if(retired_.begin(), retired_.end(), [](const auto& p) { return p.use_count() <= 1; }),
                   retired_.end());
    std::erase_if(bodies_, [](const auto& h) { return h.body.use_count() <= 1; });
}

void KeimlingProcessor::rebuildSlot(int slot) {
    HSeed s;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        s = bank_.seed(slot);
    }
    auto ls = std::make_shared<LiveSlot>();
    for (int i = 0; i < kNumStages; ++i) {
        ls->stage[size_t(i)] = keimling::buildSnapshot(s, keimling::Stage(i), pDensity->load());
    }
    ls->path = keimling::phasePath(s);
    Seed snd;
    ls->genes = !s.soundJson.empty() && seedFromVar(juce::JSON::parse(juce::String::fromUTF8(s.soundJson.c_str())), snd)
                    ? snd.genes : initGenome();
    for (size_t i = 0; i < size_t(kNumVoices); ++i) ls->extra[i] = {s.voices[i].on, s.voices[i].level};
    ls->trim = s.trim;
    ls->kick.on = s.kick.on;
    ls->kick.decay = s.kick.decay;
    ls->kick.room = s.kick.room;
    ls->drums[0] = {s.kick.level, kickSample(s.kick.sample)};
    for (size_t i = 0; i < s.drums.size(); ++i) ls->drums[i + 1] = {s.drums[i].level, kickSample(s.drums[i].sample, int(i))};
    ls->kick.tune = juce::jlimit(-12.0f, 12.0f, s.kick.tune + (s.kick.keyed ? keyShift(*ls->drums[0].sample, ls->stage[0].arrangement.keyPc) : 0.0f));
    for (int lane = 0; lane < kLanes - 1; ++lane) {
        const auto i = size_t(keimling::partOfLane(lane));
        if (lane >= kLayers && !s.voices[size_t(lane - kLayers)].on) continue;
        const std::string& text = lane < kLayers ? s.layerSounds[i] : s.voices[size_t(lane - kLayers)].sound;
        if (const auto* g = balancedSound(text, kindOf(lane))) {
            ls->hasSound[i] = true;
            ls->sound[i] = *g;
        } else if (auto& ob = ls->onBranch[i]; parseBranch(text, ob.branch, ob.growth)) {
            // For a slot the parameters do not stand for; the active one follows the genes live.
            ls->hasSound[i] = true;
            ls->sound[i] = patchAt(ls->genes, snd.locks, makeBranches(snd.branchSeed), ob.branch, ob.growth);
        } else if (ls->grown[i] = parseGrown(text); ls->grown[i].on) {
            ls->hasSound[i] = true;
            ls->sound[i] = grownSound(ls->grown[i], ls->genes);
        }
    }
    if (snd.song.isNotEmpty()) ls->song = song::load(snd.song);
    ls->branches = makeBranches(snd.branchSeed);
    ls->locks = snd.locks;
    if (ls->song) {
        for (size_t b = 0; b < size_t(kAst); ++b) {
            const auto& a = snd.ast[b];
            const auto* sn = ls->song->find(a.snippet);
            if (sn == nullptr) continue;
            auto& to = ls->ast[b];
            to.body = bodyFor(ls->song, a.snippet, int(b), snd.branchSeed);
            to.t = a.t;
            to.level = a.level;
            to.on = a.on;
            if (!a.on) continue;
            const float cross = juce::jlimit(0.0f, 1.0f, a.t + pCross->load());
            const auto match = song::matchFor(*ls->song, sn->role, int(b), snd.branchSeed);
            for (int i = 0; i < kNumStages; ++i) {
                auto& notes = ls->astNotes[size_t(i)][b];
                const auto& st = ls->stage[size_t(i)];
                notes.loopLengthBeats = st.loopLengthBeats;
                notes.beatsPerBar = st.beatsPerBar;
                notes.notes = song::weave(st, *ls->song, *sn, match.partner, cross, int(b), s.randomSeed);
            }
        }
    }
    const auto kb = keimling::Arranger::keyboardChords(keimling::playGenome(s, s.currentStage));
    for (size_t k = 0; k < 12; ++k) {
        ls->keyChord[k].fill(-1);
        for (size_t i = 0; i < std::min<size_t>(6, kb[k].notes.size()); ++i) ls->keyChord[k][i] = int8_t(kb[k].notes[i]);
    }
    auto old = std::atomic_exchange(&live_[size_t(slot)], LivePtr(std::move(ls)));
    ++chordsVersion_;
    if (!edited_ && !isNonRealtime() && slot == activeSlot()) knownNotes_ = noteFingerprint();
    std::lock_guard<std::mutex> lock(buildMutex_);
    if (old) retired_.push_back(std::move(old));
}

// Mutation changes the loudness by up to 60 dB, so many places of the plant were as
// good as silent. Each sound on a branch is measured and brought near the loudness of
// the seed. [ANNAHME] At most +18 / -12 dB, so quiet characters stay a little quieter.
void KeimlingProcessor::evenOutBranches() {
    const auto now = juce::Time::getMillisecondCounter();
    if (isNonRealtime() || now - gainTime_ < 120 || boundSlot_.load() != soundSlot_) return;
    const auto ls = std::atomic_load(&live_[size_t(soundSlot_)]);
    if (!ls) return;
    static constexpr int notes[kVoices] = {41, 62, 76, 62, 0, 0, 0, 0, 0, 0, 0, 67, 74, 84};
    int measured = 0;
    auto level = [&](size_t i, const Genome& g, int note, const std::shared_ptr<const Body>& body = nullptr, float cross = 0.0f) {
        if (gainFor_[i] != g || gainBody_[i] != body.get() || gainCross_[i] != cross) {
            if (measured >= 3) return gainDb_[i];   // the rest next time
            gainFor_[i] = g;
            gainBody_[i] = body.get();
            gainCross_[i] = cross;
            gainDb_[i] = soundLevel(g, note, body, cross);
            ++measured;
        }
        return gainDb_[i];
    };
    const float target = level(size_t(kVoices), seed.genes, 62);
    // Snippets are brought to the loudness of a layer, wherever they are on the branch.
    auto snippetGain = [&](size_t s, size_t b, float t) {
        t = juce::jlimit(0.0f, 1.0f, t + pCross->load());
        const auto& body = ls->ast[b].body;
        const float db = level(s, sampledPatch(patchAt(seed.genes, seed.locks, branches, int(b), t)), juce::roundToInt(body->root), body, t);
        return juce::Decibels::decibelsToGain(juce::jlimit(-12.0f, 12.0f, layerLevel(1) - db));
    };
    for (size_t b = 0; b < size_t(kAst); ++b)
        if (ls->ast[b].body && ls->ast[b].on) branchGain_[size_t(kAstPart) + b].store(snippetGain(size_t(kAstPart) + b, b, ls->ast[b].t));
    for (size_t s = 0; s < size_t(kVoices); ++s) {
        if (isAst(s) || (s >= size_t(kExtra) && !ls->extra[s - size_t(kExtra)].on)) continue;
        int branch = selBranch();
        float growth = selGrowth();
        if (ls->onBranch[s].branch >= 0) { branch = ls->onBranch[s].branch; growth = ls->onBranch[s].growth; }
        else if (ls->hasSound[s]) branch = -1;
        float gain = 1.0f;
        if (branch >= 0 && ls->ast[size_t(branch)].body) gain = snippetGain(s, size_t(branch), s != size_t(kLayers) ? ls->ast[size_t(branch)].t : growth);
        else if (branch >= 0 && growth > 0.0f) {
            const float db = level(s, patchAt(seed.genes, seed.locks, branches, branch, growth), notes[s]);
            gain = juce::Decibels::decibelsToGain(juce::jlimit(-12.0f, 18.0f, target - db));
        } else if (ls->grown[s].on) {  // the DNA has moved since it was grown
            const float db = level(s, grownSound(ls->grown[s], seed.genes), notes[s]);
            gain = juce::Decibels::decibelsToGain(juce::jlimit(-12.0f, 12.0f, layerLevel(s == size_t(kLayers) ? 1 : kindOf(laneOf(s))) - db));
        }
        branchGain_[s].store(gain);
    }
    if (measured > 0) gainTime_ = now;
}

// ---------------------------------------------------------------------------
// Keimling on a track of the arrangement
// ---------------------------------------------------------------------------
void KeimlingProcessor::setTrackMode(bool on) {
    if (trackMode_.exchange(on) != on) ++harmonyVersion_;
}

void KeimlingProcessor::showTrackNotes(std::vector<TrackNote> notes, double beats, std::vector<int> editedBars, double startBeat) {
    std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    clip_ = {std::move(notes), std::max(0.0, beats), startBeat, std::move(editedBars), clip_.version + 1};
    ++harmonyVersion_;
}

double KeimlingProcessor::naturalBeats() const {
    const auto ls = std::atomic_load(&live_[size_t(activeSlot())]);
    if (!ls) return 0.0;
    const int phase = int(phaseP_.raw->load());
    if (phase > 0) return ls->stage[size_t(phase - 1)].loopLengthBeats;
    return double(ls->path.bars() * ls->stage[0].beatsPerBar);
}

std::vector<KeimlingProcessor::TrackNote> KeimlingProcessor::trackNotes(double beats, double from) const {
    std::vector<TrackNote> out;
    const auto ls = std::atomic_load(&live_[size_t(activeSlot())]);
    if (!ls || beats <= 0.0) return out;
    const int phase = int(phaseP_.raw->load());
    const double bpb = ls->stage[0].beatsPerBar, to = from + beats;
    for (auto bar = int64_t(std::floor(std::max(0.0, from) / bpb)); double(bar) * bpb < to - 1e-9; ++bar) {
        const int stage = phase > 0 ? phase - 1 : ls->path.at(bar).stage;
        const auto& snap = ls->stage[size_t(stage)];
        const double barStart = double(bar) * bpb, inLoop = std::fmod(barStart, snap.loopLengthBeats);
        auto it = std::lower_bound(snap.notes.begin(), snap.notes.end(), inLoop,
                                   [](const keimling::PlayNote& x, double v) { return x.startBeat < v; });
        for (; it != snap.notes.end() && it->startBeat < inLoop + bpb; ++it) {
            const double at = barStart + it->startBeat - inLoop;
            if (at < from || at >= to) continue;
            out.push_back({int(it->part), it->pitch, at - from, std::min(it->lengthBeats, to - at), it->velocity});
        }
        for (size_t b = 0; b < size_t(kAst); ++b)
            for (const auto& x : ls->astNotes[size_t(stage)][b].notes) {
                if (x.startBeat < inLoop || x.startBeat >= inLoop + bpb) continue;
                const double at = barStart + x.startBeat - inLoop;
                if (at >= from && at < to) out.push_back({kAstPart + int(b), x.pitch, at - from, std::min(x.lengthBeats, to - at), x.velocity});
            }
    }
    return out;
}

uint64_t KeimlingProcessor::noteFingerprint() const {
    const double len = naturalBeats();
    uint64_t h = 1469598103934665603ull;
    auto add = [&h](int64_t x) { h = (h ^ uint64_t(x)) * 1099511628211ull; };
    add(std::llround(len));
    for (const auto& x : trackNotes(len)) {
        add(x.part * 1000 + x.pitch);
        add(std::llround(x.start * 960.0));
        add(std::llround(x.length * 960.0));
        add(x.velocity);
    }
    return h;
}

// [ANNAHME] mutationRate = chance per loop that one random harmony gene drifts
// by up to +-0.12. It changes the seed itself (saving keeps the grown genome).
void KeimlingProcessor::mutateOnLoop(int loops) {
    bool any = false;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        auto& s = bank_.active();
        const float rate = s.stage(keimling::Stage(playStage_.load())).mutationRate;
        for (int i = 0; i < loops; ++i) {
            if (rng_.nextFloat() >= rate) continue;
            const auto g = size_t(rng_.nextInt(keimling::kNumGenes));
            if (g == keimling::gene::Key || g == keimling::gene::Scale) continue;  // a piece stays in its key
            s.genome[g] = juce::jlimit(0.0f, 1.0f, s.genome[g] + (rng_.nextFloat() * 2.0f - 1.0f) * 0.12f);
            any = true;
        }
    }
    if (any) {  // nothing the user has to answer for
        const bool asks = chordMark(soundSlot_) != settled_[size_t(soundSlot_)];
        pushHarmony();
        rebuildSlot(soundSlot_);
        ++harmonyVersion_;
        if (!asks) settle(soundSlot_);
    }
}

int KeimlingProcessor::activeSlot() const { return juce::jlimit(0, kNumSeedSlots - 1, int(pSlot->load()) - 1); }

void KeimlingProcessor::setActiveSlot(int slot) {
    setParam("slot", float(juce::jlimit(0, kNumSeedSlots - 1, slot) + 1));
    timerCallback();  // switch now, not on the next tick
}

// The audio thread already plays the new slot (from its LiveSlot). Here the old
// slot keeps its sound and the parameters move over to the new one.
void KeimlingProcessor::switchSlot(int slot) {
    pullSoundGenes();
    const int old = soundSlot_;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        storeSoundInSlot(old);
    }
    rebuildSlot(old);
    boundSlot_.store(-1);
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        bank_.setActiveSlot(slot);
        loadSoundFromSlot(slot);
    }
    soundReplaced();
    pushHarmony();
    markHarmonyDirty();
}

void KeimlingProcessor::soundReplaced() {
    history.clear();
    branches = makeBranches(seed.branchSeed);
    setSelection(-1, 0);
    changed();
    boundSlot_.store(soundSlot_);
}

void KeimlingProcessor::storeSoundInSlot(int slot) {
    bank_.seed(slot).soundJson = juce::JSON::toString(seedToVar(seed), true).toStdString();
}

void KeimlingProcessor::loadSoundFromSlot(int slot) {
    Seed s;
    const auto& txt = bank_.seed(slot).soundJson;
    if (txt.empty() || !seedFromVar(juce::JSON::parse(juce::String::fromUTF8(txt.c_str())), s)) s = makeInitSeed();
    seed = s;
    storedSong_ = songPart();
    soundSlot_ = slot;
    dirty = false;
}

void KeimlingProcessor::changed() {
    {
        const juce::SpinLock::ScopedLockType lock(sharedLock);
        shared.locks = seed.locks;
        shared.br = branches;
    }
    ++sharedVersion;
    if (auto part = songPart(); part != storedSong_) {   // other snippets or notes: the slot is built again
        storedSong_ = std::move(part);
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            storeSoundInSlot(soundSlot_);
        }
        edited();
        harmonyDirty_.store(true);
    }
    pushSoundGenes();
    ++version;
}

// ---------------------------------------------------------------------------
// Genes <-> host parameters. `last` is the value both sides agreed on.
// ---------------------------------------------------------------------------
void KeimlingProcessor::setParam(const juce::String& id, float value) {
    auto* p = params.getParameter(id);
    p->setValueNotifyingHost(p->convertTo0to1(value));
}

void KeimlingProcessor::pushSoundGenes() {
    for (size_t i = 0; i < size_t(NG); ++i) {
        auto& b = geneP_[i];
        if (b.raw->load() != seed.genes[i]) b.p->setValueNotifyingHost(seed.genes[i]);
        b.last = b.raw->load();
    }
}

bool KeimlingProcessor::pullSoundGenes() {
    bool any = false;
    for (size_t i = 0; i < size_t(NG); ++i) {
        auto& b = geneP_[i];
        const float v = b.raw->load();
        if (v == b.last) continue;
        b.last = v;
        seed.genes[i] = v;
        any = true;
    }
    return any;
}

void KeimlingProcessor::pushHarmony() {
    keimling::Genome g;
    int phase;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        const auto& s = bank_.active();
        g = s.genome;
        phase = s.autoAdvance ? 0 : 1 + int(s.currentStage);
        // Agreed first: a pull in between must not write the old values back.
        for (size_t i = 0; i < harmP_.size(); ++i) harmP_[i].last = harmP_[i].raw->load();
        phaseP_.last = phaseP_.raw->load();
    }
    for (size_t i = 0; i < harmP_.size(); ++i) {
        auto& b = harmP_[i];
        if (b.raw->load() != g[i]) b.p->setValueNotifyingHost(g[i]);
        b.last = b.raw->load();
    }
    if (int(phaseP_.raw->load()) != phase) phaseP_.p->setValueNotifyingHost(phaseP_.p->convertTo0to1(float(phase)));
    phaseP_.last = phaseP_.raw->load();
}

bool KeimlingProcessor::pullHarmony() {
    std::lock_guard<std::mutex> lock(bankMutex_);
    if (boundSlot_.load() != bank_.activeSlot()) return false;
    auto& s = bank_.active();
    bool any = false;
    for (size_t i = 0; i < harmP_.size(); ++i) {
        auto& b = harmP_[i];
        const float v = b.raw->load();
        if (v == b.last) continue;
        b.last = v;
        s.genome[i] = v;
        any = true;
    }
    if (const float v = phaseP_.raw->load(); v != phaseP_.last) {
        phaseP_.last = v;
        s.autoAdvance = int(v) == 0;
        if (int(v) > 0) s.currentStage = keimling::Stage(int(v) - 1);
        any = true;
    }
    return any;
}

void KeimlingProcessor::gesture(juce::RangedAudioParameter* p, bool begin) {
    const auto it = std::find_if(openGestures_.begin(), openGestures_.end(), [p](const auto& g) { return g.first == p; });
    const auto t = juce::Time::getMillisecondCounter();
    if (begin) {
        if (it != openGestures_.end()) { it->second = t; return; }
        p->beginChangeGesture();
        openGestures_.push_back({p, t});
    } else if (it != openGestures_.end()) {
        p->endChangeGesture();
        openGestures_.erase(it);
    }
}

// ===========================================================================
// DAW project state: all 8 slots (each with its sound), macros, parameters.
// ===========================================================================
void KeimlingProcessor::getStateInformation(juce::MemoryBlock& dest) {
    if (juce::MessageManager::existsAndIsCurrentThread()) {
        if (const int slot = activeSlot(); slot != soundSlot_) switchSlot(slot);
        pullSoundGenes();
    }
    if (pullHarmony()) markHarmonyDirty();
    auto* o = new juce::DynamicObject();
    const juce::var root(o);
    o->setProperty("format", "keimling-plugin-state");
    o->setProperty("version", 3);
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        storeSoundInSlot(soundSlot_);
        o->setProperty("bank", juce::String::fromUTF8(bank_.getState().c_str()));
    }
    o->setProperty("dirty", dirty);
    o->setProperty("histCap", history.capacity());
    juce::Array<juce::var> macros;
    for (size_t m = 0; m < size_t(numMacros); ++m) {
        auto* x = new juce::DynamicObject();
        auto* t = new juce::DynamicObject();
        x->setProperty("name", macroNames_[m]);
        x->setProperty("genes", juce::var(t));
        for (const auto& mt : shared.macros[m])
            if (mt.gene >= 0) t->setProperty(geneDefs()[size_t(mt.gene)].key, mt.depth);
        macros.add(juce::var(x));
    }
    o->setProperty("macros", macros);
    if (auto xml = params.copyState().createXml()) o->setProperty("params", xml->toString());
    juce::MemoryOutputStream out(dest, false);
    out.writeString(juce::JSON::toString(root, true));
}

void KeimlingProcessor::setStateInformation(const void* data, int size) {
    juce::MemoryInputStream in(data, size_t(size), false);
    auto v = juce::JSON::parse(in.readString());
    if (!v.isObject()) return;
    ++editCount_;  // an answer for the old state does not fit any more

    boundSlot_.store(-1);  // genes come from the slots until everything is loaded
    if (auto xml = juce::parseXML(v["params"].toString()); xml && xml->hasTagName(params.state.getType()))
        params.replaceState(juce::ValueTree::fromXml(*xml));
    const int branch = selBranch();
    const float growth = selGrowth();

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
    for (auto& h : hHistory_) h = {};
    resetMacros();
    if (auto* arr = v["macros"].getArray()) {
        const juce::SpinLock::ScopedLockType lock(sharedLock);
        for (int m = 0; m < std::min(numMacros, arr->size()); ++m) {
            const auto& x = arr->getReference(m);
            macroNames_[size_t(m)] = x["name"].toString().substring(0, 24);
            shared.macros[size_t(m)] = {};
            size_t k = 0;
            for (int g = 0; g < NG && k < size_t(kMacroTargets); ++g)
                if (const auto d = x["genes"][geneDefs()[size_t(g)].key]; !d.isVoid())
                    shared.macros[size_t(m)][k++] = {g, juce::jlimit(-1.0f, 1.0f, float(double(d)))};
        }
    }
    history.setCapacity(int(v["histCap"]));
    soundReplaced();
    dirty = bool(v["dirty"]);
    if (!v["bank"].isString() && !v["branch"].isVoid()) setSelection(int(v["branch"]), float(double(v["growth"])));
    else setSelection(branch, growth);
    pushHarmony();
    for (int i = 0; i < kNumSeedSlots; ++i) { rebuildSlot(i); settle(i); }
    harmonyDirty_.store(false);
    ++harmonyVersion_;
}

// createEditor steht in PluginEditor.cpp (in Tests ohne Oberfläche dort).
