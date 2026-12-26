#include "Ideas.h"

namespace km
{
const std::vector<Idea>& ideas()
{
    static const std::vector<Idea> list {
        // ---------- EDM ----------
        { "Vorhalt löst sich", "EDM", { { 0, 'c', 0, 1 }, { 8, 'c', 0, 0 } } },
        { "Greift vor", "EDM", { { 0, 'c', 0, 0 }, { 12, 'n', 0, 0 } } },
        { "Festival 3-3-2", "EDM", { { 0, 'c', 0, 0 }, { 6, 'c', 2, 0 }, { 12, 'n', -1, 0 } } },
        { "Drop-Treppe", "EDM", { { 0, 'c', 0, 0 }, { 4, 'c', 1, 0 }, { 8, 'c', 2, 0 }, { 12, 'c', 3, 0 } } },
        { "Zwei Stufen hoch", "EDM", { { 0, 'n', -2, 0 }, { 8, 'n', -1, 0 } } },
        { "Parallele", "EDM", { { 0, 'c', 0, 0 }, { 8, 'c', 5, 0 } } },
        { "Fanfare", "EDM", { { 0, 'c', 0, 0 }, { 6, 'c', 4, 0 }, { 10, 'c', 0, 0 }, { 12, 'n', 4, 0 } } },
        { "Offen und breit", "EDM", { { 0, 'c', 0, 1 }, { 8, 'n', 4, 1 } } },
        // ---------- Elektronisch ----------
        { "Tiefe Nonen", "Elektronisch", { { 0, 'c', 0, 3 }, { 10, 'c', 3, 2 } } },
        { "Dub-Echo", "Elektronisch", { { 0, 'c', 0, 2 }, { 6, 'c', 2, 2 } } },
        { "Schwebend", "Elektronisch", { { 0, 'c', 0, 1 }, { 8, 'c', 3, 1 } } },
        { "Halbe Drehung", "Elektronisch", { { 0, 'c', 0, 2 }, { 8, 'c', 5, 2 } } },
        { "Kurze Reibung", "Elektronisch", { { 0, 'c', 0, 0 }, { 14, 'n', 1, 0 } } },
        { "Fallende Quinten", "Elektronisch", { { 0, 'n', 1, 2 }, { 8, 'n', 4, 2 } } },
        { "Maschine", "Elektronisch", { { 0, 'c', 0, 0 }, { 3, 'c', 2, 0 }, { 6, 'c', 0, 0 }, { 11, 'c', 5, 0 } } },
        // ---------- Trance ----------
        { "Aufstieg", "Trance", { { 0, 'c', 0, 0 }, { 8, 'c', 2, 0 }, { 12, 'c', 4, 0 } } },
        { "Sehnsucht", "Trance", { { 0, 'c', 0, 1 }, { 4, 'c', 0, 0 }, { 12, 'n', 3, 0 } } },
        { "Sechs, sieben, eins", "Trance", { { 0, 'a', 5, 0 }, { 8, 'a', 6, 0 } } },
        { "Rollender Bass", "Trance", { { 0, 'c', 0, 0 }, { 8, 'c', 4, 0 }, { 14, 'n', -1, 0 } } },
        // ---------- House ----------
        { "Garage-Stich", "House", { { 0, 'c', 0, 2 }, { 6, 'c', 3, 2 }, { 12, 'n', 4, 2 } } },
        { "Orgel-Pendel", "House", { { 0, 'c', 0, 2 }, { 8, 'c', 3, 0 } } },
        { "Soulful Zwei-Fünf", "House", { { 0, 'n', 1, 3 }, { 8, 'n', 4, 2 } } },
        // ---------- Future ----------
        { "Future-Welle", "Future Bass", { { 0, 'c', 0, 3 }, { 6, 'c', 1, 2 }, { 12, 'c', 2, 2 } } },
        { "Süßer Vorhalt", "Future Bass", { { 0, 'c', 0, 3 }, { 8, 'n', 4, 1 }, { 12, 'n', 4, 0 } } },
        // ---------- Schlicht ----------
        { "Ganzer Takt", "Schlicht", { { 0, 'c', 0, 0 } } },
        { "Ganzer Takt, weich", "Schlicht", { { 0, 'c', 0, 2 } } },
    };
    return list;
}

std::vector<keimling::FixedChord> resolve (const Idea& idea, int bar, int degree, int nextDegree, int keyPc, keimling::ScaleType scale)
{
    using namespace keimling;
    static const ChordGenerator* gens[12][int (ScaleType::Count)] = {};   // message thread only
    auto*& gen = gens[keyPc][int (scale)];
    if (gen == nullptr) gen = new ChordGenerator (keyPc, scale);          // kept, a few kB each
    std::vector<FixedChord> out;
    for (const auto& s : idea.steps)
    {
        const int d = (((s.from == 'c' ? degree : s.from == 'n' ? nextDegree : 0) + s.shift) % 7 + 7) % 7;
        if (! detail::plainDegree (scale, d)) return {};
        int best = -1, cost = 100;
        for (const auto& c : gen->playableChords())
        {
            if (c.degree != d) continue;
            const auto& t = chordTypes()[size_t (c.typeIndex)];
            const std::string x = t.suffix;
            const bool sus = x.rfind ("sus", 0) == 0, plain = t.intervals.size() == 3 && ! sus && (t.intervals[1] == 3 || t.intervals[1] == 4);
            const bool seventh = x == "7" || x == "m7" || x == "maj7", ninth = x.find ("9") != std::string::npos;
            const int is = plain ? 0 : sus ? 1 : seventh ? 2 : ninth ? 3 : -1;
            // The wanted colour, or the next plainer one this degree has.
            const int k = is < 0 ? 50 : is == s.colour ? 0 : is == 0 ? 3 : is < s.colour && is != 1 ? 2 : 10;
            if (k < cost) { cost = k; best = c.typeIndex; }
        }
        if (best < 0 || (! out.empty() && out.back().degree == d && out.back().typeIndex == best)) return {};
        out.push_back ({ bar, s.pos, d, best });
    }
    return out;
}
} // namespace km
