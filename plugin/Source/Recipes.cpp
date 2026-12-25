#include "Recipes.h"

#include <keimling/seed/Uuid.h>
#include <mutex>

namespace recipe
{
using namespace keimling;

const std::vector<Factory>& factory()
{
    static const char *const edm = "EDM", *const el = "Elektronisch", *const tr = "Trance", *const ho = "House", *const te = "Techno",
                     *const fu = "Future Bass und Melodic", *const db = "Drum and Bass, Dubstep", *const sy = "Synthwave und Ambient", *const po = "Pop und Jazz";
    // Pad: 0 Off-Beat, 1 Viertel, 2 Achtel, 3 gehalten, 4 Halbe, 5 Charleston, 6 3-3-2.  Bass: 0 Off-Beat, 1 Oktaven, 2 schlicht, 3 laufend, 4 3-3-2.
    static const std::vector<Factory> list {
        { "Festival-Drop",        edm, "festival",    8,  0.35f, "1/16", 6, 0, 1, 2, 0.40f, 0.10f, 0.50f, 0.0f },
        { "Große Bühne",          edm, "popminor",    2,  0.80f, "1/16", 1, 0, 1, 1, 0.40f, 0.10f, 0.45f, 0.0f },
        { "Hymne",                edm, "epic",        4,  0.40f, "1/8",  4, 0, 1, 1, 0.45f, 0.15f, 0.55f, 0.0f },
        { "Akkord-Gewitter",      edm, "future",      16, 0.45f, "1/16", 2, 4, 1, 2, 0.30f, 0.20f, 0.65f, 0.0f },
        { "Tropisch",             edm, "pop",         8,  0.40f, "1/16", 6, 4, 0, 2, 0.45f, 0.40f, 0.40f, 0.05f },
        { "Fließband",            el,  "minorlift",   4,  0.60f, "1/16", 0, 1, 1, 1, 0.35f, 0.30f, 0.55f, 0.0f },
        { "Nervennetz",           el,  "dna",         16, 0.35f, "1/16", 5, 2, 1, 0, 0.35f, 0.60f, 0.70f, 0.0f },
        { "Garage-Schritt",       el,  "jazz",        8,  0.55f, "1/16", 5, 4, 1, 0, 0.40f, 0.70f, 0.55f, 0.2f },
        { "Langsamer Strom",      el,  "progressive", 2,  0.60f, "1/8",  3, 2, 0, 0, 0.60f, 0.70f, 0.45f, 0.0f },
        { "Triolenfeld",          el,  "epic",        4,  0.50f, "1/8T", 4, 2, 2, 1, 0.50f, 0.40f, 0.50f, 0.0f },
        { "Uplifting",            tr,  "uplifting",   4,  0.35f, "1/16", 0, 0, 1, 1, 0.45f, 0.10f, 0.50f, 0.0f },
        { "Rollender Trance",     tr,  "trance",      2,  0.70f, "1/16", 0, 0, 1, 2, 0.35f, 0.10f, 0.50f, 0.0f },
        { "Aufstieg",             tr,  "riser",       8,  0.40f, "1/16", 2, 0, 1, 1, 0.40f, 0.15f, 0.65f, 0.0f },
        { "Progressive Nacht",    tr,  "progressive", 4,  0.45f, "1/16", 4, 1, 1, 0, 0.50f, 0.35f, 0.45f, 0.0f },
        { "Trance-Gate",          tr,  "sunrise",     16, 0.30f, "1/16", 2, 0, 1, 1, 0.25f, 0.10f, 0.55f, 0.0f },
        { "Deep House",           ho,  "deepdorian",  8,  0.35f, "1/16", 5, 0, 0, 0, 0.35f, 0.85f, 0.45f, 0.15f },
        { "Klavierhaus",          ho,  "house",       8,  0.50f, "1/16", 6, 0, 1, 2, 0.35f, 0.35f, 0.50f, 0.08f },
        { "Soulful",              ho,  "soulhouse",   4,  0.60f, "1/16", 5, 3, 0, 0, 0.45f, 0.90f, 0.55f, 0.18f },
        { "House-Welle",          ho,  "housewave",   2,  0.70f, "1/16", 0, 1, 1, 0, 0.35f, 0.40f, 0.45f, 0.1f },
        { "Peak Time",            te,  "peaktime",    8,  0.20f, "1/16", 0, 0, 1, 1, 0.30f, 0.05f, 0.40f, 0.0f },
        { "Hypnose",              te,  "hypnotic",    16, 0.15f, "1/16", 6, 0, 1, 2, 0.30f, 0.10f, 0.35f, 0.0f },
        { "Dub-Akkorde",          te,  "warehouse",   8,  0.30f, "1/8",  5, 2, 0, 0, 0.35f, 0.80f, 0.45f, 0.1f },
        { "Phrygische Halle",     te,  "phrygian",    4,  0.35f, "1/16", 0, 1, 1, 2, 0.30f, 0.10f, 0.60f, 0.0f },
        { "Future Bass",          fu,  "futurefall",  8,  0.60f, "1/16", 6, 4, 1, 0, 0.35f, 0.85f, 0.55f, 0.0f },
        { "Melodic Drop",         fu,  "melodic",     4,  0.50f, "1/16", 1, 2, 1, 1, 0.45f, 0.45f, 0.50f, 0.0f },
        { "Sehnsucht",            fu,  "longing",     8,  0.40f, "1/16", 5, 4, 1, 2, 0.40f, 0.75f, 0.60f, 0.0f },
        { "Liquid",               db,  "liquid",      4,  0.45f, "1/16", 3, 4, 1, 0, 0.50f, 0.75f, 0.50f, 0.0f },
        { "Rollendes Moll",       db,  "dnb",         8,  0.40f, "1/16", 5, 4, 1, 2, 0.35f, 0.35f, 0.60f, 0.0f },
        { "Halbe Zeit",           db,  "dubstep",     2,  0.60f, "1/8T", 4, 4, 2, 1, 0.40f, 0.20f, 0.60f, 0.0f },
        { "Nachtfahrt",           sy,  "nightdrive",  4,  0.35f, "1/16", 4, 1, 1, 1, 0.45f, 0.20f, 0.45f, 0.0f },
        { "Neonlicht",            sy,  "synthwave",   2,  0.70f, "1/8",  1, 1, 0, 1, 0.45f, 0.25f, 0.45f, 0.0f },
        { "Schwebend",            sy,  "ambient",     2,  0.40f, "",     3, 2, 0, 0, 0.75f, 0.85f, 0.30f, 0.0f },
        { "Pop-Ballade",          po,  "pop",         4,  0.40f, "1/8",  4, 2, 0, 1, 0.55f, 0.30f, 0.40f, 0.0f },
        { "Durchgangsakkorde",    po,  "canon",       4,  0.80f, "1/8",  1, 3, 0, 0, 0.50f, 0.30f, 0.50f, 0.0f },
        { "Jazz-Kadenz",          po,  "jazz",        4,  0.60f, "",     5, 3, 0, 0, 0.45f, 0.95f, 0.65f, 0.25f },
        { "Jazz in Achteln",      po,  "jazzlong",    8,  0.60f, "",     5, 3, 2, 0, 0.45f, 0.95f, 0.70f, 0.25f },
    };
    return list;
}

void apply (const Factory& f, Seed& s)
{
    auto pick = [] (int i, int count) { return (float (i) + 0.5f) / float (count); };
    s.progression = progressionIndex (f.progression);
    const auto now = ScaleType (detail::geneIndex (s.genome[gene::Scale], int (ScaleType::Count)));
    if (const auto fit = scaleFor (progressions()[size_t (s.progression)], now); fit != now)
        s.genome[gene::Scale] = pick (int (fit), int (ScaleType::Count));
    s.genome[gene::PadRhythm] = pick (f.pad, 7);
    s.genome[gene::BassStyle] = pick (f.bass, 5);
    s.genome[gene::ArpRate] = pick (f.rate, 3);
    s.genome[gene::ArpPattern] = pick (f.pattern, 3);
    s.genome[gene::ArpGate] = f.gate;
    s.genome[gene::Complexity] = f.complexity;
    s.genome[gene::Tension] = f.tension;
    s.genome[gene::HarmonicRhythm] = 0.5f;   // ein Grundakkord je Takt, dazwischen wechselt die Brücke
    s.genome[gene::Cadence] = 0.5f;
    s.genome[gene::Strum] = 0.5f;
    for (size_t i = 0; i < s.stages.size(); ++i)
    {
        s.stages[i].swing = f.swing;
        s.stages[i].chordComplexity = std::clamp (f.complexity + 0.1f * (float (i) - 1.0f), 0.0f, 1.0f);
    }
    s.turns = f.turns;
    s.turnAmount = f.amount;
    s.quantize = quantizeIndex (f.quantize);
    s.composed.clear();
}

// ---------------------------------------------------------------------------
static std::mutex lock;
static juce::File dir;

juce::File folder()
{
    std::lock_guard<std::mutex> l (lock);
    if (dir == juce::File())
        dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Keimling").getChildFile ("Vorlagen");
    return dir;
}
void setFolder (const juce::File& f) { std::lock_guard<std::mutex> l (lock); dir = f; }

juce::File fileOf (const juce::String& id)
{
    return isValidUuid (id.toStdString()) ? folder().getChildFile (id.toLowerCase() + ".json") : juce::File();
}

std::optional<Seed> read (const juce::File& f, juce::String* name)
{
    if (! f.existsAsFile() || f.getSize() > 1000000) return {};
    const auto v = juce::JSON::parse (f);
    if (v["format"].toString() != "keimling-vorlage" || ! v["seed"].isObject()) return {};
    if (name != nullptr) *name = v["name"].toString().trim().substring (0, 60);
    return seedFromJsonText (juce::JSON::toString (v["seed"], true).toStdString());
}

std::vector<Own> list()
{
    std::vector<Own> out;
    for (const auto& f : folder().findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        Own o { f.getFileNameWithoutExtension(), {} };
        if (isValidUuid (o.id.toStdString()) && read (f, &o.name) && o.name.isNotEmpty()) out.push_back (o);
    }
    std::sort (out.begin(), out.end(), [] (const Own& a, const Own& b) { return a.name.compareNatural (b.name) < 0; });
    return out;
}

juce::String save (const juce::String& wanted, const Seed& s)
{
    const auto name = wanted.trim().substring (0, 60);
    if (name.isEmpty() || ! folder().createDirectory()) return {};
    juce::String id;
    for (const auto& o : list()) if (o.name == name) id = o.id;
    if (id.isEmpty()) id = generateUuid();
    Seed copy = s;
    copy.soundJson.clear();              // Klänge gehören zum Keimling, nicht zur Vorlage
    copy.layerSounds = {};
    for (auto& v : copy.voices) v.sound.clear();
    auto* o = new juce::DynamicObject();
    const juce::var v (o);
    o->setProperty ("format", "keimling-vorlage");
    o->setProperty ("name", name);
    o->setProperty ("seed", juce::JSON::parse (juce::String::fromUTF8 (toJson (copy).dump (0).c_str())));
    return fileOf (id).replaceWithText (juce::JSON::toString (v)) ? id : juce::String();
}

bool remove (const juce::String& id)
{
    const auto f = fileOf (id);
    return f.existsAsFile() && f.deleteFile();
}

void applyOwn (const Seed& from, Seed& to)
{
    Seed s = from;
    s.uuid = to.uuid;                    // Name, Grundton, Klänge und Phase bleiben
    s.name = to.name;
    s.strain = to.strain;
    s.genome[gene::Key] = to.genome[gene::Key];
    s.currentStage = to.currentStage;
    s.autoAdvance = to.autoAdvance;
    s.loopStages = to.loopStages;
    s.phaseShuffle = to.phaseShuffle;    // und welche Phasen und Spuren mitspielen
    s.phaseSeed = to.phaseSeed;
    for (size_t i = 0; i < s.stages.size(); ++i)
    {
        s.stages[i].on = to.stages[i].on;
        s.stages[i].lanes = to.stages[i].lanes;
        s.stages[i].drums = to.stages[i].drums;
        s.stages[i].lengthBars = to.stages[i].lengthBars;
    }
    s.voices = to.voices;
    s.kick = to.kick;
    s.drums = to.drums;
    s.sequences = to.sequences;
    s.layerSounds = to.layerSounds;
    s.soundJson = to.soundJson;
    s.createdAt = to.createdAt;
    s.modifiedAt = to.modifiedAt;
    to = std::move (s);
}
} // namespace recipe
