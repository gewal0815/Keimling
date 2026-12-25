#pragma once
#include <array>
#include <cmath>

namespace km
{
// Wie ein Gen-Wert (0..1) auf einen echten Parameter abgebildet wird
enum class Map { Lin, Exp, Sq, Step, Bip };

struct GeneDef
{
    const char* key;    // stabiler Schlüssel, wird in Samen-Dateien gespeichert
    const char* name;   // Anzeigename
    int group;          // 0 Oszillatoren, 1 Filter, 2 Hüllkurven, 3 Modulation, 4 Raum & Ausgang
    float init;         // Grundwert beim Start / Zurücksetzen
    Map map;
    float a, b;         // Lin/Exp/Sq: Bereich a..b · Step: Versatz a, Anzahl b · Bip: ±a
    const char* unit;
    bool mutates;       // false: Äste verändern dieses Gen nie
};

enum G
{
    O1W, O1O, O1S, O1F, O1L, O1U, O1D,
    O2W, O2O, O2S, O2F, O2L,
    O3W, O3O, O3S, O3F, O3L,
    SUB, NL, NC, FM,
    F1T, F1C, F1R, F1D, F1K, F1E, F2T, F2C, F2R, F2M,
    AA, AD, AS, AR, FA, FD, FS, FR, MA, MD, MS, MR, MP, MF,
    L1R, L1S, L1P, L1C, L1A, L2R, L2S, L2N, L2W, GL, VEL,
    SP, DR, CH, EM, ET, EF, VO,
    F1S, DFT, VF,   // ab Version 2 angehängt: Indizes oben bleiben gleich
    // ab Version 3: Quelle, Pulsbreite, Falten, Klick, Saite, Stimme
    INS, PW, FO, CK, RS, RD, RB, VW, VV,
    NG
};
inline constexpr int numFirstGenes = INS;   // so viele kannten Dateien, Parameter und Äste vor Version 3
inline constexpr int numSources = 33;       // Platz für 32 Instrumente, damit neue die alten Werte nicht verschieben

inline constexpr int numGenes = NG;
using Genome = std::array<float, NG>;

const std::array<GeneDef, NG>& geneDefs();
Genome initGenome();

inline float mapGene (const GeneDef& g, float v)
{
    switch (g.map)
    {
        case Map::Lin:  return g.a + (g.b - g.a) * v;
        case Map::Exp:  return g.a * std::pow (g.b / g.a, v);
        case Map::Sq:   return g.a + (g.b - g.a) * v * v;
        case Map::Step: return std::round (v * (g.b - 1.0f)) + g.a;
        case Map::Bip:  return (v - 0.5f) * 2.0f * g.a;
    }
    return v;
}

// Umkehrung von mapGene: echter Wert -> Gen-Wert 0..1 (für Presets)
inline float unmapGene (const GeneDef& g, float r)
{
    float v = 0.5f;
    switch (g.map)
    {
        case Map::Lin:  v = (r - g.a) / (g.b - g.a); break;
        case Map::Exp:  v = std::log (r / g.a) / std::log (g.b / g.a); break;
        case Map::Sq:   v = std::sqrt (std::max (0.0f, (r - g.a) / (g.b - g.a))); break;
        case Map::Step: v = (r - g.a) / std::max (1.0f, g.b - 1.0f); break;
        case Map::Bip:  v = r / (2.0f * g.a) + 0.5f; break;
    }
    return v < 0 ? 0 : (v > 1 ? 1 : v);
}

inline float fold01 (float x)
{
    x = std::fmod (x, 2.0f);
    if (x < 0) x += 2.0f;
    return x > 1.0f ? 2.0f - x : x;
}
} // namespace km
