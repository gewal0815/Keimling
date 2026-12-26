#pragma once
#include "Engine.h"
#include "Host.h"
#include "Project.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <map>
#include <set>

class KeimlingProcessor;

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
    juce::AudioProcessor* instrumentOf (const juce::String& trackId) { auto* r = rtFor (trackId); return r ? r->proc() : nullptr; }
    bool applyProjectVar (const juce::var&);
    juce::var projectVar();
    std::function<void (juce::AudioProcessor*)> onSubRemoved;   // vor dem Löschen eines eingebetteten Instruments
    juce::File lastExportFile() const { return exportFile; }

    juce::AudioProcessorValueTreeState params;

    // ---- Leistung ----
    struct Perf { std::atomic<float> load { 0 }; };   // 1.0 = ganzer Block verbraucht
    Perf perf;
    int pluginLatency() const;                                       // Samples: langsamste Spur + Master
    std::function<juce::var()> audioStatus;                          // nur Standalone: Gerät, Puffer, Latenz
    std::function<void()> showAudioSettings;
    std::function<int()> inputDelay;                                 // Samples Ein- + Ausgang: um so viel kommt eine Aufnahme zu spät
    st::AudioPool& audioPool() { return pool; }

private:
    void timerCallback() override;
    void sync();                         // Modell -> Laufzeit
    void edit() { pushUndo(); }
    void changed() { sync(); ++ver; }
    void pushUndo();
    void captureStates();
    void captureTrack (size_t i);
    void remapFx (const juce::String& target, const std::function<int (int)>& newSlot);
    void dropTargets (const juce::String& prefix);
    juce::var clipOps (const juce::var& a);
    bool writingAuto() const { return (autoWrite || eng.recording.load()) && (eng.playing.load() || eng.hostDriving.load()); }
    st::Track* track (const juce::var& id);
    int trackIndex (const juce::String& id) const;
    st::Clip* clip (st::Track&, const juce::var& id);
    std::vector<st::FxSlot>* fxList (const juce::String& target);
    st::TrackRT* rtFor (const juce::String& id);
    bool slotFor (const juce::String& kind, const juce::String& pluginId, st::FxSlot&);
    juce::AudioPluginInstance* fxPlugin (const juce::String& target, int slot);
    bool applyTarget (const juce::String& addr, float v, bool fromAuto = false);
    void recordAuto (const juce::String& addr, float v);
    void playAutomation();
    void readTaps();
    juce::AudioProcessor* paramOwner (const juce::var& a);
    void finishExport();
    // Einfrieren (Freeze.cpp)
    struct FreezeJob;
    bool canFreezeHere() const { return wrapperType == wrapperType_Undefined || wrapperType == wrapperType_Standalone; }      // in einer DAW gilt deren Tempo, die Datei passte nicht dazu
    bool freezable (const st::Track&) const;
    bool frozenOrBusy (const juce::String& id) const;
    bool freeze (const juce::String& id, bool on);
    void startFreeze (const juce::String& id);
    void freezeStep();
    void cancelFreeze();
    double freezeProgress() const;
    juce::String freezeId() const;       // die Spur, die gerade gerechnet wird, sonst die nächste
    bool blockedByFreeze (const juce::String& name, const juce::var& a) const;
    void rebuildCcMap();
    void finishRecording();
    KeimlingProcessor* keimling (const juce::String& trackId);
    void fillKeimling (st::Track&, KeimlingProcessor&);
    static constexpr double maxKeimBeats = 1024;  // so lang wird ein Clip höchstens von selbst
    void fitKeimClip (const juce::String& id);
    void locateKeimling (const juce::String& id, double beat);
    juce::String aroundKeimling (const juce::String& id);
    bool joinKeimling (const juce::String& id, KeimlingProcessor&, bool fresh, const std::vector<std::unique_ptr<st::TrackRT>>* list = nullptr);
    void chordsEdited (const juce::String& trackId, bool everything = false);     // everything: auch von Hand bearbeitete Takte
    void markHand (st::Track&, st::Clip&);
    void captureKeimling (st::Track&, KeimlingProcessor&);
    void watchKeimlinge();
    void showInKeimlinge();
    juce::var trackChords (const juce::var& a);
    void startRecorders();
    void stopRecorders();
    void importAudio (const juce::File&, const juce::String& title, bool deleteAfter, const juce::String& trackId, double start);
    bool importMidi (juce::InputStream&, const juce::String& title, const juce::String& trackId, double start);     // MidiFiles.cpp
    bool exportMidi (const juce::File&, const juce::String& trackId);
    void generateChords (const juce::var& a);
    void addDemoContent();
    juce::File projectDir() const;
    juce::var meta();

    st::Project proj = st::makeDefaultProject();
    std::vector<std::unique_ptr<st::TrackRT>> rts;
    st::Engine eng;
    st::AudioPool pool { eng };
    std::vector<std::shared_ptr<st::Recorder>> recorders;            // laufende Audio-Aufnahmen
    bool recClosing = false; uint64_t recStamp = 0;
    std::map<juce::String, std::unique_ptr<juce::TemporaryFile>> uploads;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::MidiMessageCollector uiMidi;
    st::PluginHost host;
    std::atomic<int> ver { 1 };
    int loads = 0;                                 // zählt geladene Projekte: an Project::load erkennt die Oberfläche, wann sie dessen Ansicht übernimmt
    std::vector<st::Project> undoStack, redoStack;
    // Ausgetauschte Laufzeitobjekte: erst freigeben, wenn der Audio-Thread sie sicher nicht mehr benutzt
    struct Trash
    {
        std::vector<std::unique_ptr<st::FxRT>> fx;
        std::vector<std::unique_ptr<st::TrackRT>> tracks;
        st::Engine::Retired old;
    };
    std::vector<Trash> trashList;
    void emptyTrash();
    juce::CriticalSection prepareLock;       // sync() gegen prepareToPlay(); nie im Audio-Thread
    juce::String learnTarget;
    std::map<juce::String, float> ccLast, changedVals;
    std::vector<juce::String> targetTable;
    std::map<std::string, size_t> clipSigs;
    struct RecNote { double on = 0, off = -1; int pitch = 60; float vel = 0.8f; };
    struct RecCtl { double beat = 0; int num = 0; float val = 0; };
    struct RecTrack { std::vector<RecNote> notes; std::vector<RecCtl> ctl; };
    std::map<std::string, RecTrack> recBuf;
    std::map<juce::String, double> autoTouch;      // Ziel -> letzte aufgenommene Position
    std::map<juce::String, float> autoApplied;
    std::unique_ptr<juce::AudioFormatWriter> exportWriter;
    juce::File exportFile;
    int exportWait = 0;                            // noch nicht gestartet: Audio-Dateien laden
    std::map<juce::String, double> keimLen;        // Länge eines Durchgangs, als zuletzt Noten geschrieben wurden
    std::map<juce::String, size_t> keimNotes;     // Prüfsumme der zuletzt geschriebenen Noten
    struct KeimSeen { int sound = -1, harmony = -1; juce::uint32 since = 0; };
    std::map<juce::String, KeimSeen> keimSeen;    // zuletzt gemerkter Stand je Keimling (watchKeimlinge)
    std::map<juce::String, std::pair<KeimlingProcessor*, size_t>> keimShown;     // welche Noten das Fenster schon kennt
    int keimShownVer = -1, keimRevs = 0;
    juce::String editTag; juce::uint32 editTime = 0;
    std::shared_ptr<FreezeJob> freezing;
    std::vector<juce::String> freezeQueue;
    bool exporting = false, exportLoopWas = true;
    double exportFrom = 0, exportTo = 0;
    std::set<juce::String> heldParams;            // gerade in einer Plugin-Ansicht angefasst
    bool recWasActive = false, autoWrite = false, autoWasWriting = false;
    juce::String pendingState;
    juce::String lastError;
    std::array<float, st::numMacros> macroLast {};
    std::array<std::atomic<float>*, st::numMacros> macroParams {};
    double lastSr = 44100; int lastBlock = 512; bool prepared = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioProcessor)
};
