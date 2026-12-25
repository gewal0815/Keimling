#pragma once
#include "Genes.h"
#include <juce_core/juce_core.h>
#include <deque>

namespace km
{
inline constexpr int numBranches = 7;

struct Branch
{
    float a0 = 0, curl = 0, ph = 0, hue = 0;
    Genome d {};            // Mutationsrichtung im Erbgut
};
using Branches = std::array<Branch, numBranches>;

// What a branch holds when the plant has grown from a song.
struct Ast
{
    juce::String snippet;       // id in the song, empty = nothing
    float t = 0.1f;             // place on the branch: 0 = newly grown, 1 = fully crossed
    float level = 0.8f;
    bool on = false;            // plays along with its own rhythm
    bool operator== (const Ast& o) const { return snippet == o.snippet && t == o.t && level == o.level && on == o.on; }
};

struct Seed
{
    juce::String uuid, name;
    Genome genes = initGenome();
    std::array<bool, NG> locks {};
    juce::uint32 branchSeed = 12345;
    juce::String song;                          // uuid of the song it has grown from, empty = none
    std::array<Ast, numBranches> ast {};
};

Seed makeInitSeed();                                   // Grundwerte, neue UUID
inline constexpr juce::uint32 newBranches = 0x80000000u;     // branches that also change the genes added in version 3
juce::uint32 newBranchSeed();
Branches makeBranches (juce::uint32 branchSeed);
Genome patchAt (const Genome& genes, const std::array<bool, NG>& locks,
                const Branches& br, int branch, float t);  // branch < 0: Samen selbst

// A changed sound that still plays the note it is asked for: whatever moves the pitch
// (semitones, fine tuning, pitch modulation, FM depth) stays near `base`, whatever would
// swallow the tone (high-pass far up, tiny oscillator level) is held back. Cheap, also for
// the audio thread. Values that `base` already has are never touched.
Genome inTune (const Genome& base, const Genome& changed, const std::array<bool, NG>& locks = {});   // locked genes stay as in base

juce::var seedToVar (const Seed&);
bool seedFromVar (const juce::var&, Seed&);           // fehlende Gene bekommen ihren Grundwert
bool isValidUuid (const juce::String&);

// Undo/Redo mit einstellbarer Tiefe (Standard 3 Stufen)
class History
{
public:
    void push (const Seed& s);
    bool undo (Seed& current);
    bool redo (Seed& current);
    void setCapacity (int n);
    int capacity() const { return cap; }
    int undoCount() const { return (int) undos.size(); }
    int redoCount() const { return (int) redos.size(); }
    void clear() { undos.clear(); redos.clear(); }
private:
    std::deque<Seed> undos, redos;
    int cap = 3;
};

// Samen-Bibliothek: eine JSON-Datei pro Samen, Dateiname = UUID
class SeedLibrary
{
public:
    explicit SeedLibrary (juce::File folder);
    static juce::File defaultFolder();
    juce::File folder() const { return dir; }
    juce::Array<juce::var> list() const;               // {uuid, name, modified}
    bool save (const Seed&) const;
    bool load (const juce::String& uuid, Seed&) const;
    bool remove (const juce::String& uuid) const;
private:
    juce::File dir;
    juce::File fileFor (const juce::String& uuid) const { return dir.getChildFile (uuid + ".json"); }
};
} // namespace km
