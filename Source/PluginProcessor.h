#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "Seed.h"
#include "Synth.h"

class KeimlingProcessor : public juce::AudioProcessor
{
public:
    KeimlingProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Keimling"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- Befehle der Oberfläche (Message-Thread) ----
    juce::var command (const juce::String& name, const juce::var& args);
    juce::var stateVar() const;
    juce::var branchesVar() const;
    juce::var defsVar() const;
    int stateVersion() const { return version.load(); }

    juce::AudioProcessorValueTreeState params;

private:
    void changed();                 // Erbgut an den Audio-Thread geben, Oberfläche benachrichtigen
    void pushHistory() { history.push (seed); }
    int selBranch() const;          // -1 = Samen
    float selGrowth() const;
    void setSelection (int branch, float t);

    km::Seed seed = km::makeInitSeed();
    km::Branches branches = km::makeBranches (seed.branchSeed);
    km::History history;
    km::SeedLibrary library { km::SeedLibrary::defaultFolder() };
    bool dirty = false;
    std::atomic<int> version { 1 };

    // an den Audio-Thread übergebenes Erbgut
    struct Shared { km::Genome genes; std::array<bool, km::NG> locks; km::Branches br; };
    juce::SpinLock sharedLock;
    Shared shared;
    std::atomic<int> sharedVersion { 1 };

    // Audio-Thread
    Shared audioCopy;
    int audioSeen = 0, lastB = -99;
    float lastT = -1;
    km::Synth synth;
    juce::MidiMessageCollector uiNotes;
    std::atomic<float>* pBranch = nullptr;
    std::atomic<float>* pGrowth = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeimlingProcessor)
};
