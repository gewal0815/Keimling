#pragma once
#include "Project.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Audio-Clips: Dateien liegen als WAV im Audio-Ordner und werden beim Abspielen in Stücken von der
// Festplatte geladen. Im Speicher bleibt nur, was in den nächsten Sekunden erklingt.
namespace st
{
class Engine;

juce::File audioDir();                                    // <Benutzerdaten>/Keimling/Audio
juce::File audioFile (const std::string& name);           // Datei im Audio-Ordner; ungültige Namen -> leere File
std::string newAudioName();
std::unique_ptr<juce::AudioFormatWriter> wavWriter (const juce::File&, double rate, int channels, bool floats);

// Eine Datei in der Samplerate der Engine
class AudioSource
{
public:
    static constexpr int chunkFrames = 32768;
    struct Chunk { std::vector<float> l, r; };            // r leer: mono
    AudioSource (std::string fileName, std::unique_ptr<juce::AudioFormatReader>, double engineRate);
    ~AudioSource();

    const std::string name;
    double seconds() const { return (double) reader->lengthInSamples / reader->sampleRate; }
    double rate() const { return engineRate; }

    // Audio-Thread: n Frames ab frame dazugeben; false, wenn ein Stück noch nicht geladen ist
    bool add (juce::int64 frame, int n, const float* gain, float* L, float* R) const;
    bool has (juce::int64 frame) const;

private:
    friend class AudioPool;
    void setRate (double);                                // nur ohne laufendes Audio
    std::unique_ptr<Chunk> load (int index);              // Arbeits-Thread
    int numChunks = 0;
    juce::int64 frames = 0;
    double engineRate = 44100;
    std::unique_ptr<std::atomic<Chunk*>[]> table;
    std::vector<juce::int64> used;                        // Arbeits-Thread: wann das Stück zuletzt gebraucht wurde (ms)
    std::unique_ptr<juce::AudioFormatReader> reader;
};

// Hörbare Abschnitte einer Spur: sortiert, ohne Überlappung (der spätere Clip der Liste liegt oben)
struct AudioRegion
{
    double start = 0, end = 0;                            // Viertel
    double anchorBeat = 0, anchorSec = 0;                 // an dieser Stelle der Zeit liegt diese Stelle der Datei
    double clipStart = 0, clipEnd = 0, fadeIn = 0, fadeOut = 0;
    float gain = 1;
    std::shared_ptr<AudioSource> src;
};
struct AudioPlan { std::vector<AudioRegion> regions; };

// Aufnahme einer Spur: der Audio-Thread schreibt in einen FIFO, der Arbeits-Thread in die Datei
class Recorder
{
public:
    struct Mark { juce::int64 frame = 0; double beat = 0; };      // Anfang und jeder Cycle-Sprung
    Recorder (std::string fileName, std::string trackId, int channels, double rate);
    bool ok() const { return writer != nullptr; }
    void write (const float* l, const float* r, int n, double beatStart, double beatEnd);     // Audio-Thread
    const std::string name, track;
    const int channels;
    const double rate;
    std::vector<Mark> marks;                              // nach close()
    juce::int64 frames = 0;
    std::atomic<bool> lost { false };                     // FIFO war voll

private:
    friend class AudioPool;
    void drain();                                         // Arbeits-Thread
    void close();
    juce::AbstractFifo fifo { 1 << 17 }, markFifo { 256 };
    std::vector<float> bl, br;
    std::array<Mark, 256> markBuf;
    juce::int64 count = 0; double expect = -1;            // Audio-Thread
    juce::int64 flushed = 0;
    std::vector<float> peaks; int peakN = 0; float peak = 0;
    std::unique_ptr<juce::AudioFormatWriter> writer;
};

// Lädt, entlädt, importiert und schreibt im Hintergrund. Alle öffentlichen Funktionen: Message-Thread.
class AudioPool : private juce::Thread
{
public:
    explicit AudioPool (Engine&);
    ~AudioPool() override;

    void setRate (double);                                // aus prepareToPlay: es läuft kein Audio
    std::shared_ptr<AudioSource> source (const std::string& name);      // nullptr: Datei fehlt
    std::shared_ptr<const AudioPlan> plan (const Track&, double bpm);
    void setPlans (std::vector<std::shared_ptr<const AudioPlan>>);

    struct Imported { bool ok = false; std::string name, title, error; double seconds = 0; std::function<void (const Imported&)> done; };
    void import (const juce::File&, const juce::String& title, bool deleteAfter, std::function<void (const Imported&)> done);
    int pendingImports() const { return pending.load(); }
    void deliver();                                       // fertige Importe melden

    // Wellenform: 200 Werte pro Sekunde, 0..255 (Wurzel des Spitzenpegels). leer: wird noch berechnet
    static constexpr int peaksPerSecond = 200;
    juce::MemoryBlock peaks (const std::string& name);

    std::shared_ptr<Recorder> startRecording (const std::string& track, int channels, double rate);
    void finish (Recorder&);                              // der Audio-Thread benutzt ihn nicht mehr

    bool ready (double beat, double bpm);                 // alles geladen, was ab hier zuerst erklingt

    size_t loadedBytes() const { return bytes.load(); }

private:
    struct Job { juce::File file; juce::String title; bool deleteAfter = false, peaksOnly = false; std::string name; std::function<void (const Imported&)> done; };
    void run() override;
    bool stream();                                        // true: es gibt noch mehr zu laden
    void evict();
    Imported doImport (const Job&);
    static void writePeaks (const std::string& name, const std::vector<float>&);

    Engine& eng;
    juce::AudioFormatManager formats;
    std::mutex lock, io;                                  // lock: Listen; io: Dateien und Stücke der Quellen
    std::map<std::string, std::weak_ptr<AudioSource>> sources;
    std::vector<std::shared_ptr<const AudioPlan>> plans;
    std::vector<std::shared_ptr<Recorder>> recorders;
    std::deque<Job> jobs;
    std::vector<Imported> finished;
    std::vector<std::string> peakJobs;
    struct Old { std::unique_ptr<AudioSource::Chunk> chunk; uint64_t stamp; };
    std::vector<Old> old;
    std::atomic<int> pending { 0 };
    std::atomic<size_t> bytes { 0 };
    juce::int64 pass = 0;                                 // Zeit des laufenden Durchgangs (ms)
    double rate = 44100;

    // Importe laufen getrennt, damit eine lange Datei die Wiedergabe nicht aufhält
    struct Importer : juce::Thread { explicit Importer (AudioPool& o) : juce::Thread ("Keimling Import"), p (o) {} void run() override; AudioPool& p; } importer { *this };
};
} // namespace st
