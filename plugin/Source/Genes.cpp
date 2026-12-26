#include "Genes.h"

namespace km
{
const std::array<GeneDef, NG>& geneDefs()
{
    static const std::array<GeneDef, NG> d {{
        { "o1w", "Osz 1 Welle",          0, 0.667f, Map::Lin,  0, 3,      "wave", true },
        { "o1o", "Osz 1 Oktave",         0, 0.5f,   Map::Step, -2, 5,     "okt",  true },
        { "o1s", "Osz 1 Halbton",        0, 0.5f,   Map::Step, -12, 25,   "st",   true },
        { "o1f", "Osz 1 Fein",           0, 0.5f,   Map::Bip,  50, 0,     "ct",   true },
        { "o1l", "Osz 1 Pegel",          0, 0.8f,   Map::Lin,  0, 1,      "%",    true },
        { "o1u", "Osz 1 Unison",         0, 0.0f,   Map::Step, 1, 7,      "x",    true },
        { "o1d", "Unison-Verstimmung",   0, 0.3f,   Map::Sq,   0, 50,     "ct",   true },
        { "o2w", "Osz 2 Welle",          0, 0.667f, Map::Lin,  0, 3,      "wave", true },
        { "o2o", "Osz 2 Oktave",         0, 0.5f,   Map::Step, -2, 5,     "okt",  true },
        { "o2s", "Osz 2 Halbton",        0, 0.5f,   Map::Step, -12, 25,   "st",   true },
        { "o2f", "Osz 2 Fein",           0, 0.56f,  Map::Bip,  50, 0,     "ct",   true },
        { "o2l", "Osz 2 Pegel",          0, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "o3w", "Osz 3 Welle",          0, 1.0f,   Map::Lin,  0, 3,      "wave", true },
        { "o3o", "Osz 3 Oktave",         0, 0.25f,  Map::Step, -2, 5,     "okt",  true },
        { "o3s", "Osz 3 Halbton",        0, 0.5f,   Map::Step, -12, 25,   "st",   true },
        { "o3f", "Osz 3 Fein",           0, 0.5f,   Map::Bip,  50, 0,     "ct",   true },
        { "o3l", "Osz 3 Pegel",          0, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "sub", "Sub-Oszillator",       0, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "nl",  "Rauschen",             0, 0.0f,   Map::Sq,   0, 1,      "%",    true },
        { "nc",  "Rauschfarbe",          0, 0.7f,   Map::Lin,  0, 1,      "%",    true },
        { "fm",  "FM Osz 2 → 1",         0, 0.0f,   Map::Sq,   0, 8,      "x",    true },

        { "f1t", "Filter 1 Typ",         1, 0.0f,   Map::Step, 0, 3,      "ftyp", true },
        { "f1c", "Filter 1 Frequenz",    1, 0.75f,  Map::Exp,  30, 18000, "Hz",   true },
        { "f1r", "Filter 1 Resonanz",    1, 0.15f,  Map::Lin,  0, 1,      "%",    true },
        { "f1d", "Filter 1 Drive",       1, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "f1k", "Keytracking",          1, 0.5f,   Map::Lin,  0, 1,      "%",    true },
        { "f1e", "Filter-Hüllkurve",     1, 0.6f,   Map::Bip,  6, 0,      "okt",  true },
        { "f2t", "Filter 2 Typ",         1, 0.0f,   Map::Step, 0, 3,      "ftyp", true },
        { "f2c", "Filter 2 Frequenz",    1, 1.0f,   Map::Exp,  30, 18000, "Hz",   true },
        { "f2r", "Filter 2 Resonanz",    1, 0.1f,   Map::Lin,  0, 1,      "%",    true },
        { "f2m", "Filter 2 Anteil",      1, 0.0f,   Map::Lin,  0, 1,      "%",    true },

        { "aa",  "Lautstärke Anschlag",  2, 0.02f,  Map::Sq,   0.001f, 5, "s",    true },
        { "ad",  "Lautstärke Abklingen", 2, 0.3f,   Map::Sq,   0.005f, 5, "s",    true },
        { "as",  "Lautstärke Halten",    2, 0.8f,   Map::Lin,  0, 1,      "%",    true },
        { "ar",  "Lautstärke Ausklingen",2, 0.2f,   Map::Sq,   0.005f, 6, "s",    true },
        { "fa",  "Filter Anschlag",      2, 0.02f,  Map::Sq,   0.001f, 5, "s",    true },
        { "fd",  "Filter Abklingen",     2, 0.35f,  Map::Sq,   0.005f, 5, "s",    true },
        { "fs",  "Filter Halten",        2, 0.3f,   Map::Lin,  0, 1,      "%",    true },
        { "fr",  "Filter Ausklingen",    2, 0.3f,   Map::Sq,   0.005f, 6, "s",    true },
        { "ma",  "Mod Anschlag",         2, 0.0f,   Map::Sq,   0.001f, 5, "s",    true },
        { "md",  "Mod Abklingen",        2, 0.3f,   Map::Sq,   0.005f, 5, "s",    true },
        { "ms",  "Mod Halten",           2, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "mr",  "Mod Ausklingen",       2, 0.2f,   Map::Sq,   0.005f, 6, "s",    true },
        { "mp",  "Mod → Tonhöhe",        2, 0.5f,   Map::Bip,  24, 0,     "st",   true },
        { "mf",  "Mod → FM",             2, 0.0f,   Map::Lin,  0, 1,      "%",    true },

        { "l1r", "LFO 1 Tempo",          3, 0.4f,   Map::Exp,  0.05f, 20, "Hz",   true },
        { "l1s", "LFO 1 Form",           3, 0.0f,   Map::Step, 0, 5,      "lfo",  true },
        { "l1p", "LFO 1 → Tonhöhe",      3, 0.0f,   Map::Sq,   0, 100,    "ct",   true },
        { "l1c", "LFO 1 → Filter",       3, 0.0f,   Map::Sq,   0, 4,      "okt",  true },
        { "l1a", "LFO 1 → Lautstärke",   3, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "l2r", "LFO 2 Tempo",          3, 0.3f,   Map::Exp,  0.05f, 20, "Hz",   true },
        { "l2s", "LFO 2 Form",           3, 0.0f,   Map::Step, 0, 5,      "lfo",  true },
        { "l2n", "LFO 2 → Panorama",     3, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "l2w", "LFO 2 → Welle 1",      3, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "gl",  "Glide",                3, 0.0f,   Map::Sq,   0, 1,      "s",    true },
        { "vel", "Anschlagdynamik",      3, 0.7f,   Map::Lin,  0, 1,      "%",    true },

        { "sp",  "Stereobreite",         4, 0.5f,   Map::Lin,  0, 1,      "%",    true },
        { "dr",  "Sättigung",            4, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "ch",  "Chorus",               4, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "em",  "Echo-Anteil",          4, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "et",  "Echo-Zeit",            4, 0.35f,  Map::Exp,  20, 1500,  "ms",   true },
        { "ef",  "Echo-Rückkopplung",    4, 0.4f,   Map::Lin,  0, 0.95f,  "%",    true },
        { "vo",  "Lautstärke",           4, 0.7f,   Map::Lin,  0, 1,      "%",    false },
        { "f1s", "Filter 1 Steilheit",   1, 0.0f,   Map::Step, 0, 2,      "slope", true },
        { "dft", "Analog-Drift",         0, 0.15f,  Map::Lin,  0, 1,      "%",    true },
        { "vf",  "Anschlag → Filter",    1, 0.25f,  Map::Lin,  0, 1,      "%",    true },

        { "ins", "Quelle",               0, 0.0f,   Map::Step, 0, numSources, "inst", false },
        { "pw",  "Pulsbreite",           0, 0.5f,   Map::Lin,  0.05f, 0.95f, "%", true },
        { "fo",  "Wellenfalter",         0, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "ck",  "Anschlag-Klick",       0, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "rs",  "Saite",                0, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "rd",  "Saite Ausklang",       0, 0.6f,   Map::Exp,  0.05f, 10, "s",    true },
        { "rb",  "Saite Helligkeit",     0, 0.6f,   Map::Lin,  0, 1,      "%",    true },
        { "vw",  "Stimme",               1, 0.0f,   Map::Lin,  0, 1,      "%",    true },
        { "vv",  "Vokal",                1, 0.0f,   Map::Lin,  0, 4,      "vokal", true },
    }};
    return d;
}

Genome initGenome()
{
    Genome g {};
    for (int i = 0; i < NG; ++i)
        g[(size_t) i] = geneDefs()[(size_t) i].init;
    return g;
}
} // namespace km
