#pragma once
#include "../Synth.h"
#include "AudioClips.h"
#include "Drums.h"
#include "Fx.h"
#include "ParamTap.h"
#include "Project.h"
#include "RtPool.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <bitset>
#include <memory>
#include <vector>

namespace st
{
struct Ev { double beat; uint8_t on, note, vel, ch = 0; };       // on: 0 aus, 1 an, 2 CC, 3 Pitchbend, 4 Aftertouch
struct EventList
{
    // Stand nach jeweils 'step' Ereignissen: ein Sprung weit nach hinten liest so nie die ganze Liste
    struct Mark { std::vector<std::pair<uint16_t, uint8_t>> notes; std::array<int, 130> ctl; int ctlCh; };
    static constexpr size_t step = 512;
    std::vector<Ev> ev;                                 // sortiert; bei gleicher Zeit Note-Off vor Note-On
    std::vector<Mark> marks;                            // marks[i]: vor dem Ereignis (i + 1) * step
};
std::shared_ptr<const EventList> buildEvents (const Track&);

struct FxRT
{
    std::string kind, pluginXml;
    std::unique_ptr<Fx> fx;
    std::unique_ptr<juce::AudioPluginInstance> plug;
    std::unique_ptr<ParamTap> tap;                       // nach plug: wird vor ihm zerstört
    juce::AudioBuffer<float> buf;
    juce::MidiBuffer noMidi;
    std::atomic<bool> bypass { false };
    void prepare (double sr, int block);
    void process (float* L, float* R, int n, double bpm, const float* key = nullptr);
};

// Pegel ohne Knacksen: läuft in wenigen Millisekunden zum Zielwert
struct Smooth
{
    float v = 0;
    float next (float target) { v += (target - v) * 0.005f; return v; }
};

struct ChannelRT
{
    std::vector<std::unique_ptr<FxRT>> fx;           // gehört dem Message-Thread; der Audio-Thread liest nur den Graph
    std::atomic<float> vol { 1 }, pan { 0 }, sendA { 0 }, sendB { 0 };
    std::atomic<bool> mute { false }, solo { false };
    std::atomic<float> peakL { 0 }, peakR { 0 };
    // nur Audio-Thread
    Smooth gl, gr, sa, sb;
    long quiet = 0;                                  // Samples Stille am Ausgang (Schlafmodus)
    void meter (const float* L, const float* R, int n);
};

// Weg einer Spur zu einem FX-Kanal. Gehört der Spur und dem Graph gemeinsam
struct SendRT { std::string to; std::atomic<float> level { 0 }; Smooth s; };

struct TrackRT : ChannelRT
{
    std::string id, pluginXml;
    Inst inst = Inst::Synth;
    km::Synth synth;
    Drums drums;
    std::unique_ptr<juce::AudioPluginInstance> plug;
    std::unique_ptr<juce::AudioProcessor> sub;           // eingebettetes Keimling-Instrument
    std::unique_ptr<ParamTap> tap;                       // nach plug und sub: wird vor ihnen zerstört
    juce::AudioProcessor* proc() const { return plug ? (juce::AudioProcessor*) plug.get() : sub.get(); }
    juce::AudioBuffer<float> pbuf;
    std::vector<std::shared_ptr<SendRT>> sends;         // Message-Thread; der Audio-Thread liest den Graph
    std::shared_ptr<const EventList> events;            // Message-Thread; der Audio-Thread liest den Graph
    std::shared_ptr<const AudioPlan> audio;             // Audio-Clips, ebenso
    std::atomic<Recorder*> rec { nullptr };             // gehört StudioProcessor, bis die Aufnahme fertig ist
    std::atomic<float> inPeak { 0 };                    // Eingangspegel, solange aufnahmebereit
    std::atomic<int> midiCh { 0 }, input { 0 };
    std::atomic<bool> arm { false }, monitor { false }, inStereo { true };
    void setPatch (const km::Genome&);                  // Message-Thread; gilt ab dem nächsten Block
    void takePatch();                                   // Audio-Thread
    // nur Audio-Thread
    std::bitset<128 * 16> sounding;                     // Kanal * 128 + Note
    std::bitset<128 * 16> stale;                        // klingt noch, steht aber nicht mehr im Clip
    std::bitset<128> sustained;
    bool sustain = false;
    struct BEv { int off; uint8_t st, d1, d2; };
    std::vector<BEv> bev;
    juce::MidiBuffer midi;
    std::vector<float> oL, oR;
    std::vector<float> key;                             // Pegel vor dem Fader für Sidechains: wirkt auch, wenn die Spur stumm ist
    Smooth mon;
    // Audio-Clips: wo die Wiedergabe steht. Jeder Sprung (Start, Stopp, Cycle, Schnitt) wird in wenigen ms ausgeblendet
    struct { const AudioSource* src = nullptr; juce::int64 frame = 0; float gain = 1; } voice;
    float lastL = 0, lastR = 0, fixL = 0, fixR = 0;
    std::vector<float> env, wetL, wetR;
    float costUs = 0;                                   // gemittelte Rechenzeit
    bool asleep = false;
    bool fed = false;                                   // Gruppe, FX-Kanal: in diesem Block kam ein Signal an
    void prepare (double sr, int block);
private:
    juce::SpinLock patchLock;
    km::Genome patch {}, sent {};
    bool everSent = false;
    std::atomic<bool> patchDirty { false };
};

// Alles, was der Audio-Thread für einen Block braucht. Wird fertig gebaut, dann in einem Schritt
// ausgetauscht (Engine::publish) und danach nie mehr verändert.
struct Graph
{
    struct Insert { FxRT* f = nullptr; int key = -1; bool operator== (const Insert& o) const { return f == o.f && key == o.key; } };      // key: Spur für die Sidechain
    struct Send { std::shared_ptr<SendRT> s; int to = -1; bool operator== (const Send& o) const { return s == o.s && to == o.to; } };
    struct Node
    {
        TrackRT* t = nullptr;
        std::vector<Insert> fx;
        std::vector<Send> sends;     // nur in FX-Kanäle
        std::shared_ptr<const EventList> events;
        std::shared_ptr<const AudioPlan> audio;
        int src = -1;                // MIDI-Quelle (Index) oder -1
        int out = -1;                // Gruppe, in die gemischt wird, oder -1 = Master
        bool isSource = false;       // ihre Noten spielen eine andere Spur
        bool isKey = false;          // eine Sidechain hört auf sie
        bool canSleep = false;       // nur eingebaute Klänge und Effekte
        bool operator== (const Node& o) const { return t == o.t && fx == o.fx && events == o.events && audio == o.audio && src == o.src && out == o.out && sends == o.sends; }
    };
    std::vector<Node> nodes;
    std::vector<std::vector<int>> stages;   // Rechenreihenfolge: jede Stufe braucht nur Signale der Stufen davor und läuft auf mehreren Kernen
    std::vector<Insert> fxA, fxB, fxM;
    void finish();                   // Reihenfolge und Schlafmodus bestimmen, Rückkopplungen lösen
    bool same (const Graph& o) const { return nodes == o.nodes && fxA == o.fxA && fxB == o.fxB && fxM == o.fxM; }
};

// Transport für eingebettete Instrumente (Keimling folgt damit dem Arrangement)
struct EnginePlayHead : juce::AudioPlayHead
{
    double ppq = 0, bpm = 120, sr = 44100; bool playing = false, looping = false; double loopA = 0, loopB = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setPpqPosition (ppq); p.setBpm (bpm); p.setIsPlaying (playing);
        p.setTimeSignature (TimeSignature { 4, 4 });
        p.setBarCount ((juce::int64) std::floor (ppq / 4.0));
        p.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
        const double secs = ppq * 60.0 / std::max (1.0, bpm);
        p.setTimeInSeconds (secs); p.setTimeInSamples ((juce::int64) std::llround (secs * sr));
        p.setIsLooping (looping);
        if (looping) p.setLoopPoints (LoopPoints { loopA, loopB });
        return p;
    }
};

class Engine
{
public:
    Engine();
    void prepare (double sampleRate, int maxBlock);
    void process (juce::AudioBuffer<float>& out, juce::MidiBuffer& midi, juce::AudioPlayHead* head);

    // Eingänge des Audiogeräts für den nächsten process()-Aufruf (Audio-Thread, nur Standalone)
    void setLiveInput (const float* const* channels, int num) { liveIn = channels; numLiveIn = num; }

    // Mehrere Kerne: Zahl der Helfer neben dem Audio-Thread (nicht während process() ändern)
    static int defaultThreads();
    void setThreads (int helpers);
    int threads() const { return helpers; }
    std::atomic<float> spreadFrom { 0.25f };                // ab dieser Auslastung verteilen; Tests setzen 0 = immer
    std::atomic<int> parallelRuns { 0 };                    // verteilte Blöcke (Diagnose, Tests)
    void setWorkgroup (const juce::AudioWorkgroup& g) { workgroup = g; }   // gilt ab dem nächsten prepare()

    // ---- Message-Thread ----
    // Neuen Graph einsetzen, ohne den Audio-Thread anzuhalten. Der alte Graph und alles, was nur er
    // benutzt, darf erst weg, wenn released (Rückgabewert.stamp) wahr ist.
    struct Retired { std::unique_ptr<const Graph> graph; uint64_t stamp = 0; };
    Retired publish (std::unique_ptr<const Graph>);
    bool released (uint64_t stamp) const { return (stamp & 1) == 0 || cycles.load() != stamp; }
    uint64_t cycleStamp() const { return cycles.load(); }   // danach entfernte Daten: weg, sobald released (stamp)
    std::atomic<bool> offline { false };                    // Host rendert offline: auf Audio-Dateien warten
    const Graph* graph() const { return owned.get(); }      // Message-Thread
    ChannelRT busA, busB, master;
    double sampleRate() const { return sr; }
    int blockSize() const { return maxBlock; }

    // Transport
    std::atomic<bool> playing { false }, recording { false }, loopOn { true }, metronome { false }, hostDriving { false };
    std::atomic<double> bpm { 120 }, loopStart { 0 }, loopEnd { 16 }, seekTo { -1 }, position { 0 };
    std::atomic<int> sel { 0 };

    EnginePlayHead playHead;

    // Audio-Export (Mitschnitt des Master-Ausgangs)
    std::atomic<bool> capture { false }, exportDone { false };
    std::atomic<double> exportEnd { -1 };
    juce::AbstractFifo exFifo { 1 << 18 };
    std::vector<float> exL, exR;
    int readExport (float* l, float* r, int max);      // Message-Thread

    // MIDI-Lernen: CC -> Zielnummer
    std::atomic<bool> learnArmed { false };
    std::array<std::atomic<int16_t>, 16 * 128> ccMap;

    // Nachrichten an den Message-Thread
    enum MsgType { CC = 1, Learn, Program, RecNote, Macro, Start, Stop, Continue, Panic, RecCtl };
    struct Msg { int type = 0, a = 0, b = 0, c = 0; float v = 0; double beat = 0; };
    void push (const Msg&);           // Audio-Thread
    bool pop (Msg&);                  // Message-Thread

private:
    struct Seg { double b0, b1; int s0, s1; };
    void processChunk (float* outL, float* outR, int n, const juce::MidiBuffer& midi, int midiOffset);
    void renderTrack (const Graph::Node&, float* L, float* R, int n);
    void renderAudio (const Graph::Node&, float* L, float* R, int n);
    bool clipsInBlock (const Graph::Node&) const;
    void renderNode (int idx);                              // Instrument, Inserts und Fader einer Spur (beliebiger Thread)
    void renderList (int* list, int num);
    void runFx (const std::vector<Graph::Insert>&, float* L, float* R, int n);
    void findAudible (int nt);
    void restartPool();
    void renderClick (int n);
    void notesOff (TrackRT&, int off);
    void chase (const Graph::Node&, double at, int off, bool notesOnly = false);     // Wiedergabe beginnt mitten in Noten: sie erklingen
    void dropStale (const Graph::Node&);                    // Clip geändert: Noten beenden, die es nicht mehr gibt
    void routeMidi (const juce::MidiMessage&, int off, const Seg* segs, int nseg);
    void deliver (int idx, bool live, const uint8_t* raw, int size, int off, const Seg* segs, int nseg);

    double sr = 44100, beat = 0;
    int maxBlock = 512;
    bool wasPlaying = false, killNotes = false, chaseNotes = false, drift = false;
    double expected = 0;                                     // hier geht es weiter, wenn die DAW nicht springt
    const Graph* before = nullptr;                           // Graph des vorigen Blocks (nur zum Vergleichen)
    std::vector<float> aL, aR, bL, bR, mL, mR, oR;
    int clickPos = 1 << 30; bool clickBar = false, clickDone = false;
    long tailLeft = 0;
    std::unique_ptr<const Graph> owned;                      // Message-Thread
    std::atomic<const Graph*> live { nullptr };
    std::atomic<uint64_t> cycles { 0 };                      // ungerade, solange process() läuft
    const Graph* cur = nullptr;                              // Audio-Thread: Graph dieses Blocks
    struct { int n = 0; double bpm = 120; bool play = false; int offset = 0; Seg segs[2] {}; int nseg = 0; } job;
    std::array<int, maxTracks> order {};
    std::array<bool, maxTracks> audible {};                 // Stumm und Solo dieses Blocks, über Gruppen und FX-Kanäle hinweg
    const float* const* liveIn = nullptr; int numLiveIn = 0;
    RtPool pool; int helpers = 0;
    juce::AudioWorkgroup workgroup;
    juce::AbstractFifo fifo { 4096 };
    std::array<Msg, 4096> msgs;
};

float meterDb (float peak);
} // namespace st
