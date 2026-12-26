#include "SoundSeed.h"

namespace km
{
namespace
{
struct Mulberry
{
    juce::uint32 s;
    float next()
    {
        s += 0x6D2B79F5u;
        juce::uint32 t = s;
        t = (t ^ (t >> 15)) * (1u | t);
        t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
        return (float) ((t ^ (t >> 14)) / 4294967296.0);
    }
    float gauss()
    {
        auto u = next(), v = next();
        return std::sqrt (-2.0f * std::log (u + 1e-9f)) * std::cos (juce::MathConstants<float>::twoPi * v);
    }
};
} // namespace

juce::uint32 newBranchSeed()
{
    return ((juce::uint32) juce::Random::getSystemRandom().nextInt (0x7ffffffe) + 1u) | newBranches;
}

Seed makeInitSeed()
{
    Seed s;
    s.uuid = juce::Uuid().toDashedString();
    s.name = "Neuer Samen";
    s.genes = initGenome();
    s.branchSeed = newBranchSeed();
    return s;
}

Branches makeBranches (juce::uint32 branchSeed)
{
    Mulberry r { branchSeed };
    Branches br;
    const auto pi = juce::MathConstants<float>::pi;
    for (int i = 0; i < numBranches; ++i)
    {
        auto& b = br[(size_t) i];
        b.a0 = (float) i * 2.0f * pi / numBranches + (r.next() - 0.5f) * 0.5f - pi / 2;
        b.curl = (r.next() - 0.5f) * 1.4f;
        b.ph = r.next() * 6.0f;
        float h = 0;
        for (int k = 0; k < numFirstGenes; ++k)
        {
            float v = r.next() < 0.5f ? r.gauss() * 0.6f : r.gauss() * 0.1f;
            if (! geneDefs()[(size_t) k].mutates) v = 0;
            b.d[(size_t) k] = v;
            h += v * (float) (k + 1);
        }
        // The later genes have their own dice, and only seeds that were made with them grow into them:
        // branches of older seeds stay exactly what they were.
        Mulberry later { branchSeed * 31u + (juce::uint32) i };
        for (int k = numFirstGenes; k < NG; ++k)
        {
            const float v = later.next() < 0.4f ? later.gauss() * 0.4f : 0.0f;
            b.d[(size_t) k] = (branchSeed & newBranches) != 0 && geneDefs()[(size_t) k].mutates ? v : 0.0f;
        }
        b.hue = std::fmod (std::fmod (h * 57.0f, 360.0f) + 360.0f, 360.0f);
    }
    return br;
}

Genome patchAt (const Genome& genes, const std::array<bool, NG>& locks, const Branches& br, int branch, float t)
{
    if (branch < 0 || branch >= numBranches || t <= 0.0f) return genes;
    t = juce::jlimit (0.0f, 1.0f, t);
    const float k = std::pow (t, 1.5f) * 1.3f;
    Genome out = genes;
    for (int i = 0; i < NG; ++i)
        if (! locks[(size_t) i])
            out[(size_t) i] = fold01 (genes[(size_t) i] + br[(size_t) branch].d[(size_t) i] * k);
    return inTune (genes, out, locks);
}

Genome inTune (const Genome& base, const Genome& changed, const std::array<bool, NG>& locks)
{
    Genome g = changed;
    const auto& d = geneDefs();
    auto real = [&] (const Genome& x, int i) { return mapGene (d[(size_t) i], x[(size_t) i]); };
    auto put = [&] (int i, float value) { g[(size_t) i] = unmapGene (d[(size_t) i], value); };
    auto most = [&] (int i, float value) { g[(size_t) i] = std::min (g[(size_t) i], std::max (base[(size_t) i], unmapGene (d[(size_t) i], value))); };
    auto least = [&] (int i, float value) { g[(size_t) i] = std::max (g[(size_t) i], std::min (base[(size_t) i], unmapGene (d[(size_t) i], value))); };

    // Pitch: osc 1 plays the note, the others the same, an octave or a fifth above.
    g[O1S] = base[O1S];
    g[MP] = base[MP];
    const float oct = juce::jlimit (real (base, O1O), real (base, O1O) + 1.0f, real (g, O1O));
    put (O1O, oct);
    for (const int o : { O2O, O3O })      // at most an octave below, or it turns to mud
        put (o, juce::jlimit (std::min (oct - 1.0f, real (base, o)), std::max (oct + 2.0f, real (base, o)), real (g, o)));
    for (const int o : { O2S, O3S })
    {
        const float now = real (g, o);
        if (now == real (base, o)) continue;
        const float root = real (g, O1S);
        float best = root;
        for (const float step : { 0.0f, 7.0f, 12.0f })
            if (std::abs (root + step) <= 12.0f && std::abs (root + step - now) < std::abs (best - now)) best = root + step;
        put (o, best);
        if (best - root == 7.0f) { most (o == O2S ? O2L : O3L, 0.4f); most (FM, 0.4f); }
    }
    for (const int f : { O1F, O2F, O3F }) g[(size_t) f] = juce::jlimit (base[(size_t) f] - 0.09f, base[(size_t) f] + 0.09f, g[(size_t) f]);   // 9 cents
    g[O1F] = base[O1F];
    most (O1D, 26.0f);
    most (L1P, 18.0f);
    most (GL, 0.05f);
    most (DFT, 0.5f);
    most (FM, 1.4f);
    most (MF, 0.35f);
    most (FO, 0.45f);
    most (CK, 0.6f);
    most (RS, 0.75f);
    most (VW, 0.7f);
    g[INS] = base[INS];
    g[PW] = juce::jlimit (std::min (0.12f, base[PW]), std::max (0.88f, base[PW]), g[PW]);

    // The tone has to come through.
    least (O1L, 0.45f);
    most (NL, 0.16f);
    most (O2L, 0.8f);
    most (O3L, 0.7f);
    auto open = [&] (int type, int freq, int res, bool on)
    {
        const int t = (int) real (g, type);
        const bool same = t == (int) real (base, type);     // a filter of its own may stand where it stands
        auto range = [&] (float lo, float hi)
        {
            const float f = real (g, freq), own = real (base, freq);
            put (freq, juce::jlimit (same ? std::min (lo, own) : lo, same ? std::max (hi, own) : hi, f));
        };
        if (! on) return;
        if (t == 0) range (320.0f, 18000.0f);               // low-pass
        else if (t == 1) { range (250.0f, 1300.0f); most (res, 0.45f); }   // band-pass
        else range (30.0f, 220.0f);                         // high-pass
        most (res, 0.75f);
    };
    open (F1T, F1C, F1R, true);
    open (F2T, F2C, F2R, real (g, F2M) > 0.05f);
    const int t1 = (int) real (g, F1T);
    least (F1E, t1 == 0 ? -0.5f : 0.0f);
    if (t1 != 0) most (F1E, 1.0f);
    most (AA, 1.0f);
    most (L1A, 0.6f);
    most (L1C, 1.6f);
    for (size_t i = 0; i < g.size(); ++i)
        if (locks[i]) g[i] = base[i];
    return g;
}

bool isValidUuid (const juce::String& u)
{
    return u.length() == 36 && u.containsOnly ("0123456789abcdefABCDEF-");
}

juce::var seedToVar (const Seed& s)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("format", "keimling-sound");
    o->setProperty ("version", 1);
    o->setProperty ("uuid", s.uuid);
    o->setProperty ("name", s.name);
    o->setProperty ("branchSeed", (juce::int64) s.branchSeed);
    auto* g = new juce::DynamicObject();
    juce::Array<juce::var> locks;
    for (int i = 0; i < NG; ++i)
    {
        g->setProperty (geneDefs()[(size_t) i].key, s.genes[(size_t) i]);
        if (s.locks[(size_t) i]) locks.add (geneDefs()[(size_t) i].key);
    }
    o->setProperty ("genes", juce::var (g));
    o->setProperty ("locks", locks);
    if (s.song.isNotEmpty())
    {
        o->setProperty ("song", s.song);
        juce::Array<juce::var> list;
        for (auto& a : s.ast)
        {
            auto* x = new juce::DynamicObject();
            x->setProperty ("snippet", a.snippet);
            x->setProperty ("t", a.t);
            x->setProperty ("level", a.level);
            x->setProperty ("on", a.on);
            list.add (juce::var (x));
        }
        o->setProperty ("ast", list);
    }
    return juce::var (o);
}

bool seedFromVar (const juce::var& v, Seed& s)
{
    // "keimling-seed" with a "genes" object: sound seeds saved before the merge.
    const auto fmt = v["format"].toString();
    if (! v.isObject() || ! (fmt == "keimling-sound" || (fmt == "keimling-seed" && v["genes"].isObject()))) return false;
    Seed n;
    n.uuid = isValidUuid (v["uuid"].toString()) ? v["uuid"].toString().toLowerCase() : juce::Uuid().toDashedString();
    n.name = v["name"].toString().substring (0, 80);
    if (n.name.isEmpty()) n.name = "Samen";
    n.branchSeed = (juce::uint32) (juce::int64) v["branchSeed"];
    if (n.branchSeed == 0) n.branchSeed = 12345;
    auto genes = v["genes"];
    for (int i = 0; i < NG; ++i)
    {
        auto gv = genes[geneDefs()[(size_t) i].key];
        if (! gv.isVoid()) n.genes[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) (double) gv);
    }
    if (auto* arr = v["locks"].getArray())
        for (auto& k : *arr)
            for (int i = 0; i < NG; ++i)
                if (k.toString() == geneDefs()[(size_t) i].key) n.locks[(size_t) i] = true;
    if (const auto song = v["song"].toString(); isValidUuid (song))
    {
        n.song = song.toLowerCase();
        for (int i = 0; i < numBranches; ++i)
        {
            const auto x = v["ast"][i];
            if (! x.isObject()) continue;
            auto& a = n.ast[(size_t) i];
            a.snippet = x["snippet"].toString().substring (0, 40);
            a.t = juce::jlimit (0.0f, 1.0f, (float) (double) x["t"]);
            a.level = juce::jlimit (0.0f, 1.0f, (float) (double) x["level"]);
            a.on = (bool) x["on"];
        }
    }
    s = n;
    return true;
}

void History::push (const Seed& s)
{
    undos.push_back (s);
    while ((int) undos.size() > cap) undos.pop_front();
    redos.clear();
}

bool History::undo (Seed& current)
{
    if (undos.empty()) return false;
    redos.push_back (current);
    while ((int) redos.size() > cap) redos.pop_front();
    current = undos.back();
    undos.pop_back();
    return true;
}

bool History::redo (Seed& current)
{
    if (redos.empty()) return false;
    undos.push_back (current);
    while ((int) undos.size() > cap) undos.pop_front();
    current = redos.back();
    redos.pop_back();
    return true;
}

void History::setCapacity (int n)
{
    cap = juce::jlimit (3, 100, n);
    while ((int) undos.size() > cap) undos.pop_front();
    while ((int) redos.size() > cap) redos.pop_front();
}

SeedLibrary::SeedLibrary (juce::File folder) : dir (std::move (folder)) {}

juce::File SeedLibrary::defaultFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Keimling").getChildFile ("Klaenge");  // [ANNAHME] folder name
}

juce::Array<juce::var> SeedLibrary::list() const
{
    juce::Array<juce::var> out;
    for (auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        Seed s;
        if (! seedFromVar (juce::JSON::parse (f), s)) continue;
        auto* o = new juce::DynamicObject();
        o->setProperty ("uuid", s.uuid);
        o->setProperty ("name", s.name);
        o->setProperty ("modified", f.getLastModificationTime().toMilliseconds());
        out.add (juce::var (o));
    }
    std::sort (out.begin(), out.end(), [] (const juce::var& a, const juce::var& b)
               { return (juce::int64) a["modified"] > (juce::int64) b["modified"]; });
    return out;
}

bool SeedLibrary::save (const Seed& s) const
{
    if (! isValidUuid (s.uuid) || ! dir.createDirectory()) return false;
    return fileFor (s.uuid).replaceWithText (juce::JSON::toString (seedToVar (s)));
}

bool SeedLibrary::load (const juce::String& uuid, Seed& s) const
{
    if (! isValidUuid (uuid)) return false;
    auto f = fileFor (uuid.toLowerCase());
    if (! f.existsAsFile()) return false;
    return seedFromVar (juce::JSON::parse (f), s);
}

bool SeedLibrary::remove (const juce::String& uuid) const
{
    if (! isValidUuid (uuid)) return false;
    return fileFor (uuid.toLowerCase()).deleteFile();
}
} // namespace km
