#pragma once

#include <juce_core/juce_core.h>
#include <keimling/seed/Seed.h>
#include <optional>
#include <vector>

// Vorlagen für „Neue Variation“: wie Akkorde laufen, wie oft sie im Takt wechseln und welcher
// Groove darunter liegt. Der Grundton und die Klänge des Keimlings bleiben.
namespace recipe
{
struct Factory
{
    const char* name;
    const char* group;
    const char* progression;            // Kürzel aus keimling::progressions()
    int turns;                          // Akkordwechsel im Takt: 0, 2, 4, 8, 16
    float amount;
    const char* quantize;               // Kürzel aus keimling::quantizeGrids()
    int pad, bass, rate, pattern;       // Rhythmus des Pads (7), Bass-Stil (5), Arp-Tempo (3), Arp-Muster (3)
    float gate, complexity, tension, swing;
};
const std::vector<Factory>& factory();

// Setzt die Vorlage ein; gewürfelt wird danach mit keimling::vary.
void apply (const Factory&, keimling::Seed&);

// Eigene Vorlagen liegen als Dateien im Ordner „Vorlagen“. Sie bringen ihre Akkorde mit.
struct Own { juce::String id, name; };
juce::File folder();
void setFolder (const juce::File&);     // für Tests
std::vector<Own> list();
juce::String save (const juce::String& name, const keimling::Seed&);   // Kennung, leer = ging nicht. Gleicher Name ersetzt.
bool remove (const juce::String& id);
juce::File fileOf (const juce::String& id);
std::optional<keimling::Seed> read (const juce::File&, juce::String* name = nullptr);
void applyOwn (const keimling::Seed& from, keimling::Seed& to);
} // namespace recipe
