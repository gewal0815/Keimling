// Keimling processor: the chord engine plays the 63-gene synth.
//
// A slot ("Keimling") = harmony seed (24 genes, 3 stages, keimling::Seed) plus
// its sound (63 genes, km::Seed, stored inside the harmony seed as "sound").
//
// Threads:
// - Message thread owns the slot bank and the sound seed. Edits lock bankMutex_
//   and mark things dirty; a 30 Hz timer rebuilds the PlaySnapshot and hands
//   the sound genome to the audio thread.
// - Audio thread reads the snapshot atomically, plays it with the Sequencer
//   into three synths (bass, pad, arp), adds live notes (MIDI in, on-screen
//   keyboard) to the pad synth, and writes the generated notes to MIDI out.
//   It never locks a mutex or allocates.
#pragma once

#include "SoundSeed.h"
#include "Synth.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <keimling/Sequencer.h>
#include <keimling/seed/SeedBank.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class KeimlingProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    KeimlingProcessor();
    ~KeimlingProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Keimling"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // ---- UI commands (message thread) ----
    juce::var command(const juce::String& name, const juce::var& args);
    juce::var stateVar() const;          // sound seed
    juce::var harmonyVar() const;        // active slot, stages, chords
    juce::var positionVar() const;       // small, sent ~20x per second
    juce::var branchesVar() const;
    juce::var defsVar() const;
    int stateVersion() const { return version.load(); }
    int harmonyVersion() const { return harmonyVersion_.load(); }

    juce::AudioProcessorValueTreeState params;

private:
    // Sound seed (their part)
    void changed();
    void pushHistory() { history.push(seed); }
    int selBranch() const;
    float selGrowth() const;
    void setSelection(int branch, float t);
    juce::var soundCommand(const juce::String& name, const juce::var& a, bool& handled);

    // Harmony / slots
    juce::var harmonyCommand(const juce::String& name, const juce::var& a, bool& handled);
    void timerCallback() override;
    void markHarmonyDirty() { harmonyDirty_.store(true); ++harmonyVersion_; }
    void rebuildSnapshot();
    void advanceStageClock(int bars);
    void mutateOnLoop(int loops);
    int activeSlot() const;
    void setActiveSlot(int slot);
    void storeSoundInSlot(int slot);     // km seed -> slot (bankMutex_ held)
    void loadSoundFromSlot(int slot);    // slot -> km seed (bankMutex_ held)

    km::Seed seed = km::makeInitSeed();
    km::Branches branches = km::makeBranches(seed.branchSeed);
    km::History history;
    km::SeedLibrary library{km::SeedLibrary::defaultFolder()};
    bool dirty = false;
    std::atomic<int> version{1};

    struct Shared {
        km::Genome genes;
        std::array<bool, km::NG> locks;
        km::Branches br;
    };
    juce::SpinLock sharedLock;
    Shared shared;
    std::atomic<int> sharedVersion{1};

    // Slots
    mutable std::mutex bankMutex_;
    keimling::SeedBank bank_;
    juce::Random rng_;
    int soundSlot_ = 0;  // slot whose sound is in `seed`

    std::shared_ptr<const keimling::PlaySnapshot> live_;
    std::vector<std::shared_ptr<const keimling::PlaySnapshot>> retired_;
    std::atomic<bool> harmonyDirty_{true};
    std::atomic<int> harmonyVersion_{1};

    // Audio thread
    Shared audioCopy;
    int audioSeen = 0, lastB = -99;
    float lastT = -1;
    const keimling::PlaySnapshot* lastSnap_ = nullptr;
    static constexpr int kLayers = 3;
    km::Synth synths_[kLayers];
    juce::AudioBuffer<float> layerBuf_;
    juce::MidiMessageCollector uiNotes;
    juce::MidiBuffer generated_, live_in_;
    keimling::Sequencer sequencer_;
    double sampleRate_ = 44100.0;
    double internalBeat_ = 0.0;
    bool wasPlaying_ = false;
    int64_t lastBar_ = -1, lastLoop_ = -1;

    std::atomic<int> pendingBars_{0}, pendingLoops_{0};
    std::atomic<double> loopBeat_{0.0};
    std::atomic<bool> running_{false};

    std::atomic<float>* pBranch = nullptr;
    std::atomic<float>* pGrowth = nullptr;
    std::atomic<float>* pPlay = nullptr;
    std::atomic<float>* pTempo = nullptr;
    std::atomic<float>* pSlot = nullptr;
    std::atomic<float>* pLevel[kLayers] = {};
    int lastSlotParam_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeimlingProcessor)
};
