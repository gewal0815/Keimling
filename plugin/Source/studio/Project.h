#pragma once
#include <cmath>
#include <algorithm>
#include "../Genes.h"
#include "Drums.h"
#include <juce_core/juce_core.h>
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace st
{
inline constexpr int maxTracks = 64;
inline constexpr int maxInserts = 8;
inline constexpr int maxSends = 8;
inline constexpr int numMacros = 16;

// Zustand eines Plugins (bei Omnisphere & Co. mehrere MB). Kopien teilen sich den Speicher,
// deshalb kosten Undo-Schritte fast nichts.
class Blob
{
public:
    Blob() = default;
    Blob (std::string s) { *this = std::move (s); }
    Blob& operator= (std::string s)
    {
        if (s != str()) p = s.empty() ? nullptr : std::make_shared<const std::string> (std::move (s));
        return *this;
    }
    bool empty() const { return p == nullptr; }
    const std::string& str() const { static const std::string none; return p ? *p : none; }
private:
    std::shared_ptr<const std::string> p;
};

struct Note { double t = 0, len = 1; int pitch = 60; float vel = 0.8f; int ch = 0; };     // t relativ zum Clip-Anfang, in Vierteln; ch 1..3: Bass, Pad, Arpeggio von Keimling, 0: keine Angabe
struct CtlEv { double t = 0; int num = 1; float val = 0; };                    // num 0..127 CC, 128 Pitchbend, 129 Aftertouch; val 0..1

struct Clip
{
    std::string id, name;
    double start = 0, len = 16;      // in Vierteln (4 = ein Takt in 4/4)
    int colour = -1;                 // -1 = Spurfarbe
    bool mute = false;
    std::vector<Note> notes;
    std::vector<CtlEv> ctl;          // aufgenommene Controller, Pitchbend, Aftertouch
    // Clip von Keimling: Noten stammen aus dem Instrument der Spur (ab genPos in dessen Ablauf) und werden neu
    // geschrieben, wenn dort die Akkorde geändert werden. genLen: so weit ist er schon gefüllt; len 0 = ein ganzer Durchgang
    bool gen = false;
    double genPos = 0, genLen = 0;
    std::vector<int> hand;           // von Hand bearbeitete Takte (gezählt ab Anfang des Keimling-Ablaufs): sie bleiben, wenn sich die Akkorde ändern
    int barOf (double t) const { return (int) std::floor ((genPos + t) / 4 + 1e-6); }
    bool isHand (double t) const { return std::find (hand.begin(), hand.end(), barOf (t)) != hand.end(); }
    // Audio-Clip: Datei im Audio-Ordner (leer = MIDI-Clip); Zeiten der Datei in Sekunden
    std::string file;
    double offset = 0, fileLen = 0, fadeIn = 0, fadeOut = 0;
    float gain = 1;
    bool isAudio() const { return ! file.empty(); }
};

struct FxSlot
{
    std::string kind;                // eingebaut: "eq", "reverb", ... · fremd: "plugin"
    std::vector<float> params;
    bool bypass = false;
    std::string pluginXml, pluginName;   // nur bei "plugin"
    Blob pluginState;
    std::string key;                 // Sidechain: ID der Spur, auf die der Kompressor hört, leer = eigenes Signal
};

enum class Inst { Synth = 0, Drums = 1, Plugin = 2, Keimling = 3, Audio = 4, Group = 5, Fx = 6 };
inline bool isBus (Inst i) { return i == Inst::Group || i == Inst::Fx; }      // bekommt sein Signal von anderen Spuren

struct Send { std::string to; float level = 0; };                             // to: ID eines FX-Kanals; level: Faderstellung

struct Track
{
    std::string id, name;
    int colour = 0;
    Inst inst = Inst::Synth;
    km::Genome genes = km::initGenome();
    std::string preset = "Init";
    std::array<float, Drums::NumParams> drum {};
    std::string pluginXml, pluginName;
    Blob pluginState;
    Blob keimState;           // Zustand des Keimling-Instruments (Base64)
    int keimRev = 0;          // zählt Akkordänderungen dieser Sitzung (nicht gespeichert): daran erkennt Undo, ob der Keimling mit zurück muss
    std::string midiSrc;             // Spur-ID: deren erzeugte Noten spielen diese Spur (z. B. Keimling -> VST3)
    std::string out;                 // Ausgang: ID einer Gruppenspur, leer = Master
    bool takes (const Clip& c) const { return ! isBus (inst) && (inst == Inst::Audio) == c.isAudio(); }
    float vol = 0.7937f, pan = 0, sendA = 0, sendB = 0;   // vol: Faderstellung 0..1 (0.7937 = 0 dB)
    std::vector<Send> sends;                              // Wege zu selbst angelegten FX-Kanälen
    bool mute = false, solo = false, arm = false;
    int midiCh = 0;                  // 0 = Omni (folgt der Auswahl), 1..16 fester Kanal
    int input = 0;                   // Audio-Eingang: erster Kanal (ab 0)
    bool inStereo = true, monitor = false;
    std::vector<FxSlot> fx;
    std::vector<Clip> clips;
    std::string frozen;              // eingefroren: diese Datei (ab Takt 1) spielt statt Instrument, Clips und Inserts
    double frozenLen = 0;            // Sekunden
    Track played (double bpm) const; // was die Engine spielt: die Spur selbst oder ihre eingefrorene Datei
};

struct Bus { std::string name; float vol = 0.7937f; std::vector<FxSlot> fx; };

struct MidiMap { int ch = 0, cc = 0; std::string target; };   // ch 1..16

// Automation: Wert 0..1 eines Ziels (gleiche Adressen wie MIDI-Lernen) über die Zeit
struct AutoLane { std::string target; bool on = true; std::vector<std::pair<double, float>> pts; };

// Marker im Lineal; end > start: Bereich, der sich als Cycle setzen lässt
struct Marker { std::string id, name; double start = 0, end = -1; };

struct Project
{
    std::string uuid, name = "Neues Projekt";
    double bpm = 120;
    double loopStart = 0, loopEnd = 16;    // in Vierteln
    bool loop = true, metronome = false;
    int bars = 64;                         // sichtbare Länge
    double snap = 1;                       // Raster in Vierteln
    std::vector<Track> tracks;
    Bus busA { "FX A · Hall" }, busB { "FX B · Delay" }, master { "Master" };
    std::vector<MidiMap> maps;
    std::vector<AutoLane> autom;
    std::vector<Marker> markers;           // nach Position sortiert
    std::array<std::string, numMacros> macros {};
    juce::var view;                        // Zoom, Spurhöhen, Ausschnitt der Oberfläche; kein Teil von Undo
    int load = 0;                          // das wievielte geladene Projekt dieser Sitzung (nicht gespeichert)
    int sel = 0;                           // gewählte Spur (bekommt Omni-MIDI)
};

float faderGain (float pos);              // Faderstellung -> linearer Pegel
juce::String newId();
Project makeDefaultProject();             // leeres Projekt mit Hall/Delay auf den FX-Kanälen
bool feeds (const Project&, const std::string& from, const std::string& to);      // kommt das Signal (oder MIDI) von from irgendwie bei to an?
void forgetTrack (Project&, const std::string& id);                               // Sends, Sidechains und deren Automation zu einer Spur lösen
Track makeTrack (Inst inst, const std::string& name, int colour);
FxSlot makeFx (const std::string& id);

// withStates = false: ohne Plugin-Zustände (für die Oberfläche, sonst Megabytes pro Änderung)
juce::var toVar (const Project&, bool withStates = true);
bool fromVar (const juce::var&, Project&);
juce::var clipToVar (const Clip&);
bool clipFromVar (const juce::var&, Clip&);
juce::var trackToVar (const Track&, bool withStates = true);
bool trackFromVar (const juce::var&, Track&);
juce::var fxToVar (const FxSlot&, bool withStates = true);
FxSlot fxFromVar (const juce::var&);
} // namespace st
