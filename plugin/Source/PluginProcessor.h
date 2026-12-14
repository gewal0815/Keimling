// Keimling audio processor.
//
// Threads:
// - Message thread owns the SeedBank (8 slots). Every edit goes through
//   editSeed()/editBank(), which lock bankMutex_ and mark the arrangement dirty.
//   A 30 Hz timer rebuilds the PlaySnapshot and publishes it atomically.
// - Audio thread only reads the published snapshot, plays it with the
//   Sequencer, sends the notes to the MIDI output and the built-in synth, and
//   counts finished bars/loops in atomics. It never locks or allocates.
#pragma once

#include "SynthVoice.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <keimling/Sequencer.h>
#include <keimling/seed/SeedBank.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

class KeimlingProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    KeimlingProcessor();
    ~KeimlingProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ---- Used by the editor (message thread) ----
    juce::AudioProcessorValueTreeState params;

    // Active slot (also an automatable parameter).
    int activeSlot() const;
    void setActiveSlot(int slot);

    keimling::Seed seedCopy(int slot) const;
    keimling::Seed activeSeedCopy() const { return seedCopy(activeSlot()); }
    int barInStage(int slot) const;
    // Changes a seed; the arrangement is rebuilt shortly after.
    void editSeed(int slot, const std::function<void(keimling::Seed&)>& fn, bool resetStageClock = false);
    void editActiveSeed(const std::function<void(keimling::Seed&)>& fn, bool resetStageClock = false) {
        editSeed(activeSlot(), fn, resetStageClock);
    }
    // Slot actions that use the seed store.
    bool saveSlot(int slot, juce::String& message);
    bool loadIntoSlot(int slot, const std::string& uuid, juce::String& message);
    void resetSlotToBase(int slot);
    void duplicateSlot(int slot);
    std::vector<keimling::SeedInfo> listStoredSeeds() const;
    juce::String seedFolder() const;

    // Current playback state for the display.
    std::shared_ptr<const keimling::PlaySnapshot> currentSnapshot() const;
    double loopBeat() const { return loopBeat_.load(); }
    bool isRunning() const { return running_.load(); }
    // Increments whenever the seed bank changes (editor refreshes on change).
    int bankVersion() const { return bankVersion_.load(); }

private:
    void timerCallback() override;
    void markDirty() { dirty_.store(true); ++bankVersion_; }
    void rebuildSnapshot();
    void publish(std::shared_ptr<const keimling::PlaySnapshot> s);
    void advanceStageClock(int bars);
    void mutateOnLoop(int loops);

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    // Seeds (message thread, guarded by bankMutex_).
    mutable std::mutex bankMutex_;
    keimling::SeedBank bank_;
    juce::Random rng_;

    // Published snapshot. Old snapshots are kept until the audio thread has let
    // go of them, so it never frees memory.
    std::shared_ptr<const keimling::PlaySnapshot> live_;
    std::vector<std::shared_ptr<const keimling::PlaySnapshot>> retired_;
    std::atomic<bool> dirty_{true};
    std::atomic<int> bankVersion_{0};

    // Audio thread state.
    keimling::Sequencer sequencer_;
    juce::Synthesiser synth_;
    keimling::VoiceParams voiceParams_;
    double sampleRate_ = 44100.0;
    double internalBeat_ = 0.0;
    bool wasPlaying_ = false;
    int64_t lastBar_ = -1;
    int64_t lastLoop_ = -1;
    juce::MidiBuffer generated_;

    // Audio -> message thread.
    std::atomic<int> pendingBars_{0};
    std::atomic<int> pendingLoops_{0};
    std::atomic<double> loopBeat_{0.0};
    std::atomic<bool> running_{false};

    std::atomic<float>* gainParam_ = nullptr;
    std::atomic<float>* playParam_ = nullptr;
    std::atomic<float>* tempoParam_ = nullptr;
    std::atomic<float>* slotParam_ = nullptr;
    std::atomic<float>* synthParam_ = nullptr;
    int lastSlotParam_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeimlingProcessor)
};
