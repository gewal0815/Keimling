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

Seed makeInitSeed()
{
    Seed s;
    s.uuid = juce::Uuid().toDashedString();
    s.name = "Neuer Samen";
    s.genes = initGenome();
    s.branchSeed = (juce::uint32) juce::Random::getSystemRandom().nextInt (0x7fffffff) + 1u;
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
        for (int k = 0; k < NG; ++k)
        {
            float v = r.next() < 0.5f ? r.gauss() * 0.6f : r.gauss() * 0.1f;
            if (! geneDefs()[(size_t) k].mutates) v = 0;
            b.d[(size_t) k] = v;
            h += v * (float) (k + 1);
        }
        b.hue = std::fmod (std::fmod (h * 57.0f, 360.0f) + 360.0f, 360.0f);
    }
    return br;
}

Genome patchAt (const Genome& genes, const std::array<bool, NG>& locks, const Branches& br, int branch, float t)
{
    if (branch < 0 || branch >= numBranches) return genes;
    t = juce::jlimit (0.0f, 1.0f, t);
    const float k = std::pow (t, 1.5f) * 1.3f;
    Genome out = genes;
    for (int i = 0; i < NG; ++i)
        if (! locks[(size_t) i])
            out[(size_t) i] = fold01 (genes[(size_t) i] + br[(size_t) branch].d[(size_t) i] * k);
    return out;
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
