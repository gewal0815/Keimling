#pragma once
#include "Engine.h"
#include "Host.h"
#include "Project.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <map>

class StudioProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    StudioProcessor();
    ~StudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Keimling Studio"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- Oberfläche (Message-Thread) ----
    juce::var command (const juce::String& name, const juce::var& args);
    juce::var tickVar();                 // klein, ~30x pro Sekunde
    int version() const { return ver.load(); }

    // für Tests
    st::Project& project() { return proj; }
    st::Engine& engine() { return eng; }
    st::PluginHost& pluginHost() { return host; }
    void pumpMessages() { timerCallback(); }
    bool applyProjectVar (const juce::var&);
    juce::var projectVar();

    juce::AudioProcessorValueTreeState params;

private:
    void timerCallback() override;
    void sync();                         // Modell -> Laufzeit
    void edit() { pushUndo(); }
    void changed() { sync(); ++ver; }
    void pushUndo();
    void captureStates();
    st::Track* track (const juce::var& id);
    int trackIndex (const juce::String& id) const;
    st::Clip* clip (st::Track&, const juce::var& id);
    std::vector<st::FxSlot>* fxList (const juce::String& target);
    st::TrackRT* rtFor (const juce::String& id);
    juce::AudioPluginInstance* fxPlugin (const juce::String& target, int slot);
    bool applyTarget (const juce::String& addr, float v);
    void rebuildCcMap();
    void finishRecording();
    void generateChords (const juce::var& a);
    void addDemoContent();
    juce::File projectDir() const;
    juce::var meta();

    st::Project proj = st::makeDefaultProject();
    std::vector<std::unique_ptr<st::TrackRT>> rts;
    st::Engine eng;
    juce::MidiMessageCollector uiMidi;
    st::PluginHost host;
    std::atomic<int> ver { 1 };
    std::vector<juce::String> undoStack, redoStack;
    juce::String learnTarget;
    std::map<juce::String, float> ccLast, changedVals;
    std::vector<juce::String> targetTable;
    std::map<std::string, size_t> clipSigs;
    struct RecNote { double on = 0, off = -1; int pitch = 60; float vel = 0.8f; };
    std::map<std::string, std::vector<RecNote>> recBuf;
    bool recWasActive = false;
    juce::String pendingState;
    juce::String lastError;
    std::array<float, st::numMacros> macroLast {};
    std::array<std::atomic<float>*, st::numMacros> macroParams {};
    double lastSr = 44100; int lastBlock = 512; bool prepared = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioProcessor)
};
