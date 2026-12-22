#pragma once
#include "StudioProcessor.h"
#include <juce_audio_utils/juce_audio_utils.h>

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
        int buffer = 0, latencyIn = 0, latencyOut = 0, xruns = 0;    // Samples, vom Treiber gemeldet
        juce::StringArray inputs;                                    // Namen der offenen Eingänge
        double ms (int samples) const { return sampleRate > 0 ? 1000.0 * samples / sampleRate : 0; }
    };
    Info info();
    int dropouts();                       // Treiber-Aussetzer + zu späte Blöcke seit dem letzten Zurücksetzen
    void resetDropouts();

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

    juce::PropertiesFile& settings;
    std::unique_ptr<StudioProcessor> proc;
    juce::AudioDeviceManager dm;
    juce::AudioProcessorPlayer player;
    juce::MidiDeviceListConnection midiWatch;
    juce::StringArray knownMidi;
    juce::Component::SafePointer<juce::DialogWindow> dialog;
    int xrunBase = 0, lateBase = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioApp)
};
