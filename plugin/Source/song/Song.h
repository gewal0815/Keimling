// A song that has been taken apart: snippets for the branches of the plant and the rhythm each instrument plays.
// Kept as a folder with song.json and one FLAC file per snippet. Snippets never leave this computer.
#pragma once

#include "Nets.h"

#include <array>
#include <atomic>
#include <map>
#include <mutex>
#include <thread>

namespace song
{
// One kind of snippet per branch. Kick and drums stay out, they only give the beat.
enum Role { Bass, Chords, Pad, Lead, Voice, Syllable, Harmony, numRoles };
const char* roleKey (int);                  // stable, used in files
const char* roleName (int);                 // for the user

struct Snippet
{
    juce::String id;                        // file name without ending
    int role = 0;
    juce::String note;                      // "C2", "Am", empty = no clear note
    float root = 60.0f;                     // MIDI note at which it plays unchanged
    bool tonal = false, poly = false;       // poly: holds several notes, matched to a chord by its pitch classes
    float quality = 0;                      // 0..1 within its role
    int loopA = -1, loopB = -1;             // samples, -1 = plays once
    std::array<float, 12> chroma {};
    std::vector<float> wave;                // 48 values for the picture
    Stereo audio;                           // at kRate
    double seconds() const { return double (audio.size()) / kRate; }
};

// Two bars in 16ths: how often and how hard an instrument plays on each step.
struct Groove { std::array<float, 32> chance {}, force {}; float length = 2; };

struct Song
{
    juce::String uuid, name;
    double bpm = 120;
    std::array<Groove, numRoles> groove;
    std::vector<Snippet> snippets;          // best first within a role
    const Snippet* find (const juce::String& id) const;
    const Snippet* best (int role) const;   // falls back to a related role, null = song has nothing at all
};
using SongPtr = std::shared_ptr<const Song>;

struct Tracks { Stereo bass, drums, voice, pad, chords, lead, rest; };     // rest = pad + chords + lead as separated

// The beat follows the drums, also when the tempo drifts.
struct Grid { std::vector<double> beats; double bpm = 120; double at (double seconds) const; };   // seconds -> beats from the first one
Grid findGrid (const Stereo& drums, const Stereo& music);

Song makeSnippets (Tracks&, const Progress&);

// ---- Files ----
juce::File songFolder();
bool save (const Song&);
SongPtr load (const juce::String& uuid);    // kept in memory while anyone uses it
struct Entry { juce::String uuid, name; juce::int64 time; int count; };
std::vector<Entry> list();
bool remove (const juce::String& uuid);

// ---- Import on a thread of its own ----
class Import
{
public:
    ~Import() { cancel(); }
    // One file is taken apart. Several files are stems that are already apart, their names say which is which.
    // Runs in a program of its own if there is one (see Gentle.h), otherwise and with `here` in this one.
    void start (juce::Array<juce::File>, bool here = false);
    void cancel();
    struct State { bool busy = false; juce::String what; float part = 0; juce::String error, uuid; int count = 0; };
    State state() const;                    // count goes up with every finished import
private:
    void run (const juce::Array<juce::File>&);
    bool runOutside (const juce::File& program, const juce::Array<juce::File>&);
    void set (const std::function<void (State&)>&);
    mutable std::mutex m;
    State s;
    std::thread thread;
    std::atomic<bool> stop { false };
};
int roleOfFile (const juce::String& name);  // of a stem: Bass ... Voice, -2 = drums, -1 = unknown
bool readAudio (const juce::File&, Stereo&, juce::String& error);
} // namespace song
