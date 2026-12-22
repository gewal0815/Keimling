#pragma once
#include "../Synth.h"
#include "Drums.h"
#include "Fx.h"
#include "Project.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <bitset>
#include <memory>
#include <vector>

namespace st
{
struct Ev { double beat; uint8_t on, note, vel; };       // on: 0 aus, 1 an, 2 CC, 3 Pitchbend, 4 Aftertouch
struct EventList { std::vector<Ev> ev; };          // sortiert; bei gleicher Zeit Note-Off vor Note-On
std::shared_ptr<const EventList> buildEvents (const Track&);

struct FxRT
{
    std::string kind, pluginXml;
    std::unique_ptr<Fx> fx;
    std::unique_ptr<juce::AudioPluginInstance> plug;
    juce::AudioBuffer<float> buf;
    juce::MidiBuffer noMidi;
    std::atomic<bool> bypass { false };
    void prepare (double sr, int block);
    void process (float* L, float* R, int n, double bpm);
};

struct ChannelRT
{
    std::vector<std::unique_ptr<FxRT>> fx;           // nur unter Engine-Sperre ändern
    std::atomic<float> vol { 1 }, pan { 0 }, sendA { 0 }, sendB { 0 };
    std::atomic<bool> mute { false }, solo { false };
    std::atomic<float> peakL { 0 }, peakR { 0 };
    float gl = 0, gr = 0;
    void runFx (float* L, float* R, int n, double bpm);
    void meter (const float* L, const float* R, int n);
};

struct TrackRT : ChannelRT
{
    std::string id, pluginXml;
    Inst inst = Inst::Synth;
    km::Synth synth;
    Drums drums;
    std::unique_ptr<juce::AudioPluginInstance> plug;
    std::unique_ptr<juce::AudioProcessor> sub;           // eingebettetes Keimling-Instrument
    juce::AudioProcessor* proc() const { return plug ? (juce::AudioProcessor*) plug.get() : sub.get(); }
    juce::AudioBuffer<float> pbuf;
    std::shared_ptr<const EventList> events;
    std::atomic<int> midiCh { 0 }, srcIdx { -1 };
    std::atomic<bool> arm { false };
    // nur Audio-Thread
    std::bitset<128> sounding, sustained;
    bool sustain = false;
    struct BEv { int off; uint8_t st, d1, d2; };
    std::vector<BEv> bev;
    juce::MidiBuffer midi;
    void prepare (double sr, int block);
};

// Transport für eingebettete Instrumente (Keimling folgt damit dem Arrangement)
struct EnginePlayHead : juce::AudioPlayHead
{
    double ppq = 0, bpm = 120; bool playing = false;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setPpqPosition (ppq); p.setBpm (bpm); p.setIsPlaying (playing);
        p.setTimeSignature (TimeSignature { 4, 4 });
        p.setBarCount ((juce::int64) std::floor (ppq / 4.0));
        p.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
        return p;
    }
};

class Engine
{
public:
    Engine();
    void prepare (double sampleRate, int maxBlock);
    void process (juce::AudioBuffer<float>& out, juce::MidiBuffer& midi, juce::AudioPlayHead* head);

    // ---- Message-Thread ----
    juce::CriticalSection lock;                  // Struktur (Spuren, Inserts); Audio nimmt sie nur per try-lock
    std::vector<TrackRT*> tracks;                // gehört dem Aufrufer (StudioProcessor)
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
    void renderTrack (TrackRT&, float* L, float* R, int n);
    void notesOff (TrackRT&, int off);
    void routeMidi (const juce::MidiMessage&, int off, const Seg* segs, int nseg);
    void deliver (int idx, const uint8_t* raw, int size, int off, const Seg* segs, int nseg);

    double sr = 44100, beat = 0;
    int maxBlock = 512;
    bool wasPlaying = false, killNotes = false;
    std::vector<float> tL, tR, aL, aR, bL, bR, mL, mR, oR;
    float clickPh = 0, clickEnv = 0, clickFreq = 1000;
    long tailLeft = 0;
    std::vector<int> order;
    std::vector<char> isSource;
    juce::AbstractFifo fifo { 4096 };
    std::array<Msg, 4096> msgs;
};

float meterDb (float peak);
} // namespace st
