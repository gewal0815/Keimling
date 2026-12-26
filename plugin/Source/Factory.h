#pragma once

#include "Sampled.h"
#include <memory>
#include "Genes.h"
#include <keimling/seed/Seed.h>
#include <array>
#include <string>
#include <vector>

namespace km
{
// Fertige Keimlinge zum Losspielen. Jeder besteht nur aus Instrumenten von workingSounds(), seine Spuren laufen über
// accord::settle(), und eine hörende KI hat ihn abgenommen, bevor er in die Liste kam (docs/plugin.md).
struct FactorySeed
{
    const char* name;
    const char* style;                  // Kategorie für den Browser
    int key;                            // 0 = C
    keimling::ScaleType scale;
    const char* progression;            // Kürzel aus keimling::progressions()
    int bars;
    float bpm;
    float colour;                       // 0..1: Dreiklänge bis Vierklänge und mehr
    std::array<const char*, 5> sounds;  // Bass, Fläche (auch DNA des Slots), Arpeggio, Harmonie, Melodie; leer = spielt nicht mit
    std::array<const char*, 4> steps;   // Sequenzen für Bass, Fläche, Arpeggio, Melodie
    std::array<const char*, 4> kit;     // Kick, Hi-Hat, Shaker, Clap; leer = nicht dabei
    float busy;                         // 0..1, wie viel gespielt wird
    char form;                          // Länge der Phasen: s kurz, n normal, l lang, w weit und gleichmäßig
    uint64_t dice;
};
const std::vector<FactorySeed>& factorySeeds();

// Harmonie-Teil des Keimlings; den Klang (Fläche) setzt der Aufrufer.
keimling::Seed makeFactorySeed (const FactorySeed&);

// Werks-Klang für eine Ebene (0 Bass, 1 Pad, 2 Arpeggio), auf gemeinsame Lautheit gebracht. nullptr = unbekannt.
const Genome* balancedSound (const std::string& name, int layer);

// Bringt einen Klang in die Spur (0 Bass, 1 Fläche, 2 Arpeggio und Melodie): Einsatz ohne Verzögerung, Ausklang vor dem
// nächsten Akkord, Echo im Tempo. `drums`: mit Schlagzeug gelten engere Grenzen. Auch für den Audio-Thread.
void fitLane (Genome&, int layer, double bpm, bool drums);

// Instrumente, die in jedem Stück funktionieren: gestimmt, sofort da, gleich laut. InstrumentTests misst jedes nach.
enum class Role { Bass, Pad, Keys, Harmony, Pluck, Lead };
const std::vector<const char*>& workingSounds (Role);
Role roleOfLane (int lane);
// Einer davon nach Würfel, aber nicht `except`.
std::string workingSound (Role, uint64_t dice, const std::string& except = {});

// Lautheit eines Klangs bei einer gehaltenen Note in dB (lautestes Drittel einer Sekunde). Kostet einige ms.
float soundLevel (const Genome&, int note, const std::shared_ptr<const Body>& = nullptr, float cross = 0.0f);
} // namespace km
