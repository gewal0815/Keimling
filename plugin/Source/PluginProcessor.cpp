#include "PluginProcessor.h"

#include "PluginEditor.h"

#include <cmath>

using namespace keimling;

namespace {
constexpr int kNumVoices = 32;
}

juce::AudioProcessorValueTreeState::ParameterLayout KeimlingProcessor::createLayout() {
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"gain", 1}, juce::String::fromUTF8("Lautstärke"),
                                                NormalisableRange<float>(-48.0f, 6.0f, 0.1f), 0.0f,
                                                AudioParameterFloatAttributes().withLabel("dB")));
    // Plays without the DAW transport (always needed in the standalone app).
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"play", 1}, "Eigener Takt", false));
    // Tempo for the own clock when the host gives none.
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"tempo", 1}, "Tempo",
                                                NormalisableRange<float>(40.0f, 240.0f, 0.1f), 120.0f,
                                                AudioParameterFloatAttributes().withLabel("BPM")));
    l.add(std::make_unique<AudioParameterInt>(ParameterID{"slot", 1}, "Slot", 1, kNumSeedSlots, 1));
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"synth", 1}, "Interner Klang", true));
    return l;
}

KeimlingProcessor::KeimlingProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      params(*this, nullptr, "KeimlingParams", createLayout()) {
    gainParam_ = params.getRawParameterValue("gain");
    playParam_ = params.getRawParameterValue("play");
    tempoParam_ = params.getRawParameterValue("tempo");
    slotParam_ = params.getRawParameterValue("slot");
    synthParam_ = params.getRawParameterValue("synth");

    for (int i = 0; i < kNumVoices; ++i) synth_.addVoice(new KeimlingVoice(voiceParams_));
    synth_.addSound(new KeimlingSound());

    // Every new instance starts with base values in all slots (SeedBank ctor);
    // give each slot its own arrangement seed so they do not all sound the same.
    for (int i = 0; i < kNumSeedSlots; ++i) bank_.seed(i).randomSeed = uint64_t(i + 1) * uint64_t{0x9E3779B97F4A7C15};

    rebuildSnapshot();
    startTimerHz(30);
}

KeimlingProcessor::~KeimlingProcessor() { stopTimer(); }

bool KeimlingProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    return layouts.getMainInputChannelSet().isDisabled();
}

void KeimlingProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    sampleRate_ = sampleRate;
    synth_.setCurrentPlaybackSampleRate(sampleRate);
    generated_.ensureSize(size_t(std::max(256, samplesPerBlock)) * 8);
    wasPlaying_ = false;
    lastBar_ = lastLoop_ = -1;
}

void KeimlingProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();
    midi.clear();  // [ANNAHME] incoming MIDI is ignored for now
    generated_.clear();

    const auto snap = std::atomic_load(&live_);
    if (!snap || n <= 0) return;

    voiceParams_.attackMs.store(snap->attackMs);
    voiceParams_.releaseMs.store(snap->releaseMs);
    voiceParams_.brightness.store(snap->brightness);

    // Clock: follow the DAW when it plays, otherwise the own clock if switched on.
    bool hostPlaying = false;
    double hostBeat = 0.0;
    double bpm = double(tempoParam_->load());
    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            if (auto b = pos->getBpm(); b && *b > 1.0) bpm = *b;
            if (pos->getIsPlaying()) {
                if (auto ppq = pos->getPpqPosition()) {
                    hostPlaying = true;
                    hostBeat = *ppq;
                }
            }
        }
    }
    const bool run = hostPlaying || playParam_->load() > 0.5f;
    const double beatsPerSample = bpm / 60.0 / sampleRate_;

    auto emit = [&](double start) {
        return [this, start, beatsPerSample, n](const Sequencer::Event& e) {
            const int pos = juce::jlimit(0, n - 1, int((e.beat - start) / beatsPerSample));
            const int ch = midiChannelFor(e.part);
            if (e.on)
                generated_.addEvent(juce::MidiMessage::noteOn(ch, e.pitch, juce::uint8(e.velocity)), pos);
            else
                generated_.addEvent(juce::MidiMessage::noteOff(ch, e.pitch), pos);
        };
    };

    if (!run) {
        if (wasPlaying_) sequencer_.allNotesOff(0.0, emit(0.0));
        wasPlaying_ = false;
        lastBar_ = lastLoop_ = -1;
        running_.store(false);
    } else {
        if (!hostPlaying && !wasPlaying_) internalBeat_ = 0.0;
        const double start = hostPlaying ? hostBeat : internalBeat_;
        const double end = start + n * beatsPerSample;
        sequencer_.process(start, end, *snap, emit(start));
        if (!hostPlaying) internalBeat_ = end;
        wasPlaying_ = true;
        running_.store(true);

        // Count finished bars (stage clock) and loops (mutation) for the message thread.
        const auto bar = int64_t(std::floor(end / double(snap->beatsPerBar)));
        if (lastBar_ >= 0 && bar > lastBar_ && bar - lastBar_ <= 4) pendingBars_ += int(bar - lastBar_);
        lastBar_ = bar;
        const auto loop = int64_t(std::floor(end / snap->loopLengthBeats));
        if (lastLoop_ >= 0 && loop > lastLoop_ && loop - lastLoop_ <= 4) pendingLoops_ += int(loop - lastLoop_);
        lastLoop_ = loop;
        const double lb = std::fmod(std::max(0.0, end), snap->loopLengthBeats);
        loopBeat_.store(lb);
    }

    if (synthParam_->load() > 0.5f) synth_.renderNextBlock(buffer, generated_, 0, n);
    else synth_.allNotesOff(0, false);

    const float gain = juce::Decibels::decibelsToGain(gainParam_->load(), -48.0f);
    for (int c = 0; c < buffer.getNumChannels(); ++c) {
        float* d = buffer.getWritePointer(c);
        for (int i = 0; i < n; ++i) d[i] = std::tanh(d[i] * gain);  // gentle safety clip
    }
    midi.swapWith(generated_);
}

// ---------------------------------------------------------------------------
// Message thread
// ---------------------------------------------------------------------------
void KeimlingProcessor::timerCallback() {
    if (int bars = pendingBars_.exchange(0); bars > 0) advanceStageClock(bars);
    if (int loops = pendingLoops_.exchange(0); loops > 0) mutateOnLoop(loops);

    const int slot = juce::jlimit(0, kNumSeedSlots - 1, int(slotParam_->load()) - 1);
    if (slot != lastSlotParam_) {
        lastSlotParam_ = slot;
        {
            std::lock_guard<std::mutex> lock(bankMutex_);
            bank_.setActiveSlot(slot);
        }
        markDirty();
    }

    if (dirty_.exchange(false)) rebuildSnapshot();

    retired_.erase(std::remove_if(retired_.begin(), retired_.end(), [](const auto& p) { return p.use_count() <= 1; }),
                   retired_.end());
}

void KeimlingProcessor::rebuildSnapshot() {
    Seed seed;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        seed = bank_.active();
    }
    publish(std::make_shared<const PlaySnapshot>(buildSnapshot(seed)));
}

void KeimlingProcessor::publish(std::shared_ptr<const PlaySnapshot> s) {
    auto old = std::atomic_exchange(&live_, std::move(s));
    if (old) retired_.push_back(std::move(old));
}

std::shared_ptr<const PlaySnapshot> KeimlingProcessor::currentSnapshot() const { return std::atomic_load(&live_); }

void KeimlingProcessor::advanceStageClock(int bars) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        const int slot = bank_.activeSlot();
        for (int i = 0; i < bars; ++i) changed |= bank_.clock(slot).onBarEnd(bank_.seed(slot));
    }
    ++bankVersion_;  // bar counter in the display
    if (changed) markDirty();
}

// [ANNAHME] mutationRate = chance per loop that one random gene drifts by up to
// +-0.12. The drift changes the seed itself (saving keeps the grown genome).
void KeimlingProcessor::mutateOnLoop(int loops) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        Seed& s = bank_.active();
        const float rate = s.stage(s.currentStage).mutationRate;
        for (int i = 0; i < loops; ++i) {
            if (rng_.nextFloat() >= rate) continue;
            const auto g = size_t(rng_.nextInt(kNumGenes));
            s.genome[g] = juce::jlimit(0.0f, 1.0f, s.genome[g] + (rng_.nextFloat() * 2.0f - 1.0f) * 0.12f);
            changed = true;
        }
    }
    if (changed) markDirty();
}

int KeimlingProcessor::activeSlot() const { return juce::jlimit(0, kNumSeedSlots - 1, int(slotParam_->load()) - 1); }

void KeimlingProcessor::setActiveSlot(int slot) {
    if (auto* p = params.getParameter("slot"))
        p->setValueNotifyingHost(p->convertTo0to1(float(juce::jlimit(0, kNumSeedSlots - 1, slot) + 1)));
}

Seed KeimlingProcessor::seedCopy(int slot) const {
    std::lock_guard<std::mutex> lock(bankMutex_);
    return bank_.seed(slot);
}

int KeimlingProcessor::barInStage(int slot) const {
    std::lock_guard<std::mutex> lock(bankMutex_);
    return const_cast<SeedBank&>(bank_).clock(slot).barInStage;
}

void KeimlingProcessor::editSeed(int slot, const std::function<void(Seed&)>& fn, bool resetStageClock) {
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        Seed& s = bank_.seed(slot);
        fn(s);
        sanitise(s);
        if (resetStageClock) bank_.clock(slot).barInStage = 0;
    }
    markDirty();
}

bool KeimlingProcessor::saveSlot(int slot, juce::String& message) {
    std::string err;
    bool ok;
    std::string uuid;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        ok = bank_.saveSlot(slot, &err);
        uuid = bank_.seed(slot).uuid;
    }
    message = ok ? "Gespeichert: " + juce::String(uuid) : "Speichern fehlgeschlagen: " + juce::String(err);
    markDirty();
    return ok;
}

bool KeimlingProcessor::loadIntoSlot(int slot, const std::string& uuid, juce::String& message) {
    std::string err;
    bool ok;
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        ok = bank_.loadIntoSlot(slot, uuid, &err);
    }
    message = ok ? "Geladen: " + juce::String(uuid) : "Laden fehlgeschlagen: " + juce::String(err);
    if (ok) markDirty();
    return ok;
}

void KeimlingProcessor::resetSlotToBase(int slot) {
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        bank_.resetSlotToBase(slot);
        bank_.seed(slot).randomSeed = uint64_t(slot + 1) * uint64_t{0x9E3779B97F4A7C15};
    }
    markDirty();
}

void KeimlingProcessor::duplicateSlot(int slot) {
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        bank_.duplicateAsNew(slot);
    }
    markDirty();
}

std::vector<SeedInfo> KeimlingProcessor::listStoredSeeds() const {
    std::lock_guard<std::mutex> lock(bankMutex_);
    return const_cast<SeedBank&>(bank_).store().list();
}

juce::String KeimlingProcessor::seedFolder() const {
    std::lock_guard<std::mutex> lock(bankMutex_);
    return juce::String(const_cast<SeedBank&>(bank_).store().directory().u8string());
}

// ---------------------------------------------------------------------------
// DAW project state: parameters + all 8 slots (restored instead of base values).
// ---------------------------------------------------------------------------
void KeimlingProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = params.copyState();
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        state.setProperty("bank", juce::String(bank_.getState()), nullptr);
    }
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, destData);
}

void KeimlingProcessor::setStateInformation(const void* data, int sizeInBytes) {
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml || !xml->hasTagName(params.state.getType())) return;
    auto state = juce::ValueTree::fromXml(*xml);
    const std::string bankJson = state.getProperty("bank").toString().toStdString();
    state.removeProperty("bank", nullptr);
    params.replaceState(state);
    {
        std::lock_guard<std::mutex> lock(bankMutex_);
        bank_.setState(bankJson);
        bank_.setActiveSlot(activeSlot());
    }
    lastSlotParam_ = activeSlot();
    markDirty();
}

juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return new KeimlingEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KeimlingProcessor(); }
