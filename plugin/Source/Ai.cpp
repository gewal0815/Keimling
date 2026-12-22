#include "Ai.h"
#include "Presets.h"

#include <thread>

#if JUCE_WINDOWS
 #define NOMINMAX
 #include <windows.h>
 #include <wincrypt.h>
 #pragma comment (lib, "crypt32.lib")
#elif JUCE_MAC
 #include <Security/Security.h>
#endif

namespace ai {
using namespace keimling;
using juce::String;
using juce::var;

static String u8 (const std::string& s) { return String::fromUTF8 (s.c_str()); }
static const char* const chatUrl = "https://openrouter.ai/api/v1/chat/completions";
static const char* const jevUrl = "https://openrouter.ai/api/alpha/decisions";
static const char* const keyUrl = "https://openrouter.ai/api/v1/key";

// Measured on 2026-12-22 with this task: Luna answers in about 2 s, nearly always in the right form.
const std::vector<Model>& models()
{
    static const std::vector<Model> m {
        { "openai/gpt-6-luna", "GPT-6 Luna (schnell, günstig)", "none" },
        { "deepseek/deepseek-v4.1-flash-1214", "DeepSeek V4.1 Flash", "none" },
        { "anthropic/claude-haiku-5.5", "Claude Haiku 5.5", nullptr },
    };
    return m;
}

// ---------------------------------------------------------------------------
// Settings and key
// ---------------------------------------------------------------------------
static std::mutex storeLock;
static juce::File folderNow;

juce::File folder()
{
    std::lock_guard<std::mutex> l (storeLock);
    if (folderNow == juce::File())
        folderNow = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Keimling");
    return folderNow;
}
static std::atomic<int> keyKnown { -1 };   // -1 = not looked yet
void setFolder (const juce::File& f) { std::lock_guard<std::mutex> l (storeLock); folderNow = f; keyKnown = -1; }

Settings loadSettings()
{
    Settings s;
    const auto v = juce::JSON::parse (folder().getChildFile ("ki.json"));
    if (v.hasProperty ("on")) s.on = bool (v["on"]);
    s.model = v["model"].toString();
    if (std::none_of (models().begin(), models().end(), [&] (const Model& m) { return s.model == m.id; })) s.model = models().front().id;
    return s;
}
void saveSettings (const Settings& s)
{
    auto* o = new juce::DynamicObject();
    const var v (o);
    o->setProperty ("on", s.on);
    o->setProperty ("model", s.model);
    folder().createDirectory();
    folder().getChildFile ("ki.json").replaceWithText (juce::JSON::toString (v));
}

namespace key {
#if JUCE_MAC
static CFMutableDictionaryRef query()
{
    auto* q = CFDictionaryCreateMutable (nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue (q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue (q, kSecAttrService, CFSTR ("Keimling OpenRouter"));
    CFDictionarySetValue (q, kSecAttrAccount, CFSTR ("keimling"));
    return q;
}
static bool look()
{
    auto* q = query();
    const bool found = SecItemCopyMatching (q, nullptr) == errSecSuccess;
    CFRelease (q);
    return found;
}
String load()
{
    auto* q = query();
    CFDictionarySetValue (q, kSecReturnData, kCFBooleanTrue);
    CFTypeRef data = nullptr;
    String out;
    if (SecItemCopyMatching (q, &data) == errSecSuccess && data != nullptr)
    {
        auto* d = (CFDataRef) data;
        out = String::fromUTF8 ((const char*) CFDataGetBytePtr (d), (int) CFDataGetLength (d));
        CFRelease (data);
    }
    CFRelease (q);
    return out;
}
static bool store (const String& k)
{
    auto* q = query();
    SecItemDelete (q);
    bool ok = true;
    if (k.isNotEmpty())
    {
        auto* d = CFDataCreate (nullptr, (const UInt8*) k.toRawUTF8(), (CFIndex) k.getNumBytesAsUTF8());
        CFDictionarySetValue (q, kSecValueData, d);
        ok = SecItemAdd (q, nullptr) == errSecSuccess;
        CFRelease (d);
    }
    CFRelease (q);
    return ok;
}
#else
static juce::File file() { return folder().getChildFile ("ki.key"); }
static bool look() { return file().getSize() > 0; }
String load()
{
    juce::MemoryBlock raw;
    if (! file().loadFileAsData (raw) || raw.getSize() == 0) return {};
   #if JUCE_WINDOWS
    DATA_BLOB in { (DWORD) raw.getSize(), (BYTE*) raw.getData() }, out {};
    if (! CryptUnprotectData (&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    const auto s = String::fromUTF8 ((const char*) out.pbData, (int) out.cbData);
    SecureZeroMemory (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return s;
   #else
    return raw.toString();
   #endif
}
static bool store (const String& k)
{
    if (k.isEmpty()) return file().deleteFile();
    folder().createDirectory();
   #if JUCE_WINDOWS
    DATA_BLOB in { (DWORD) k.getNumBytesAsUTF8(), (BYTE*) k.toRawUTF8() }, out {};
    if (! CryptProtectData (&in, L"Keimling", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    const bool ok = file().replaceWithData (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return ok;
   #else
    file().deleteFile();
    file().create();
    juce::ChildProcess p;   // only this user may read it, before the key goes in
    if (! p.start (juce::StringArray { "chmod", "600", file().getFullPathName() }) || ! p.waitForProcessToFinish (2000)) return false;
    juce::FileOutputStream o (file());
    return o.openedOk() && o.write (k.toRawUTF8(), k.getNumBytesAsUTF8());
   #endif
}
#endif

bool present()
{
    int k = keyKnown.load();
    if (k < 0) keyKnown = k = look() ? 1 : 0;
    return k == 1;
}
bool save (const String& text)
{
    const auto k = text.trim();
    if (k.length() > 400 || k.containsAnyOf (" \r\n\t\"")) return false;
    const bool ok = store (k);
    keyKnown = -1;
    return ok;
}
} // namespace key

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------
static Reply native (const String& url, const String& k, const String& body, int timeoutMs, const std::function<bool()>& cancelled)
{
    juce::URL u (url);
    if (body.isNotEmpty()) u = u.withPOSTData (body);
    juce::WebInputStream in (u, body.isNotEmpty());
    in.withExtraHeaders ("Authorization: Bearer " + k + "\r\nContent-Type: application/json\r\nX-Title: Keimling");
    in.withConnectionTimeout (timeoutMs);
    in.withNumRedirectsToFollow (0);   // the key goes to OpenRouter only
    // Closes the connection from outside when time is up or nobody waits any more.
    std::atomic<bool> over { false };
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    std::thread guard ([&]
    {
        while (! over)
        {
            if (cancelled() || juce::Time::getMillisecondCounter() > end) { in.cancel(); return; }
            juce::Thread::sleep (30);
        }
    });
    Reply r;
    if (in.connect (nullptr))
    {
        juce::MemoryOutputStream out;
        char buf[8192];
        while (! cancelled() && juce::Time::getMillisecondCounter() <= end && out.getDataSize() < 2000000)
        {
            const int n = in.read (buf, (int) sizeof buf);
            if (n <= 0) break;
            out.write (buf, (size_t) n);
        }
        r.status = in.getStatusCode();
        r.body = out.toUTF8();
    }
    over = true;
    guard.join();
    return r;
}
static std::mutex transportLock;
static Transport transportNow;
void setTransport (Transport t) { std::lock_guard<std::mutex> l (transportLock); transportNow = std::move (t); }
static Transport transport()
{
    std::lock_guard<std::mutex> l (transportLock);
    return transportNow ? transportNow : Transport (native);
}

// ---------------------------------------------------------------------------
// What we ask
// ---------------------------------------------------------------------------
static var obj (std::initializer_list<std::pair<const char*, var>> list)
{
    auto* o = new juce::DynamicObject();
    for (const auto& p : list) o->setProperty (p.first, p.second);
    return var (o);
}
static var words (const juce::StringArray& a)
{
    juce::Array<var> v;
    for (const auto& s : a) v.add (s);
    return obj ({ { "type", "string" }, { "enum", v } });
}
static var number (int lo, int hi)
{
    juce::Array<var> v;
    for (int i = lo; i <= hi; ++i) v.add (i);
    return obj ({ { "type", "integer" }, { "enum", v } });
}
static var object (const juce::NamedValueSet& props)
{
    auto* o = new juce::DynamicObject();
    const var p (o);
    juce::Array<var> need;
    for (const auto& x : props) { o->setProperty (x.name, x.value); need.add (x.name.toString()); }
    return obj ({ { "type", "object" }, { "additionalProperties", false }, { "required", need }, { "properties", p } });
}

static const juce::StringArray padRhythms { "offbeat", "quarters", "eighths", "held", "halves", "charleston", "3-3-2" };
static const juce::StringArray bassStyles { "offbeat", "octaves", "plain", "walking", "3-3-2" };
static const juce::StringArray arpRates { "8th", "16th", "triplet" };
static const juce::StringArray arpDirections { "up", "down", "up-down", "random" };
static const juce::StringArray arpPatterns { "syncopated", "every step", "3-3-2" };
static const juce::StringArray bassOctaves { "low", "normal", "high" };

// Numbers 0..10 for a gene each.
struct Amount { const char* name; int gene; int lo, hi; };
static const Amount amounts[] = {
    { "complexity", gene::Complexity, 0, 9 },  { "tension", gene::Tension, 1, 9 },       { "register", gene::Register, 3, 7 },
    { "bass_activity", gene::BassActivity, 0, 10 }, { "arp_octaves", gene::ArpOctaves, 0, 10 }, { "arp_length", gene::ArpGate, 1, 8 },
    { "dynamics", gene::Velocity, 3, 9 },      { "humanise", gene::Humanise, 0, 6 },     { "energy_curve", gene::EnergyCurve, 0, 10 },
};

static juce::StringArray soundsFor (int layer)
{
    static const juce::StringArray cats[3] = { { "Bass" }, { "Pad", "Keys", "Blech" }, { "Pluck", "Keys", "Glocke", "Lead" } };
    juce::StringArray out;
    for (const auto& p : km::factoryPresets())
        if (cats[layer].contains (u8 (p.category))) out.add (u8 (p.name));
    return out;
}

static ScaleType scaleOf (const Seed& s) { return ScaleType (detail::geneIndex (s.genome[gene::Scale], int (ScaleType::Count))); }

// Chord names as a musician writes them: Ab in F minor, not G#. With the wrong spelling
// Jev takes a good progression in a flat key for nonsense (0.05 instead of 0.6).
static bool flatKey (const Seed& s)
{
    static const int toMajor[] = { 0, 3, 3, 10, 8, 7, 5 };   // major, minor, harmonic minor, Dorian, Phrygian, Lydian, Mixolydian
    const int major = (detail::geneIndex (s.genome[gene::Key], 12) + toMajor[int (scaleOf (s))]) % 12;
    return major == 5 || major == 10 || major == 3 || major == 8 || major == 1;
}
static String spelled (const String& name, bool flat)
{
    if (! flat || name[1] != '#') return name;
    static const char* const flats[] = { "Bb", "", "Db", "Eb", "", "Gb", "Ab" };   // A# to G#
    const int i = name[0] - 'A';
    return i >= 0 && i < 7 ? flats[i] + name.substring (2) : name;
}
static String keyName (const Seed& s) { return spelled (pitchClassName (detail::geneIndex (s.genome[gene::Key], 12)), flatKey (s)); }

// Chords by name that fit the key and one hand. Diminished ones are left out.
static std::vector<Chord> allowed (const Seed& s)
{
    std::vector<Chord> out;
    for (const auto& c : Arranger::choices (s.genome))
        if (detail::plainDegree (scaleOf (s), c.degree) && chordTypes()[size_t (c.typeIndex)].intervals[2] == 7) out.push_back (c);
    return out;
}
static int phraseCount (const Seed& s) { return std::clamp ((s.loopBars + 3) / 4, 1, 8); }

// How many bars the model is asked to change. Half of that is enough to pass.
static int toChange (const Seed& s)
{
    const int bars = phraseCount (s) * 4;
    return juce::jmax (1, s.progression > 0 ? bars / 3 : bars * 5 / 8);
}

static String chordsText (const Seed& s)
{
    String t;
    int bar = -1;
    const bool flat = flatKey (s);
    for (const auto& c : buildSnapshot (s, s.currentStage).arrangement.chords)
    {
        if (c.bar >= 32) break;
        if (c.bar != bar && c.bar > 0) t << (c.bar % 4 == 0 ? " | " : " ");
        else if (c.bar == bar) t << "/";
        t << spelled (u8 (c.chord.name()), flat);
        bar = c.bar;
    }
    return t;
}

String requestBody (const Request& q, int direction)
{
    const Seed& s = q.seed;
    const int phrases = phraseCount (s);
    const bool flat = flatKey (s);
    juce::StringArray names;
    for (const auto& c : allowed (s)) names.addIfNotAlreadyThere (spelled (u8 (c.name()), flat));

    juce::NamedValueSet p;
    p.set ("phrases", obj ({ { "type", "array" }, { "items", obj ({ { "type", "array" }, { "items", words (names) } }) } }));
    p.set ("bass_style", words (bassStyles));
    p.set ("bass_octave", words (bassOctaves));
    p.set ("pad_rhythm", words (padRhythms));
    p.set ("arp_rate", words (arpRates));
    p.set ("arp_direction", words (arpDirections));
    p.set ("arp_pattern", words (arpPatterns));
    for (const auto& a : amounts) p.set (a.name, number (a.lo, a.hi));
    juce::NamedValueSet st;
    if (q.everything) st.set ("density", number (5, 10));
    st.set ("loudness", number (3, 10));
    st.set ("brightness", number (1, 10));
    st.set ("chord_colour", number (0, 9));
    st.set ("octave", number (-1, 1));
    st.set ("swing", number (0, 4));
    for (const char* n : { "keimen", "wachsen", "bluehen" }) p.set (n, object (st));
    if (q.everything)
    {
        // A different handful each time, otherwise the model keeps coming back to its favourites.
        Rng rng (q.dice + (uint64_t) direction);
        auto some = [&rng] (int layer)
        {
            auto all = soundsFor (layer);
            while (all.size() > 6) all.remove (rng.range (0, all.size() - 1));
            return words (all);
        };
        p.set ("bass_sound", some (0));
        p.set ("pad_sound", some (1));
        p.set ("arp_sound", some (2));
    }

    static const char* const directions[] = {
        "Stay close to the current chords and make them stronger.",
        "Be bolder: reharmonise freely inside the key.",
        "Give the loop a new emotional turn that still fits the style.",
    };
    const auto& prog = progressions()[size_t (s.progression)];
    String sys = "You are a producer and harmony expert. You arrange a looping part for bass, pad and arpeggio. Answer with JSON only. "
                 "phrases holds exactly the requested number of phrases with exactly 4 chords each, one chord per bar. "
                 "The first phrase states the idea, the next answers it with one or two changed chords, then a contrast, and the last phrase leads back to the very first chord. "
                 "Neighbouring chords connect by function. Never use the same chord more than twice in a row and do not repeat a phrase unchanged. "
                 "Bass, pad and arpeggio patterns fit together and to the style: when one is busy, the others leave room. "
                 "The stages keimen, wachsen and bluehen rise in energy. Numbers go from low to high.";
    String user;
    user << "Key: " << keyName (s) << " " << scaleName (scaleOf (s))
         << ". Exactly " << phrases << (phrases == 1 ? " phrase (" : " phrases (") << phrases * 4 << " bars). ";
    if (! prog.degrees.empty())
        user << "The user chose the progression \"" << u8 (prog.name) << "\"" << (*prog.group ? " from the style " + u8 (prog.group) : String())
             << ". It must stay recognisable. ";
    user << "Current chords: " << chordsText (s) << ". ";
    String held;
    for (const auto& f : s.fixedChords)
        if (f.half == 0 && f.bar < phrases * 4)
            held << " bar " << (f.bar + 1) << " " << spelled (String (pitchClassName ((detail::geneIndex (s.genome[gene::Key], 12) + scaleSteps (scaleOf (s))[size_t (f.degree)]) % 12))
                         + chordTypes()[size_t (f.typeIndex)].suffix, flat) << ",";
    if (held.isNotEmpty()) user << "These chords are fixed, write around them:" << held.dropLastCharacters (1) << ". ";
    const int change = toChange (s);
    user << "This is a new variation: at least " << change << " of the " << phrases * 4 << (change == 1 ? " bars gets another chord than now. " : " bars get another chord than now. ");
    user << directions[direction % 3] << " Take " << int ((q.dice >> (direction * 8)) % 1000) << ".";

    juce::Array<var> messages { obj ({ { "role", "system" }, { "content", sys } }), obj ({ { "role", "user" }, { "content", user } }) };
    auto body = obj ({ { "model", q.model }, { "messages", messages }, { "max_tokens", 3000 },
                       { "response_format", obj ({ { "type", "json_schema" },
                           { "json_schema", obj ({ { "name", "arrangement" }, { "strict", true }, { "schema", object (p) } }) } }) },
                       { "provider", obj ({ { "require_parameters", true }, { "sort", "latency" }, { "data_collection", "deny" } }) } });
    for (const auto& m : models())
        if (q.model == m.id && m.effort != nullptr) body.getDynamicObject()->setProperty ("reasoning", obj ({ { "effort", m.effort } }));
    return juce::JSON::toString (body, true);
}

// ---------------------------------------------------------------------------
// What we take from an answer. Anything odd is refused, nothing is trusted.
// ---------------------------------------------------------------------------
bool applyProposal (const var& v, const Request& q, Seed& out, String& why)
{
    out = q.seed;
    const auto list = allowed (q.seed);
    const bool flat = flatKey (q.seed);
    std::vector<FixedChord> line;
    if (const auto* ph = v["phrases"].getArray())
        for (const auto& one : *ph)
            if (const auto* chords = one.getArray())
                for (const auto& n : *chords)
                {
                    const auto it = std::find_if (list.begin(), list.end(), [&] (const Chord& c) { return n.toString() == spelled (u8 (c.name()), flat); });
                    if (it == list.end()) { why = "unknown chord " + n.toString().substring (0, 20); return false; }
                    line.push_back ({ (int) line.size(), 0, it->degree, it->typeIndex });
                }
    const size_t need = (size_t) phraseCount (q.seed) * 4;
    if (line.size() < need) { why = "too few chords"; return false; }
    line.resize (need);
    int run = 1;
    for (size_t i = 1; i < line.size(); ++i)
    {
        run = line[i].degree == line[i - 1].degree && line[i].typeIndex == line[i - 1].typeIndex ? run + 1 : 1;
        if (run > 4) { why = "stuck on one chord"; return false; }
    }
    out.composed = line;
    out.stableChords = out.phrased = true;
    out.randomSeed = q.dice ^ 0x9E3779B97F4A7C15ull;

    bool ok = true;
    auto word = [&] (const char* name, const juce::StringArray& from, int g)
    {
        const int i = from.indexOf (v[name].toString());
        if (i < 0) { ok = false; why = String ("bad value for ") + name; return; }
        out.genome[(size_t) g] = (float (i) + 0.5f) / float (from.size());
    };
    word ("bass_style", bassStyles, gene::BassStyle);
    word ("bass_octave", bassOctaves, gene::BassOctave);
    word ("pad_rhythm", padRhythms, gene::PadRhythm);
    word ("arp_rate", arpRates, gene::ArpRate);
    word ("arp_direction", arpDirections, gene::ArpDirection);
    word ("arp_pattern", arpPatterns, gene::ArpPattern);
    auto level = [&] (const var& from, const char* name, int lo, int hi) -> int
    {
        const auto x = from[name];
        if (! (x.isInt() || x.isInt64() || x.isDouble())) { ok = false; why = String ("bad value for ") + name; return lo; }
        return juce::jlimit (lo, hi, juce::roundToInt (juce::jlimit (-100.0, 100.0, (double) x)));
    };
    for (const auto& a : amounts) out.genome[(size_t) a.gene] = float (level (v, a.name, a.lo, a.hi)) / 10.0f;
    static const char* const stageNames[] = { "keimen", "wachsen", "bluehen" };
    for (size_t i = 0; i < 3; ++i)
    {
        const auto x = v[stageNames[i]];
        auto& st = out.stages[i];
        if (q.everything) st.density = float (level (x, "density", 5, 10)) / 10.0f;
        st.velocity = float (level (x, "loudness", 3, 10)) / 10.0f;
        st.brightness = float (level (x, "brightness", 1, 10)) / 10.0f;
        st.chordComplexity = float (level (x, "chord_colour", 0, 9)) / 10.0f;
        st.octaveShift = level (x, "octave", -1, 1);
        st.swing = float (level (x, "swing", 0, 4)) / 10.0f;
    }
    if (q.everything)
    {
        static const char* const names[] = { "bass_sound", "pad_sound", "arp_sound" };
        for (int i = 0; i < 3; ++i)
        {
            const auto n = v[names[i]].toString();
            if (! soundsFor (i).contains (n)) { why = String ("bad value for ") + names[i]; return false; }
            out.layerSounds[(size_t) i] = n.toStdString();
        }
    }
    if (! ok) return false;
    sanitise (out);
    const auto verdict = judge (out);
    if (! verdict.ok()) { why = verdict.why(); return false; }
    const auto was = chordLine (q.seed), now = chordLine (out);
    int fresh = 0;
    for (const int c : now) fresh += std::find (was.begin(), was.end(), c) == was.end();
    if (fresh < juce::jmax (1, juce::jmin (q.seed.loopBars, toChange (q.seed)) / 2)) { why = "too close to the chords before"; return false; }
    return true;
}

// ---------------------------------------------------------------------------
// Jev: a model that scores given answers instead of writing. It reads, it does not
// listen. In a test it told known progressions (0.39 to 0.94) from random chords of the
// same key (0.14 to 0.52) and from chaos (below 0.1).
// ---------------------------------------------------------------------------
String jevBody (const Seed& s)
{
    auto choice = [] (const char* ask, const char* good, const char* bad)
    { return obj ({ { "type", "choice" }, { "instructions", ask }, { "criteria", obj ({ { "good", good }, { "bad", bad } }) } }); };
    String stages;
    for (int i = 0; i < kNumStages; ++i)
    {
        const auto& st = s.stages[(size_t) i];
        stages << (i ? "; " : "") << stageName (Stage (i)) << ": density " << juce::roundToInt (st.density * 100) << " %, loudness "
               << juce::roundToInt (st.velocity * 100) << " %, brightness " << juce::roundToInt (st.brightness * 100) << " %";
    }
    auto pick = [&] (const juce::StringArray& from, int g) { return from[detail::geneIndex (s.genome[(size_t) g], from.size())]; };
    String parts;
    parts << "bass " << pick (bassStyles, gene::BassStyle) << ", pad " << pick (padRhythms, gene::PadRhythm) << ", arpeggio "
          << pick (arpRates, gene::ArpRate) << " " << pick (arpDirections, gene::ArpDirection) << " " << pick (arpPatterns, gene::ArpPattern);
    for (size_t i = 0; i < 3; ++i)
        if (s.layerSounds[i].size() && s.layerSounds[i].rfind ("ast:", 0) != 0)
            parts << (i == 0 ? "; sounds: bass " : i == 1 ? ", pad " : ", arpeggio ") << u8 (s.layerSounds[i]);
    const auto state = obj ({ { "key", keyName (s) + " " + scaleName (scaleOf (s)) },
                              { "chords_one_per_bar", chordsText (s) }, { "parts", parts }, { "stages", stages },
                              { "style", u8 (progressions()[size_t (s.progression)].group) } });
    return juce::JSON::toString (obj ({ { "model", "typesafe/jev-1.13" }, { "state", state }, { "questions", obj ({
        { "harmony", choice ("Judge as an experienced producer. The loop repeats. Does each chord lead to the next by function, and does the last chord lead back to the first?",
                             "every step has a clear harmonic function and the loop closes well", "some steps wander without function, or the loop does not close") },
        { "parts", choice ("Do the bass, pad and arpeggio patterns work together in this style?",
                           "the patterns complement each other", "the patterns get in each other's way or do not fit the style") },
        { "stages", choice ("Do the three stages build up sensibly from first to last?",
                            "energy rises or holds from stage to stage", "the build-up is broken") } }) } }), true);
}

double jevScore (const var& v)
{
    auto good = [&] (const char* q) -> double
    {
        const auto p = v["answers"][q]["probabilities"]["good"];
        return p.isDouble() || p.isInt() ? juce::jlimit (0.0, 1.0, (double) p) : -1.0;
    };
    const double h = good ("harmony"), p = good ("parts"), s = good ("stages");
    if (h < 0.0) return -1.0;
    if (h < kJevAccept) return h * 0.9;   // the harmony decides, the rest cannot save it
    return juce::jmax (kJevAccept, 0.7 * h + 0.2 * (p < 0 ? h : p) + 0.1 * (s < 0 ? h : s));
}

// ---------------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------------
Job::Job() : juce::Thread ("Keimling KI") {}
Job::~Job() { stop(); waitForThreadToExit (-1); }   // short: the requests watch threadShouldExit()

void Job::start (Request r)
{
    stop();
    waitForThreadToExit (-1);
    req_ = std::move (r);
    checking_ = false;
    done_ = false;
    busy_ = true;
    startThread();
}
void Job::check (const String& k)
{
    stop();
    waitForThreadToExit (-1);
    req_ = {};
    req_.key = k;
    checking_ = true;
    done_ = false;
    busy_ = true;
    startThread();
}
void Job::stop()
{
    signalThreadShouldExit();
    busy_ = false;
}
bool Job::take (Result& r)
{
    if (! done_.exchange (false) || ! busy_) return false;
    r = std::move (result_);
    busy_ = false;
    return true;
}
void Job::run()
{
    auto r = checking_ ? checkKey() : compose();
    req_.key = {};
    if (threadShouldExit()) return;
    result_ = std::move (r);
    done_ = true;
}

std::vector<Reply> Job::askAll (const juce::StringArray& urls, const juce::StringArray& bodies, int timeoutMs)
{
    std::vector<Reply> out ((size_t) bodies.size());
    std::vector<std::thread> t;
    const auto send = transport();
    for (int i = 0; i < bodies.size(); ++i)
        t.emplace_back ([&, i]
        {
            const auto gone = [this] { return threadShouldExit(); };
            out[(size_t) i] = send (urls[juce::jmin (i, urls.size() - 1)], req_.key, bodies[i], timeoutMs, gone);
        });
    for (auto& x : t) x.join();
    return out;
}

static String troubleText (const std::vector<Reply>& r)
{
    int worst = 0;
    for (const auto& x : r)
    {
        if (x.status == 401 || x.status == 403) return u8 ("Der KI-Schlüssel ist ungültig. Unter Mehr, KI kannst du ihn neu eintragen.");
        if (x.status == 402) return u8 ("Das Guthaben oder Limit des KI-Schlüssels ist aufgebraucht.");
        worst = juce::jmax (worst, x.status);
    }
    if (worst == 0) return "Keine Antwort von der KI.";
    if (worst == 429) return u8 ("Die KI ist gerade überlastet.");
    return worst == 200 ? "Die KI hatte keinen brauchbaren Vorschlag." : "Die KI meldet Fehler " + String (worst) + ".";
}

Result Job::compose()
{
    Result res;
    if (req_.key.isEmpty()) req_.key = key::load();
    if (req_.key.isEmpty())
    {
        res.note = u8 ("Der KI-Schlüssel ließ sich nicht lesen.");
        return res;
    }
    double own = -1.0;   // Jev on a variation of our own
    const auto begin = juce::Time::getMillisecondCounter();
    for (int round = 0; round < 2; ++round)
    {
        juce::StringArray bodies;
        Request q = req_;
        q.dice += (uint64_t) round * 0x51ED270B;
        for (int i = 0; i < 3; ++i) bodies.add (requestBody (q, i));
        const auto answers = askAll ({ chatUrl }, bodies, 8000);
        if (threadShouldExit()) return {};

        std::vector<Result> good;
        for (const auto& a : answers)
        {
            if (a.status != 200) continue;
            const auto text = juce::JSON::parse (a.body)["choices"][0]["message"]["content"].toString();
            const auto v = juce::JSON::parse (text);
            Result r;
            String why;
            q.dice = q.dice * 31 + 7;
            if (! v.isObject() || ! applyProposal (v, q, r.seed, why)) { res.log.add (v.isObject() ? why : String ("no JSON")); continue; }
            r.judge = judge (r.seed).score;
            good.push_back (std::move (r));
        }
        if (! good.empty())
        {
            juce::StringArray ask;
            for (const auto& g : good) ask.add (jevBody (g.seed));
            // What the user would get otherwise. A proposal has to be at least as good.
            if (own < 0.0) ask.add (jevBody (vary (q.seed, q.dice)));
            const auto scores = askAll ({ jevUrl }, ask, 2500);
            if (threadShouldExit()) return {};
            bool anyJev = false;
            for (size_t i = 0; i < good.size(); ++i)
            {
                good[i].jev = scores[i].status == 200 ? jevScore (juce::JSON::parse (scores[i].body)) : -1.0;
                anyJev = anyJev || good[i].jev >= 0.0;
            }
            if (own < 0.0 && scores.back().status == 200) own = jevScore (juce::JSON::parse (scores.back().body));
            const double bar = own < 0.0 ? kJevAccept : juce::jlimit (kJevFloor, kJevAccept, own);
            for (const auto& g : good) res.log.add ("jev " + String (g.jev, 2) + " of " + String (bar, 2));
            const Result* best = nullptr;
            auto total = [anyJev] (const Result& r) { return anyJev ? r.jev + r.judge / 500.0 : r.judge; };
            for (const auto& g : good)
                if ((! anyJev || g.jev >= bar) && (best == nullptr || total (g) > total (*best))) best = &g;
            if (best != nullptr)
            {
                const auto log = res.log;
                res = *best;
                res.log = log;
                res.ok = true;
                res.note = anyJev ? u8 ("KI-Vorschlag, von Jev geprüft") : u8 ("KI-Vorschlag, nur mit festen Regeln geprüft");
                return res;
            }
            res.note = u8 ("Kein Vorschlag der KI hat die Prüfung bestanden.");
        }
        else
        {
            res.note = troubleText (answers);
            if (std::none_of (answers.begin(), answers.end(), [] (const Reply& a) { return a.status == 200; })) return res;  // asking again would not help
        }
        if (juce::Time::getMillisecondCounter() - begin > 5000) return res;
    }
    return res;
}

Result Job::checkKey()
{
    Result res;
    const auto r = askAll ({ keyUrl }, { String() }, 8000).front();
    res.ok = r.status == 200;
    if (r.status == 200)
    {
        const auto d = juce::JSON::parse (r.body)["data"];
        res.note = d["limit"].isDouble() || d["limit"].isInt()
                       ? u8 ("Schlüssel gültig, noch ") + String ((double) d["limit_remaining"], 2) + " $ bis zum Limit"
                       : (u8 ("Schlüssel gültig, aber ohne Ausgabelimit. Ein Limit kannst du bei OpenRouter setzen."));
    }
    else res.note = r.status == 0 ? (u8 ("Keine Verbindung zu OpenRouter. Der Schlüssel ist gespeichert.")) : troubleText ({ r });
    return res;
}

} // namespace ai
