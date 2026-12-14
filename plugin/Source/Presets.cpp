#include "Presets.h"
#include <initializer_list>
#include <utility>
#include <cstring>
#include <algorithm>

namespace km
{
namespace
{
using KV = std::pair<const char*, float>;

// Werte werden als echte Größen angegeben (Hz, Sekunden, Halbtöne, Oktaven, 0..1)
// und mit unmapGene in Gen-Werte umgerechnet.
Preset make (const char* name, const char* cat, std::initializer_list<KV> real)
{
    Preset p { name, cat, initGenome() };
    for (auto& kv : real)
        for (int i = 0; i < NG; ++i)
            if (std::strcmp (geneDefs()[(size_t) i].key, kv.first) == 0)
                p.genes[(size_t) i] = unmapGene (geneDefs()[(size_t) i], kv.second);
    return p;
}
} // namespace

const std::vector<Preset>& factoryPresets()
{
    static const std::vector<Preset> list {
        make ("Init", "Init", {}),

        // ---------- Bass ----------
        make ("Sub-Bass", "Bass", { {"o1w",0}, {"o1o",-1}, {"o1l",0.9f}, {"sub",0.5f}, {"f1c",400}, {"f1r",0.05f}, {"f1e",0},
              {"aa",0.003f}, {"ad",0.3f}, {"as",1}, {"ar",0.08f}, {"sp",0}, {"dft",0.05f}, {"vo",0.75f} }),
        make ("Acid-Bass", "Bass", { {"o1w",2}, {"o1o",-1}, {"f1c",280}, {"f1r",0.78f}, {"f1s",1}, {"f1e",3.5f}, {"fa",0.001f},
              {"fd",0.18f}, {"fs",0}, {"fr",0.1f}, {"aa",0.002f}, {"ad",0.25f}, {"as",0.7f}, {"ar",0.06f}, {"gl",0.06f},
              {"dr",0.35f}, {"sp",0}, {"vf",0.6f} }),
        make ("Reese-Bass", "Bass", { {"o1w",2}, {"o1o",-1}, {"o1u",3}, {"o1d",18}, {"o2w",2}, {"o2o",-1}, {"o2l",0.7f}, {"o2f",9},
              {"f1c",900}, {"f1r",0.2f}, {"f1s",1}, {"f1e",0.5f}, {"as",0.9f}, {"ar",0.12f}, {"ch",0.25f}, {"sp",0.3f}, {"dr",0.2f} }),
        make ("FM-Bass", "Bass", { {"o1w",0}, {"o1o",-1}, {"o2w",0}, {"o2o",-1}, {"o2l",0}, {"fm",0.6f}, {"mf",0.5f}, {"ma",0.001f},
              {"md",0.25f}, {"ms",0.1f}, {"f1c",2500}, {"f1e",0}, {"ad",0.4f}, {"as",0.6f}, {"ar",0.1f}, {"sub",0.3f}, {"sp",0} }),
        make ("Zupf-Bass", "Bass", { {"o1w",2.5f}, {"o1o",-1}, {"f1c",380}, {"f1r",0.3f}, {"f1s",1}, {"f1e",4.5f}, {"vo",0.95f}, {"fd",0.15f}, {"fs",0},
              {"ad",0.45f}, {"as",0}, {"ar",0.15f}, {"sub",0.35f}, {"sp",0.1f} }),
        make ("Wobble-Bass", "Bass", { {"o1w",2}, {"o1o",-1}, {"o2w",3}, {"o2o",-1}, {"o2l",0.5f}, {"f1c",300}, {"f1r",0.55f}, {"f1s",1},
              {"f1e",0}, {"l1r",3}, {"l1s",0}, {"l1c",2.5f}, {"as",1}, {"ar",0.1f}, {"dr",0.4f}, {"sub",0.3f}, {"sp",0.2f} }),

        // ---------- Lead ----------
        make ("Säge-Lead", "Lead", { {"o1w",2}, {"o1u",3}, {"o1d",12}, {"o2w",2}, {"o2f",7}, {"o2l",0.6f}, {"f1c",3500}, {"f1r",0.25f},
              {"f1e",1.5f}, {"fd",0.5f}, {"fs",0.5f}, {"gl",0.04f}, {"l1r",5.5f}, {"l1p",10}, {"em",0.2f}, {"et",330}, {"ef",0.35f}, {"ch",0.2f} }),
        make ("Rechteck-Lead", "Lead", { {"o1w",3}, {"o2w",3}, {"o2o",1}, {"o2l",0.35f}, {"f1c",2800}, {"f1r",0.2f}, {"f1e",1},
              {"as",0.9f}, {"gl",0.05f}, {"l1r",5}, {"l1p",12}, {"em",0.18f}, {"et",280} }),
        make ("Weicher Lead", "Lead", { {"o1w",1}, {"o2w",0}, {"o2o",1}, {"o2l",0.3f}, {"f1c",2000}, {"f1r",0.1f}, {"aa",0.03f},
              {"as",0.85f}, {"ar",0.3f}, {"l1r",5}, {"l1p",15}, {"ch",0.3f}, {"em",0.25f}, {"et",400} }),
        make ("Supersaw", "Lead", { {"o1w",2}, {"o1u",7}, {"o1d",28}, {"sub",0.2f}, {"f1c",5500}, {"f1r",0.1f}, {"f1e",0.5f},
              {"aa",0.005f}, {"as",0.9f}, {"ar",0.35f}, {"sp",0.9f}, {"ch",0.3f}, {"em",0.22f}, {"et",375}, {"ef",0.4f} }),
        make ("FM-Lead", "Lead", { {"o1w",0}, {"o2w",0}, {"o2o",1}, {"o2s",7}, {"o2l",0}, {"fm",0.9f}, {"mf",0.3f}, {"md",0.6f},
              {"ms",0.3f}, {"f1c",6000}, {"as",0.9f}, {"l1r",5.5f}, {"l1p",8}, {"em",0.2f} }),

        // ---------- Pad ----------
        make ("Warmes Pad", "Pad", { {"o1w",2}, {"o1u",4}, {"o1d",14}, {"o2w",1}, {"o2o",-1}, {"o2l",0.4f}, {"f1c",1400}, {"f1r",0.15f},
              {"f1s",1}, {"f1e",1}, {"fa",0.9f}, {"fd",2}, {"fs",0.4f}, {"aa",0.7f}, {"ad",1.5f}, {"as",0.85f}, {"ar",2.2f},
              {"ch",0.45f}, {"em",0.25f}, {"et",450}, {"ef",0.45f}, {"sp",0.8f}, {"l1r",0.3f}, {"l1c",0.4f} }),
        make ("Glas-Pad", "Pad", { {"o1w",0.3f}, {"o2w",0}, {"o2o",1}, {"o2s",7}, {"o2l",0.5f}, {"fm",0.4f}, {"f1c",6000}, {"aa",0.9f},
              {"ad",2}, {"as",0.8f}, {"ar",2.5f}, {"ch",0.5f}, {"em",0.35f}, {"et",600}, {"ef",0.55f}, {"sp",0.8f},
              {"l2r",0.2f}, {"l2n",0.4f} }),
        make ("Dunkles Pad", "Pad", { {"o1w",2}, {"o1u",3}, {"o1d",10}, {"o3w",3}, {"o3o",-1}, {"o3l",0.5f}, {"f1c",600}, {"f1r",0.3f},
              {"f1s",1}, {"aa",1.2f}, {"as",0.9f}, {"ar",3}, {"l1r",0.15f}, {"l1c",0.8f}, {"ch",0.4f}, {"em",0.3f},
              {"et",700}, {"ef",0.5f} }),
        make ("Streicher", "Pad", { {"o1w",2}, {"o1u",5}, {"o1d",16}, {"o2w",2}, {"o2o",1}, {"o2l",0.3f}, {"f1c",2600}, {"f1r",0.05f},
              {"f1e",0.3f}, {"aa",0.35f}, {"ad",1}, {"as",0.9f}, {"ar",0.9f}, {"l1r",5}, {"l1p",6}, {"ch",0.5f}, {"sp",0.9f},
              {"em",0.15f}, {"et",300} }),
        make ("Chor-Pad", "Pad", { {"o1w",2}, {"o1l",0.6f}, {"nl",0.5f}, {"nc",0.3f}, {"f1t",1}, {"f1c",900}, {"f1r",0.6f},
              {"f2t",1}, {"f2c",2400}, {"f2r",0.5f}, {"f2m",0.6f}, {"f1e",0}, {"aa",0.8f}, {"as",0.9f}, {"ar",2},
              {"l1r",0.25f}, {"l1c",0.5f}, {"ch",0.6f}, {"em",0.3f}, {"et",500}, {"vo",0.95f} }),
        make ("Wanderndes Pad", "Pad", { {"o1w",1.5f}, {"o2w",2.5f}, {"o2f",12}, {"o2l",0.6f}, {"f1c",1000}, {"f1r",0.45f}, {"f1s",1},
              {"f1e",0}, {"l1r",0.12f}, {"l1c",2}, {"l2r",0.07f}, {"l2w",0.8f}, {"l2n",0.5f}, {"aa",1.5f}, {"as",0.9f},
              {"ar",3}, {"ch",0.4f}, {"em",0.35f}, {"et",650}, {"ef",0.6f} }),

        // ---------- Keys ----------
        make ("E-Piano", "Keys", { {"o1w",0}, {"o2w",0}, {"o2l",0}, {"fm",0.3f}, {"mf",0.5f}, {"ma",0.001f}, {"md",0.9f}, {"ms",0.05f},
              {"mr",0.3f}, {"f1c",8000}, {"f1e",0}, {"aa",0.002f}, {"ad",2.5f}, {"as",0}, {"ar",0.4f}, {"ch",0.3f},
              {"l1r",4.5f}, {"l1a",0.15f}, {"vf",0.5f} }),
        make ("Orgel", "Keys", { {"o1w",0}, {"o2w",0}, {"o2o",1}, {"o2l",0.6f}, {"o3w",0}, {"o3o",2}, {"o3l",0.4f}, {"sub",0.5f},
              {"f1c",9000}, {"f1e",0}, {"aa",0.005f}, {"as",1}, {"ar",0.05f}, {"ch",0.55f}, {"l1r",6}, {"l1p",4}, {"dft",0.1f} }),
        make ("Clavinet", "Keys", { {"o1w",3}, {"o2w",2}, {"o2l",0.4f}, {"f1t",1}, {"f1c",1500}, {"f1r",0.4f}, {"f1e",2}, {"fd",0.2f},
              {"fs",0.2f}, {"ad",0.6f}, {"as",0}, {"ar",0.08f}, {"vf",0.7f}, {"vo",1} }),
        make ("Sanfte Keys", "Keys", { {"o1w",1}, {"o2w",0}, {"o2o",1}, {"o2l",0.4f}, {"f1c",2400}, {"f1e",1.2f}, {"fd",0.6f}, {"fs",0.2f},
              {"ad",1.8f}, {"as",0}, {"ar",0.5f}, {"ch",0.3f}, {"em",0.15f}, {"vf",0.5f} }),

        // ---------- Pluck ----------
        make ("Pluck", "Pluck", { {"o1w",2}, {"o2w",3}, {"o2f",8}, {"o2l",0.5f}, {"f1c",400}, {"f1r",0.3f}, {"f1s",1}, {"f1e",4.5f}, {"vo",0.85f},
              {"fa",0.001f}, {"fd",0.22f}, {"fs",0}, {"ad",0.5f}, {"as",0}, {"ar",0.3f}, {"em",0.3f}, {"et",375}, {"ef",0.4f}, {"sp",0.6f} }),
        make ("Harfe", "Pluck", { {"o1w",1}, {"o2w",0}, {"o2o",1}, {"o2l",0.4f}, {"f1c",1200}, {"f1e",3}, {"fd",0.3f}, {"fs",0.1f},
              {"ad",1.2f}, {"as",0}, {"ar",1}, {"em",0.2f}, {"et",450}, {"ch",0.2f} }),
        make ("Marimba", "Pluck", { {"o1w",0}, {"o2w",0}, {"o2o",2}, {"o2l",0.3f}, {"fm",0}, {"mf",0.4f}, {"ma",0.001f}, {"md",0.08f},
              {"ms",0}, {"f1c",5000}, {"f1e",0}, {"aa",0.001f}, {"ad",0.45f}, {"as",0}, {"ar",0.4f} }),
        make ("Kalimba", "Pluck", { {"o1w",0}, {"o2w",0}, {"o2o",1}, {"o2s",7}, {"o2l",0}, {"fm",0.2f}, {"mf",0.6f}, {"md",0.12f},
              {"ms",0}, {"f1c",7000}, {"f1e",0}, {"ad",0.9f}, {"as",0}, {"ar",0.6f}, {"em",0.15f} }),
        make ("Arp-Pluck", "Pluck", { {"o1w",2.6f}, {"o1u",2}, {"o1d",10}, {"vo",0.95f}, {"f1c",900}, {"f1r",0.35f}, {"f1s",1}, {"f1e",3.5f},
              {"fd",0.15f}, {"fs",0}, {"ad",0.3f}, {"as",0}, {"ar",0.2f}, {"em",0.35f}, {"et",250}, {"ef",0.45f}, {"sp",0.7f} }),

        // ---------- Glocke ----------
        make ("FM-Glocke", "Glocke", { {"o1w",0}, {"o2w",0}, {"o2o",1}, {"o2s",2}, {"o2l",0}, {"fm",1.5f}, {"mf",0.6f}, {"md",2},
              {"ms",0}, {"f1c",9000}, {"f1e",0}, {"ad",3}, {"as",0}, {"ar",2.5f}, {"em",0.25f}, {"et",500}, {"ef",0.45f} }),
        make ("Röhrenglocke", "Glocke", { {"o1w",0}, {"o2w",0}, {"o2o",1}, {"o2s",5}, {"o2f",20}, {"o2l",0}, {"fm",2.2f}, {"mf",0.4f},
              {"md",3}, {"ms",0}, {"f1c",9000}, {"f1e",0}, {"ad",4}, {"as",0}, {"ar",3}, {"em",0.2f} }),
        make ("Spieluhr", "Glocke", { {"o1w",0}, {"o1o",1}, {"o2w",1}, {"o2o",2}, {"o2l",0.25f}, {"f1c",8000}, {"f1e",0}, {"ad",0.9f},
              {"as",0}, {"ar",0.8f}, {"em",0.3f}, {"et",300} }),

        // ---------- Blech ----------
        make ("Blech", "Blech", { {"o1w",2}, {"o1u",2}, {"o1d",6}, {"f1c",700}, {"f1r",0.1f}, {"f1e",2.2f}, {"fa",0.06f}, {"fd",0.3f},
              {"fs",0.6f}, {"aa",0.03f}, {"as",0.9f}, {"ar",0.15f}, {"l1r",5}, {"l1p",6}, {"dr",0.15f} }),
        make ("Synth-Brass", "Blech", { {"o1w",2}, {"o2w",2}, {"o2f",10}, {"o2l",0.8f}, {"f1c",500}, {"f1s",1}, {"f1r",0.2f}, {"f1e",3},
              {"fa",0.02f}, {"fd",0.6f}, {"fs",0.4f}, {"aa",0.01f}, {"as",0.85f}, {"ar",0.3f}, {"ch",0.2f}, {"em",0.15f} }),

        // ---------- FX ----------
        make ("Sweep", "FX", { {"o1l",0}, {"nl",1}, {"nc",1}, {"f1t",1}, {"f1c",400}, {"f1r",0.7f}, {"f1e",0}, {"l1r",0.1f}, {"l1s",2},
              {"l1c",3.5f}, {"aa",0.5f}, {"as",1}, {"ar",2}, {"vo",1}, {"em",0.4f}, {"et",500}, {"ef",0.6f}, {"sp",1} }),
        make ("Wind", "FX", { {"o1l",0}, {"nl",0.9f}, {"nc",0.6f}, {"f1t",1}, {"f1c",800}, {"f1r",0.75f}, {"f1e",0}, {"l1r",0.2f},
              {"l1s",4}, {"l1c",1.5f}, {"aa",1}, {"as",1}, {"ar",2}, {"sp",1}, {"ch",0.5f}, {"vo",0.95f} }),
        make ("Laser", "FX", { {"o1w",2}, {"mp",24}, {"ma",0.001f}, {"md",0.15f}, {"ms",0}, {"f1c",3000}, {"f1e",0}, {"ad",0.3f},
              {"as",0}, {"ar",0.2f}, {"em",0.4f}, {"et",180}, {"ef",0.5f} }),
        make ("Riser", "FX", { {"o1w",2}, {"o1u",5}, {"o1d",25}, {"nl",0.3f}, {"mp",-24}, {"ma",0.001f}, {"md",4}, {"ms",0},
              {"f1c",600}, {"f1e",3}, {"fa",4}, {"fs",1}, {"aa",3}, {"as",1}, {"ar",1}, {"em",0.3f} }),
        make ("Tropfen", "FX", { {"o1w",0}, {"mp",12}, {"ma",0.001f}, {"md",0.05f}, {"ms",0}, {"f1e",0}, {"ad",0.25f}, {"as",0},
              {"ar",0.2f}, {"em",0.35f}, {"et",230}, {"ef",0.5f} }),
    };
    return list;
}

std::vector<std::string> presetCategories()
{
    std::vector<std::string> c;
    for (auto& p : factoryPresets())
        if (std::find (c.begin(), c.end(), p.category) == c.end()) c.push_back (p.category);
    return c;
}
} // namespace km
