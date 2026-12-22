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

struct Seed
{
    juce::String uuid, name;
    Genome genes = initGenome();
    std::array<bool, NG> locks {};
    juce::uint32 branchSeed = 12345;
};

Seed makeInitSeed();                                   // Grundwerte, neue UUID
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
