#pragma once

#include "Sampled.h"
#include <memory>
#include "Genes.h"
#include <keimling/seed/Seed.h>
#include <string>
#include <vector>

namespace km
{
// Fertige Keimlinge zum Losspielen: Harmonie, Rhythmus und Klang je Ebene.
struct FactorySeed
{
    const char* name;
    const char* style;              // Kategorie für den Browser
    int key;                        // 0 = C
    keimling::ScaleType scale;
    const char* progression;        // Kürzel aus keimling::progressions()
    int bars;
    const char* sound;              // Werks-Klang für Pad und Tasten (wird die DNA des Slots)
    const char* bass;               // Werks-Klang der Bass-Ebene
    const char* arp;                // Werks-Klang der Arpeggio-Ebene
    uint64_t variation;
    std::vector<std::pair<int, float>> genes;   // Harmonie-Gene, der Rest bleibt auf 0.5
    // Für die neueren: Akkordwechsel im Takt, weitere Spuren
    struct More
    {
        int turns = 0;                  // 2, 4, 8, 16: Raster der Wechsel
        float amount = 0.5f;
        const char* harmony = "";       // Klang der Spur, leer = spielt nicht mit
        const char* melody = "";
        const char* arp2 = "";
        bool wild = false;              // Phasen in gewürfelter Reihenfolge
    } more = {};
};
const std::vector<FactorySeed>& factorySeeds();

// Harmonie-Teil des Keimlings; den Klang (sound) setzt der Aufrufer.
keimling::Seed makeFactorySeed (const FactorySeed&);

// Klang für Pad und Tasten: aus FactoryScores.h, sonst der aus der Liste.
const char* factoryPadSound (const FactorySeed&);

// Werks-Klang für eine Ebene (0 Bass, 1 Pad, 2 Arpeggio), auf gemeinsame Lautheit gebracht. nullptr = unbekannt.
const Genome* balancedSound (const std::string& name, int layer);

// Lautheit eines Klangs bei einer gehaltenen Note in dB (lautestes Drittel einer Sekunde). Kostet einige ms.
float soundLevel (const Genome&, int note, const std::shared_ptr<const Body>& = nullptr, float cross = 0.0f);
} // namespace km
