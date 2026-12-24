#pragma once
#include "StudioProcessor.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <deque>

// Audiogerät der Standalone-App: ASIO (Windows) oder CoreAudio (macOS), Ein- und Ausgänge, MIDI-Eingänge.
// Hält Gerät, Prozessor und Einstellungen zusammen; Geräte-Eingänge gehen direkt an die Engine.
class AudioApp : private juce::AudioIODeviceCallback, private juce::ChangeListener
{
public:
    explicit AudioApp (juce::PropertiesFile&);
    ~AudioApp() override;

    StudioProcessor& processor() { return *proc; }
    juce::AudioDeviceManager& devices() { return dm; }
    void saveState();                     // Projekt und Audio-Einstellungen
    void showSettings();
    juce::String chooseLowLatency();      // bestes Gerät mit kleinem Puffer; Rückgabe: Fehlertext oder leer

    struct Info
    {
        juce::String type, device;
        double sampleRate = 0;
        int buffer = 0, latencyIn = 0, latencyOut = 0;    // Samples, vom Treiber gemeldet
        bool panel = false, smaller = false;          // Treiber hat ein eigenes Fenster; bietet kleinere Puffer an
        juce::StringArray inputs;                                    // Namen der offenen Eingänge
        double ms (int samples) const { return sampleRate > 0 ? 1000.0 * samples / sampleRate : 0; }
    };
    Info info();
    int dropouts();                       // vom Treiber gemeldete oder zu späte Blöcke seit dem letzten Zurücksetzen
    int dropoutsWhileLoading();           // davon, während ein Plugin geladen oder geöffnet wurde
    // Woher die Aussetzer bei laufendem Ton kommen: eigene Rechenzeit, vom System unterbrochen, nur vom Treiber gemeldet
    struct Causes { int computing = 0, interrupted = 0, driver = 0; float longestMs = 0; };
    // Was der Treiber macht: längste Pause zwischen zwei Aufrufen, Neustarts (auch eigene), hat der Audio-Thread Vorrang
    struct Driver { float longestGapMs = 0; int starts = 0; bool boosted = true; };
    Driver driver() const { return { gap.load() * 1000.0f, starts.load(), boosted.load() }; }
    Causes causes() const;
    // Dasselbe für die letzte Minute: zeigt, was gerade stört, nicht was irgendwann einmal war
    struct Recent { int all = 0, loading = 0; Causes why; juce::String name() const; };
    Recent recent();
    void resetDropouts();
    void openDriverPanel();               // eigenes Fenster des Treibers (Puffer, Modus); danach mit den neuen Werten öffnen
    juce::String advice();                // was der Benutzer für weniger Latenz oder Aussetzer tun kann, sonst leer
    static bool tooSlow (const Info&);    // Ein- + Ausgang ab 5 ms

    // Auswahl-Regeln, ohne Gerät testbar
    static int bestBuffer (const juce::Array<int>& sizes, int fallback);
    static int deviceScore (const juce::String& name);               // höher = besser

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void openMidiInputs();
    juce::String tryType (const juce::String& type);
    void tune();                          // kleinster sinnvoller Puffer auf dem offenen Gerät
    bool setBuffer (int size);            // true, wenn der Treiber ihn wirklich benutzt

    juce::PropertiesFile& settings;
    std::unique_ptr<StudioProcessor> proc;
    juce::AudioDeviceManager dm;
    juce::AudioProcessorPlayer player;
    juce::MidiDeviceListConnection midiWatch;
    juce::StringArray knownMidi;
    juce::Component::SafePointer<juce::DialogWindow> dialog;
    bool tuned = false;

    struct Drops { std::atomic<int> driver { 0 }, late { 0 }, interrupted { 0 }; int count() const { return std::max (driver.load(), late.load()); } };
    Drops drops[2];                       // [0] bei laufendem Ton, [1] beim Laden von Plugins
    struct Mark { double time = 0; int all = 0, loading = 0; Causes c; };
    Mark mark() const;
    std::deque<Mark> marks;               // Zählerstände, einer je Sekunde; nur Nachrichten-Thread
    // nur im Audio-Callback (und davor in audioDeviceAboutToStart)
    juce::AudioIODevice* device = nullptr;
    int rate = 48000, lastXruns = 0, settle = 0, loadHold = 0;
    juce::Thread::ThreadID audioThread = {};
    juce::int64 lastStart = 0;
    double workPerSec = 0;                // Einheiten von st::threadWork() je Sekunde
    std::atomic<float> longest { 0 }, gap { 0 };      // Sekunden
    std::atomic<int> starts { 0 };
    std::atomic<bool> boosted { true };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioApp)
};
