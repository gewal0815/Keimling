#include "Ai.h"
#include "AiEar.h"

#include <set>
#include <thread>

namespace ai {
using namespace keimling;
using juce::String;
using juce::var;

static String u8 (const std::string& s) { return String::fromUTF8 (s.c_str()); }
static const char* const chatUrl = "https://openrouter.ai/api/v1/chat/completions";
static const char* const jevUrl = "https://openrouter.ai/api/v1/decisions";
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
// Settings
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
void setFolder (const juce::File& f) { std::lock_guard<std::mutex> l (storeLock); folderNow = f; key::forget(); }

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

static const char* const soundKeys[] = { "bass_sound", "pad_sound", "arp_sound" };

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
static int phraseCount (const Seed& s) { return std::clamp ((s.loopBars + 3) / 4, 1, s.turns > 0 ? 4 : 8); }

// Places inside a bar as a musician counts them: "2", "2.5", "2.75".
static String beatName (int pos) { return pos % 4 == 0 ? String (1 + pos / 4) : String (1.0 + pos * 0.25, pos % 2 != 0 ? 2 : 1); }
static juce::StringArray beatNames (int grid)
{
    juce::StringArray out;
    for (int p = 16 / grid; p < 16; p += 16 / grid) out.add (beatName (p));
    return out;
}
// How many changes the model is asked for, about.
static int turnCount (const Seed& s, int bars)
{
    const int most = s.turns == 2 ? 1 : s.turns == 4 ? 3 : s.turns == 8 ? 4 : 5;
    return juce::jmax (1, juce::roundToInt (bars * (0.5 + 0.5 * double (s.turnAmount)) * (1.0 + double (s.turnAmount) * (most - 1))));
}

// How many bars the model is asked to change. Half of that is enough to pass.
static int toChange (const Seed& s)
{
    const int bars = phraseCount (s) * 4;
    return juce::jmax (1, s.progression > 0 ? bars / 3 : bars * 5 / 8);
}

// inside: also the changes within the bars. The model that writes new ones is not shown the old ones, it would copy them.
static String chordsText (const Seed& s, bool inside = true)
{
    String t;
    int bar = -1;
    const bool flat = flatKey (s);
    if (s.turns > 0)   // the changes with their beats: "Am, Em on beat 4.5 | F"
    {
        for (const auto& c : buildSnapshot (s, s.currentStage).arrangement.chords)
        {
            if (c.bar >= 16) break;
            const int pos = juce::roundToInt ((c.startBeat - c.bar * 4) * 4.0);
            if (pos > 0 && ! inside) continue;
            t << (pos > 0 ? ", " : c.bar > 0 ? " | " : "") << spelled (u8 (c.chord.name()), flat);
            if (pos > 0) t << " on beat " << beatName (pos);
        }
        return t;
    }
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

// As the model knows the phases, by Stage.
static const char* const phaseKeys[] = { "keimen", "wachsen", "bluehen", "wuchern", "welken" };

static String elementsText (int bits)
{
    String t;
    for (int e = 0; e < kNumElements; ++e) if (bits >> e & 1) t << (t.isEmpty() ? "" : ", ") << elementName (e);
    return t.isEmpty() ? String ("nobody") : t;
}
static String courseText (const Seed& s)
{
    String t;
    for (const int i : kStageOrder)
        if (s.stages[(size_t) i].on)
            t << (t.isEmpty() ? "" : "; ") << phaseKeys[i] << " (" << s.stages[(size_t) i].lengthBars << " bars): " << elementsText (elementsOf (s, Stage (i)));
    return t;
}

String requestBody (const Request& q, int direction)
{
    const Seed& s = q.seed;
    const int phrases = phraseCount (s);
    const bool flat = flatKey (s);
    juce::StringArray names;
    for (const auto& c : allowed (s)) names.addIfNotAlreadyThere (spelled (u8 (c.name()), flat));

    static const char* const insideHelp =
        " inside lists the chord changes within the bars: bar, beat and chord. The chord on beat 1 is the main chord of the bar. "
        "On beat 3 use chords that share notes with the main chord, on light beats passing chords. "
        "The last change of a bar leads by function into the main chord of the next bar, in the last bar back into the first one. "
        "The rhythm of the changes is a motif: bars 1 and 3 of a phrase are alike, bar 4 moves most. "
        "Some bars stay calm. Every change goes to another root than the chord before, and list the changes in time order.";
    juce::NamedValueSet p;
    juce::NamedValueSet turn;
    if (s.turns > 0)
    {
        turn.set ("bar", number (1, juce::jmin (s.loopBars, phrases * 4)));
        turn.set ("beat", words (beatNames (s.turns)));
        turn.set ("chord", words (names));
    }
    const auto inside = obj ({ { "type", "array" }, { "items", s.turns > 0 ? object (turn) : var() } });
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
    for (const char* n : { "keimen", "wachsen", "bluehen" }) p.set (n, object (st));   // Wuchern follows from its neighbours
    if (q.everything)
    {
        for (const auto* k : soundKeys) p.set (k, characterSchema());   // Keimling grows the sounds from these
    }
    if (q.song)
    {
        juce::StringArray who;
        for (int e = 0; e < kNumElements; ++e) if (q.mayPlay >> e & 1) who.add (elementName (e));
        const auto plays = obj ({ { "type", "array" }, { "items", words (who) } });
        juce::NamedValueSet course;
        for (const int i : kStageOrder)
        {
            juce::NamedValueSet phase;
            phase.set ("plays", plays);
            if (q.mayTime) phase.set ("bars", obj ({ { "type", "integer" }, { "enum", i >= 3 ? juce::Array<var> { 0, 4, 8, 16 } : juce::Array<var> { 4, 8, 16 } } }));
            course.set (phaseKeys[i], object (phase));
        }
        p.set ("check", obj ({ { "type", "string" } }));
        p.set ("course", object (course));
    }
    if (q.turnsOnly) p.clear();
    if (s.turns > 0) p.set ("inside", inside);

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
    if (q.turnsOnly)
        sys = String ("You are a producer and harmony expert. A loop has one main chord per bar. You add chord changes inside the bars, so that the harmony keeps moving and still sounds natural. Answer with JSON only.") + insideHelp;
    else if (s.turns > 0) sys << insideHelp;
    if (q.song)
        sys << " You also plan the whole song. Its phases run keimen (opening), wachsen (build), wuchern (tension), bluehen (peak, the drop), welken (ending). "
               "First check what the song has and what it needs: a foundation (bass, kick), a harmony bed (pad, harmony), movement (arpeggio, hat, shaker), a hook (melody). "
               "check says in one short German sentence what is there and what you add or change. "
               "course.<phase>.plays lists who plays in that phase. Add the tracks that are missing, but leave out what would crowd the song. "
               "Every phase brings something new; in wuchern take a pillar away so that bluehen lands, bluehen has the most, welken thins out. "
               "Every phase has at least one part that shows the chords, and every track of the song plays in bluehen."
            << (q.mayTime ? " bars is the length of the phase, 0 leaves it out." : "");
    if (q.everything) sys << " bass_sound, pad_sound and arp_sound describe new synthesizer sounds. " << traitHelp();
    String user;
    user << "Key: " << keyName (s) << " " << scaleName (scaleOf (s))
         << ". Exactly " << phrases << (phrases == 1 ? " phrase (" : " phrases (") << phrases * 4 << " bars). ";
    if (! prog.degrees.empty())
        user << "The user chose the progression \"" << u8 (prog.name) << "\"" << (*prog.group ? " from the style " + u8 (prog.group) : String())
             << ". It must stay recognisable. ";
    user << (s.turns > 0 ? "Main chords: " : "Current chords: ") << chordsText (s, false) << ". ";
    String held;
    for (const auto& f : s.fixedChords)
        if (f.pos == 0 && f.bar < phrases * 4)
            held << " bar " << (f.bar + 1) << " " << spelled (String (pitchClassName ((detail::geneIndex (s.genome[gene::Key], 12) + scaleSteps (scaleOf (s))[size_t (f.degree)]) % 12))
                         + chordTypes()[size_t (f.typeIndex)].suffix, flat) << ",";
    String more;
    static const char* const added[] = { "a singing counter voice", "a lead melody", "a second arpeggio" };
    for (size_t i = 0; i < s.voices.size(); ++i) if (s.voices[i].on) more << (more.isEmpty() ? "" : ", ") << added[i];
    if (s.kick.on) more << (more.isEmpty() ? "" : ", ") << "drums with a kick on every beat";
    if (more.isNotEmpty()) user << "Also playing: " << more << ". They follow your chords, leave them room. ";
    if (held.isNotEmpty()) user << "These chords are fixed, write around them:" << held.dropLastCharacters (1) << ". ";
    if (s.turns > 0)
        user << "Write about " << turnCount (s, juce::jmin (s.loopBars, phrases * 4)) << " changes inside the bars in all"
             << (s.turns > 4 ? String (", some of them on the ") + (s.turns == 8 ? "eighths" : "sixteenths") + " between the beats. " : String (". "));
    const int change = toChange (s);
    if (! q.turnsOnly)
    user << "This is a new variation: at least " << change << " of the " << phrases * 4 << (change == 1 ? " bars gets another chord than now. " : " bars get another chord than now. ");
    static const char* const turnDirections[] = {
        "Few and strong: let the changes land where they are felt.",
        "Flowing: neighbouring chords and common tones, like a walking line.",
        "Surprising but clear: anticipate the next chord, use stronger functions.",
    };
    if (q.song)
    {
        user << "Tracks now: " << elementsText (elementsOf (s)) << ". Course now: " << courseText (s) << ". ";
        if (q.parts.around.isNotEmpty()) user << "Other tracks of the song play already:\n" << q.parts.around << "\n";
        if (q.hint.isNotEmpty()) user << "The proposal before was refused: " << q.hint << ". Do better there. ";
    }
    user << (q.turnsOnly ? turnDirections : directions)[direction % 3] << " Take " << int ((q.dice >> (direction * 8)) % 1000) << ".";
    if (q.everything) user << " Sounds: lean towards \"" << mood (q.dice + (uint64_t) direction) << "\" where it fits.";

    juce::Array<var> messages { obj ({ { "role", "system" }, { "content", sys } }), obj ({ { "role", "user" }, { "content", user } }) };
    auto body = obj ({ { "model", q.model }, { "messages", messages }, { "max_tokens", 3500 },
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
// The changes inside the bars, put behind the chords on the one. What is out of place is left out.
static bool addInside (const var& list, const Request& q, int bars, std::vector<FixedChord>& line, String& why)
{
    const auto chords = allowed (q.seed);
    const auto beats = beatNames (q.seed.turns);
    const bool flat = flatKey (q.seed);
    int taken = 0;
    if (const auto* a = list.getArray())
        for (const auto& one : *a)
        {
            const int bar = (int) one["bar"] - 1, beat = beats.indexOf (one["beat"].toString());
            const auto it = std::find_if (chords.begin(), chords.end(), [&] (const Chord& c) { return one["chord"].toString() == spelled (u8 (c.name()), flat); });
            if (it == chords.end()) { why = "unknown chord " + one["chord"].toString().substring (0, 20); return false; }
            const FixedChord c { bar, (beat + 1) * 16 / q.seed.turns, it->degree, it->typeIndex };
            if (bar < 0 || bar >= bars || beat < 0) continue;
            if (std::any_of (q.seed.fixedChords.begin(), q.seed.fixedChords.end(), [&] (const FixedChord& f) { return f.bar == bar; })) continue;
            if (std::any_of (line.begin(), line.end(), [&] (const FixedChord& f) { return f.bar == bar && f.pos == c.pos; })) continue;
            line.push_back (c);
            ++taken;
        }
    std::sort (line.begin(), line.end(), [] (const FixedChord& x, const FixedChord& y) { return x.bar * 16 + x.pos < y.bar * 16 + y.pos; });
    // Another colour of the same chord is no change.
    for (size_t i = line.size(); i-- > 1;)
        if (line[i].pos > 0 && line[i].degree == line[i - 1].degree)
        {
            line.erase (line.begin() + (long) i);
            --taken;
        }
    if (taken * 4 < turnCount (q.seed, bars)) { why = "too few changes"; return false; }
    return true;
}

// Who plays when. New tracks are switched on; a course without a rise is refused.
static bool readCourse (const var& course, const Request& q, Seed& out, String& why)
{
    std::array<int, kNumStages> bits {};
    int all = 0;
    for (const int i : kStageOrder)
    {
        const auto phase = course[phaseKeys[i]];
        const auto* plays = phase["plays"].getArray();
        if (plays == nullptr) { why = String ("no course for ") + phaseKeys[i]; return false; }
        for (const auto& x : *plays)
            for (int e = 0; e < kNumElements; ++e)
                if ((q.mayPlay >> e & 1) && x.toString() == elementName (e)) bits[(size_t) i] |= 1 << e;
        if (q.mayTime)
        {
            const int bars = phase["bars"].isInt() || phase["bars"].isInt64() || phase["bars"].isDouble() ? juce::jlimit (0, 32, (int) phase["bars"]) : 8;
            out.stages[(size_t) i].on = i < 3 || bars > 0;
            if (bars > 0) out.stages[(size_t) i].lengthBars = juce::jmax (4, bars);
        }
        all |= bits[(size_t) i];
    }
    constexpr int tonal = 0b111111, drums = 0b1111 << 6;
    const int had = elementsOf (q.seed);
    if (((all | had) & tonal) == 0) { why = "nobody plays"; return false; }
    // What is new
    for (size_t i = 0; i < 3; ++i)
    {
        if (all >> i & 1) out.parts[i] = true;
        auto& x = out.voices[i];
        if (! (all >> (3 + i) & 1) || x.on) continue;
        static const char* const first[] = { "Streicher", "Weicher Lead", "Pluck" };
        x.on = true;
        if (x.sound.empty()) x.sound = first[i];
        if (x.dice == 0) x.dice = q.dice + i + 1;
    }
    if ((all & drums) != 0)
    {
        if (! out.kick.on)      // a lane that was silent so far comes with the pieces the model wants
        {
            for (size_t i = 0; i < out.drums.size(); ++i) out.drums[i].on = (all >> (7 + i) & 1) != 0;
            for (auto& st : out.stages) st.drums &= ~1;
        }
        else
            for (size_t i = 0; i < out.drums.size(); ++i) out.drums[i].on |= (all >> (7 + i) & 1) != 0;
        out.kick.on = true;
        if (all >> 6 & 1) out.stage (Stage::Bluehen).drums |= 1;
    }
    const int has = elementsOf (out);
    // The peak has everything, and the chords can be heard in every phase.
    bits[(size_t) Stage::Bluehen] = has;
    for (const int i : kStageOrder)
    {
        auto& b = bits[(size_t) i];
        b &= has;
        if ((b & tonal) == 0) b |= has & 2 ? 2 : has & 4 ? 4 : has & tonal & -(has & tonal);
        setElements (out, Stage (i), b);
    }
    auto count = [&] (Stage st) { int n = 0; for (int e = 0; e < kNumElements; ++e) n += elementsOf (out, st) >> e & 1; return n; };
    if (count (Stage::Bluehen) >= 4 && count (Stage::Keimen) >= count (Stage::Bluehen)) { why = "the song does not rise"; return false; }
    return true;
}

bool applyProposal (const var& v, const Request& q, Seed& out, std::array<km::Character, 3>& sounds, String& why)
{
    out = q.seed;
    const auto list = allowed (q.seed);
    const bool flat = flatKey (q.seed);
    std::vector<FixedChord> line;
    if (q.turnsOnly)
    {
        const int bars = juce::jmin (q.seed.loopBars, phraseCount (q.seed) * 4);
        for (const auto& c : buildSnapshot (q.seed, q.seed.currentStage).arrangement.chords)   // bars the model did not see keep their changes
            if (const int pos = juce::roundToInt ((c.startBeat - c.bar * 4) * 4.0); pos == 0 || c.bar >= bars)
                line.push_back ({ c.bar, pos, c.chord.degree, c.chord.typeIndex });
        if (! addInside (v["inside"], q, bars, line, why)) return false;
        out.composed = line;
        out.stableChords = out.phrased = true;
        sanitise (out);
        const auto verdict = judge (out);
        why = verdict.why();
        return verdict.ok();
    }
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
    // Without usable changes inside the bars Keimling builds its own bridges between these chords.
    if (q.seed.turns > 0)
        if (auto all = line; addInside (v["inside"], q, (int) line.size(), all, why)) line = all;
    out.composed = line;
    out.stableChords = out.phrased = true;
    out.randomSeed = q.dice ^ 0x9E3779B97F4A7C15ull;
    out.turnSeed = q.dice * 0x9E3779B97F4A7C15ull;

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
        // Swing and octave stay what they are in the whole song: a phase of its own beat or register falls out of it.
    }
    {   // Wuchern lies between growing and blooming
        const auto &a = out.stage (Stage::Wachsen), &b = out.stage (Stage::Bluehen);
        auto& st = out.stage (Stage::Wuchern);
        auto mid = [] (float x, float y) { return 0.5f * (x + y); };
        if (q.everything) st.density = mid (a.density, b.density);
        st.velocity = mid (a.velocity, b.velocity);
        st.brightness = mid (a.brightness, b.brightness);
        st.chordComplexity = mid (a.chordComplexity, b.chordComplexity);
    }
    if (q.song && ! readCourse (v["course"], q, out, why)) return false;
    if (q.everything)
    {
        for (size_t i = 0; i < 3; ++i)
            if (! readCharacter (v[soundKeys[i]], sounds[i])) { why = String ("bad value for ") + soundKeys[i]; return false; }
    }
    if (! ok) return false;
    sanitise (out);
    const auto verdict = judge (out);
    if (! verdict.ok()) { why = verdict.why(); return false; }
    auto ones = [] (const Seed& s)   // the main chords, changes inside the bars do not count
    {
        std::vector<int> x;
        for (const auto& c : buildSnapshot (s, s.currentStage).arrangement.chords)
            if (s.turns == 0 || c.startBeat - c.bar * 4 < 0.01) x.push_back (c.bar * 1000 + c.chord.rootPc * 20 + c.chord.typeIndex);
        return x;
    };
    const auto was = ones (q.seed), now = ones (out);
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
String jevBody (const Seed& s, bool song)
{
    auto choice = [] (const char* ask, const char* good, const char* bad)
    { return obj ({ { "type", "choice" }, { "instructions", ask }, { "criteria", obj ({ { "good", good }, { "bad", bad } }) } }); };
    String stages;
    for (const int i : kStageOrder)
    {
        const auto& st = s.stages[(size_t) i];
        if (! st.on) continue;
        stages << (stages.isNotEmpty() ? "; " : "") << stageName (Stage (i)) << ": density " << juce::roundToInt (st.density * 100) << " %, loudness "
               << juce::roundToInt (st.velocity * 100) << " %, brightness " << juce::roundToInt (st.brightness * 100) << " %";
        if (song) stages << ", " << st.lengthBars << " bars, plays: " << elementsText (elementsOf (s, Stage (i)));
    }
    auto pick = [&] (const juce::StringArray& from, int g) { return from[detail::geneIndex (s.genome[(size_t) g], from.size())]; };
    String parts;
    parts << "bass " << pick (bassStyles, gene::BassStyle) << ", pad " << pick (padRhythms, gene::PadRhythm) << ", arpeggio "
          << pick (arpRates, gene::ArpRate) << " " << pick (arpDirections, gene::ArpDirection) << " " << pick (arpPatterns, gene::ArpPattern);
    static const char* const added[] = { ", counter voice in long notes", ", lead melody", ", second arpeggio in the gaps of the first" };
    for (size_t i = 0; i < s.voices.size(); ++i) if (s.voices[i].on) parts << added[i];
    if (s.kick.on) parts << ", " << elementsText (elementsOf (s) & (15 << 6)) << " with a kick on every beat";
    for (size_t i = 0; i < 3; ++i)
        if (s.layerSounds[i].size() && s.layerSounds[i].find (':') == std::string::npos)   // a name, not a place on the plant
            parts << (i == 0 ? "; sounds: bass " : i == 1 ? ", pad " : ", arpeggio ") << u8 (s.layerSounds[i]);
    const auto state = obj ({ { "key", keyName (s) + " " + scaleName (scaleOf (s)) },
                              { s.turns > 0 ? "chords_by_bar" : "chords_one_per_bar", chordsText (s) }, { "parts", parts }, { "stages", stages },
                              { "style", u8 (progressions()[size_t (s.progression)].group) } });
    return juce::JSON::toString (obj ({ { "model", "typesafe/jev-1.13" }, { "state", state }, { "questions", obj ({
        { "harmony", choice ("Judge as an experienced producer. The loop repeats. Does each chord lead to the next by function, and does the last chord lead back to the first?",
                             "every step has a clear harmonic function and the loop closes well", "some steps wander without function, or the loop does not close") },
        { "parts", choice ("Do the bass, pad and arpeggio patterns work together in this style?",
                           "the patterns complement each other", "the patterns get in each other's way or do not fit the style") },
        { "stages", choice ("Do the stages build up sensibly from first to last?",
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
    auto r = checking_ ? checkKey() : req_.listen && req_.scene ? listen() : req_.bar.on ? composeBar() : ! req_.parts.lanes.empty() ? composeParts() : compose();
    req_.scene = nullptr;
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

var answerOf (const Reply& r)
{
    // OpenRouter reports some errors with status 200 and without choices; var[0] on that would crash.
    const auto body = juce::JSON::parse (r.body);
    const auto* choices = body["choices"].getArray();
    if (choices == nullptr || choices->isEmpty()) return {};
    return juce::JSON::parse (choices->getReference (0)["message"]["content"].toString());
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

// ---------------------------------------------------------------------------
// One bar: other chords or other notes, in a style the user chose
// ---------------------------------------------------------------------------
static String barText (const std::vector<std::pair<int, Chord>>& list, bool flat)
{
    String t;
    for (const auto& [pos, c] : list) t << (t.isEmpty() ? "" : ", ") << spelled (u8 (c.name()), flat) << (pos > 0 ? " on beat " + beatName (pos) : String());
    return t;
}
static String noteName (int p, bool flat) { return spelled (pitchClassName (p % 12), flat) + String (p / 12 - 1); }

String barBody (const Request& q, int direction)
{
    const auto& s = q.seed;
    const auto& b = q.bar;
    const bool flat = flatKey (s), notes = ! b.notes.empty();
    juce::StringArray names, beats { "1" };
    for (const auto& c : allowed (s)) names.addIfNotAlreadyThere (spelled (u8 (c.name()), flat));
    beats.addArray (beatNames (16));

    juce::NamedValueSet chord, idea, top;
    chord.set ("beat", words (beats));
    chord.set ("chord", words (names));
    idea.set ("name", obj ({ { "type", "string" } }));
    if (notes) idea.set ("pitches", obj ({ { "type", "array" }, { "items", obj ({ { "type", "integer" } }) } }));
    else idea.set ("chords", obj ({ { "type", "array" }, { "items", object (chord) } }));
    top.set ("ideas", obj ({ { "type", "array" }, { "items", object (idea) } }));

    String sys = "You are a producer and harmony expert for electronic music. Answer with JSON only. Give exactly 3 different ideas. name is a short German description of the idea, 2 to 4 words. ";
    if (notes)
        sys << "The user marked notes of one part in one bar and wants other pitches for them; rhythm and length stay. "
               "pitches holds one MIDI number for each marked note, in the same order. Stay in the key. Notes on a beat and long notes belong to the chord that sounds. "
               "The line has a direction and leads into the next bar.";
    else
        sys << "The user wants other chords for one bar of a loop. chords lists them in time order, the first one on beat 1. Between 1 and 4 chords. "
               "Each chord leads by function to the next, the first follows the bar before and the last leads into the bar after. Neighbouring chords differ. "
               "At least one idea is simple, at least one is bold.";
    String user;
    user << "Style: " << (b.style.isEmpty() ? String ("electronic") : b.style) << ". Key: " << keyName (s) << " " << scaleName (scaleOf (s)) << ". Bar before: " << barText (b.before, flat)
         << ". This bar now: " << barText (b.now, flat) << ". Bar after: " << barText (b.after, flat) << ". ";
    if (notes)
    {
        if (b.others.isNotEmpty()) user << "At the same time play: " << b.others << ". Leave them room and do not double them. ";
        user << "Marked notes of the " << b.part << ": ";
        for (const auto& n : b.notes) user << noteName (n.pitch, flat) << " (" << n.pitch << ") on beat " << String (n.at + 1.0, 2) << " for " << String (n.length, 2) << " beats; ";
    }
    static const char* const ways[] = { "Think of what this style does at a drop.", "Think of tension that is resolved in the next bar." };
    user << ways[direction % 2] << " Take " << int ((q.dice >> (direction * 8)) % 1000) << ".";

    juce::Array<var> messages { obj ({ { "role", "system" }, { "content", sys } }), obj ({ { "role", "user" }, { "content", user } }) };
    auto body = obj ({ { "model", q.model }, { "messages", messages }, { "max_tokens", 1200 },
                       { "response_format", obj ({ { "type", "json_schema" },
                           { "json_schema", obj ({ { "name", "bar" }, { "strict", true }, { "schema", object (top) } }) } }) },
                       { "provider", obj ({ { "require_parameters", true }, { "sort", "latency" }, { "data_collection", "deny" } }) } });
    for (const auto& m : models())
        if (q.model == m.id && m.effort != nullptr) body.getDynamicObject()->setProperty ("reasoning", obj ({ { "effort", m.effort } }));
    return juce::JSON::toString (body, true);
}

std::vector<BarIdea> barIdeas (const var& v, const Request& q)
{
    std::vector<BarIdea> out;
    const auto* list = v["ideas"].getArray();
    if (list == nullptr) return out;
    const bool flat = flatKey (q.seed);
    const auto chords = allowed (q.seed);
    juce::StringArray beats { "1" };
    beats.addArray (beatNames (16));
    const int key = detail::geneIndex (q.seed.genome[gene::Key], 12);
    const auto& steps = scaleSteps (scaleOf (q.seed));
    for (const auto& one : *list)
    {
        if (out.size() >= 4) break;
        BarIdea x;
        x.name = one["name"].toString().trim().substring (0, 40);
        bool ok = true;
        if (q.bar.notes.empty())
        {
            if (const auto* a = one["chords"].getArray())
                for (const auto& c : *a)
                {
                    const int pos = beats.indexOf (c["beat"].toString());
                    const auto it = std::find_if (chords.begin(), chords.end(), [&] (const Chord& k) { return c["chord"].toString() == spelled (u8 (k.name()), flat); });
                    if (pos < 0 || it == chords.end() || (! x.chords.empty() && pos <= x.chords.back().pos)) { ok = false; break; }
                    if (! x.chords.empty() && x.chords.back().degree == it->degree && x.chords.back().typeIndex == it->typeIndex) continue;
                    x.chords.push_back ({ 0, pos, it->degree, it->typeIndex });
                }
            ok = ok && ! x.chords.empty() && x.chords.size() <= 6 && x.chords.front().pos == 0;
            if (ok && x.chords.size() == q.bar.now.size())   // what is there already is no idea
                ok = ! std::equal (x.chords.begin(), x.chords.end(), q.bar.now.begin(), [] (const FixedChord& a, const auto& b)
                                   { return a.pos == b.first && a.degree == b.second.degree && a.typeIndex == b.second.typeIndex; });
        }
        else
        {
            const auto* a = one["pitches"].getArray();
            ok = a != nullptr && a->size() == (int) q.bar.notes.size();
            bool moved = false;
            for (int i = 0; ok && i < a->size(); ++i)
            {
                const auto& n = q.bar.notes[(size_t) i];
                const auto& raw = a->getReference (i);
                if (! (raw.isInt() || raw.isInt64() || raw.isDouble())) { ok = false; break; }
                int p = juce::roundToInt (juce::jlimit (-1000.0, 1000.0, (double) raw));
                if (std::abs (p - n.pitch) > 14) { ok = false; break; }
                const Chord* sounds = nullptr;
                for (const auto& c : q.bar.now) if (c.first * 0.25 <= n.at + 1e-6) sounds = &c.second;
                const bool heavy = std::abs (n.at - std::round (n.at)) < 0.03 || n.length >= 1.0;
                auto fits = [&] (int k)
                {
                    if (std::find (steps.begin(), steps.end(), ((k - key) % 12 + 12) % 12) == steps.end()) return false;
                    return ! heavy || sounds == nullptr || std::any_of (sounds->notes.begin(), sounds->notes.end(), [&] (int c) { return (c - k) % 12 == 0; });
                };
                for (int d = 0; d < 7; ++d)
                    if (fits (p - d) || fits (p + d)) { p = fits (p - d) ? p - d : p + d; break; }
                moved = moved || p != n.pitch;
                x.pitches.push_back (juce::jlimit (0, 127, p));
            }
            ok = ok && moved;
        }
        if (ok && std::none_of (out.begin(), out.end(), [&] (const BarIdea& o)
            { return o.pitches == x.pitches && o.chords.size() == x.chords.size() && std::equal (o.chords.begin(), o.chords.end(), x.chords.begin(), [] (auto& f, auto& g) { return f.pos == g.pos && f.degree == g.degree && f.typeIndex == g.typeIndex; }); }))
            out.push_back (std::move (x));
    }
    return out;
}

static String barJev (const Request& q, const BarIdea& x)
{
    const bool flat = flatKey (q.seed);
    const auto& steps = scaleSteps (scaleOf (q.seed));
    String now, line;
    if (x.pitches.empty())
        for (const auto& c : x.chords)
            now << (now.isEmpty() ? "" : ", ") << spelled (String (pitchClassName ((detail::geneIndex (q.seed.genome[gene::Key], 12) + steps[(size_t) c.degree]) % 12)) + chordTypes()[(size_t) c.typeIndex].suffix, flat)
                << (c.pos > 0 ? " on beat " + beatName (c.pos) : String());
    else
    {
        now = barText (q.bar.now, flat);
        for (size_t i = 0; i < x.pitches.size(); ++i) line << noteName (x.pitches[i], flat) << " on beat " << String (q.bar.notes[i].at + 1.0, 2) << "; ";
    }
    auto state = obj ({ { "key", keyName (q.seed) + " " + scaleName (scaleOf (q.seed)) }, { "bar_before", barText (q.bar.before, flat) }, { "this_bar", now },
                        { "bar_after", barText (q.bar.after, flat) }, { "style", q.bar.style } });
    if (line.isNotEmpty()) state.getDynamicObject()->setProperty ("notes_of_the_" + q.bar.part.replaceCharacter (' ', '_'), line);
    const char* ask = x.pitches.empty() ? "Judge as an experienced producer. Do the chords of this bar follow the bar before by function and lead into the bar after?"
                                        : "Judge as an experienced producer. Do these notes form a line that fits the chords of the bar and leads into the bar after?";
    return juce::JSON::toString (obj ({ { "model", "typesafe/jev-1.13" }, { "state", state }, { "questions", obj ({
        { "harmony", obj ({ { "type", "choice" }, { "instructions", ask }, { "criteria", obj ({ { "good", "it connects naturally on both sides" }, { "bad", "it sounds like a mistake between its neighbours" } }) } }) } }) } }), true);
}

Result Job::composeBar()
{
    Result res;
    if (req_.key.isEmpty()) req_.key = key::load();
    if (req_.key.isEmpty()) { res.note = u8 ("Der KI-Schlüssel ließ sich nicht lesen."); return res; }
    const auto answers = askAll ({ chatUrl }, { barBody (req_, 0), barBody (req_, 1) }, 8000);
    if (threadShouldExit()) return {};
    for (const auto& a : answers)
    {
        if (a.status != 200) continue;
        for (auto& x : barIdeas (answerOf (a), req_))
        {
            auto same = [&] (const BarIdea& o)
            {
                return o.pitches == x.pitches && o.chords.size() == x.chords.size()
                    && std::equal (o.chords.begin(), o.chords.end(), x.chords.begin(), [] (auto& f, auto& g) { return f.pos == g.pos && f.degree == g.degree && f.typeIndex == g.typeIndex; });
            };
            if (std::none_of (res.ideas.begin(), res.ideas.end(), same)) res.ideas.push_back (std::move (x));
        }
    }
    if (res.ideas.empty()) { res.note = troubleText (answers); return res; }
    juce::StringArray ask;
    for (const auto& x : res.ideas) ask.add (barJev (req_, x));
    const auto scores = askAll ({ jevUrl }, ask, 2500);
    if (threadShouldExit()) return {};
    bool any = false;
    for (size_t i = 0; i < res.ideas.size(); ++i)
        if (scores[i].status == 200)
        {
            const auto p = juce::JSON::parse (scores[i].body)["answers"]["harmony"]["probabilities"]["good"];
            if (p.isDouble() || p.isInt()) { res.ideas[i].jev = juce::jlimit (0.0, 1.0, (double) p); any = true; }
        }
    std::stable_sort (res.ideas.begin(), res.ideas.end(), [] (const BarIdea& a, const BarIdea& b) { return a.jev > b.jev; });
    if (any)
        res.ideas.erase (std::remove_if (res.ideas.begin(), res.ideas.end(), [] (const BarIdea& x) { return x.jev >= 0.0 && x.jev < kJevFloor; }), res.ideas.end());
    if (res.ideas.empty()) { res.note = u8 ("Kein Vorschlag der KI hat die Prüfung bestanden."); return res; }
    if (res.ideas.size() > 5) res.ideas.resize (5);
    res.ok = true;
    res.note = any ? u8 ("Vorschläge der KI, von Jev geprüft") : u8 ("Vorschläge der KI, nur mit festen Regeln geprüft");
    return res;
}

// ---------------------------------------------------------------------------
// Whole parts: a new track finds its place in the song, or finds it again after the
// chords have changed. The model sees every chord and every note that already plays.
// ---------------------------------------------------------------------------
struct Voice { const char* key; const char* what; int lo, hi, most; };
static const Voice& voiceOf (int lane)
{
    static const Voice v[] = {
        { "bass", "bass line, one note at a time, mostly roots with some fifths, octaves and leading notes", 28, 52, 12 },
        { "pad", "", 0, 0, 0 },
        { "arpeggio", "arpeggio, one note at a time, chord tones in a clear repeating pattern", 57, 88, 16 },
        { "harmony", "singing counter voice, long notes, moves by small steps against the bass, mostly thirds and sevenths of the chords", 55, 76, 6 },
        { "melody", "lead melody with a short motif that comes back, breathes and answers itself, no arpeggio", 64, 88, 10 },
        { "second_arpeggio", "second arpeggio that fills the gaps of the first one, chord tones, higher and lighter", 69, 98, 12 },
    };
    return v[juce::jlimit (0, 5, lane)];
}
static int lineBars (const Seed& s) { return juce::jlimit (1, 8, s.loopBars); }
static PlaySnapshot fullest (const Seed& s) { return buildSnapshot (s, s.stage (Stage::Bluehen).on ? Stage::Bluehen : s.currentStage); }

String notesText (std::vector<TextNote> notes, int bars, bool flat, int mostPerBar)
{
    std::stable_sort (notes.begin(), notes.end(), [] (const TextNote& a, const TextNote& b) { return a.at < b.at; });
    String t;
    for (int b = 0; b < bars; ++b)
    {
        String line;
        int count = 0;
        for (const auto& n : notes)
            if (n.at >= b * 4 - 0.01 && n.at < b * 4 + 3.99 && count++ < mostPerBar)
                line << (line.isEmpty() ? "" : ", ") << noteName (juce::jlimit (0, 127, n.pitch), flat) << " on " << String (n.at - b * 4 + 1.0, 2) << " for " << String (n.length, 2);
        if (line.isNotEmpty()) t << (t.isEmpty() ? "" : " | ") << "bar " << b + 1 << ": " << line;
    }
    return t;
}

// Chords by bar, and what each part plays that is not in `without`.
static String songText (const Request& q, const PlaySnapshot& snap, const std::vector<int>& without)
{
    const bool flat = flatKey (q.seed);
    const int bars = lineBars (q.seed);
    String t;
    t << "Key: " << keyName (q.seed) << " " << scaleName (scaleOf (q.seed)) << ". Chords by bar: ";
    int bar = -1;
    for (const auto& c : snap.arrangement.chords)
    {
        if (c.bar >= 16) break;
        const double at = c.startBeat - c.bar * 4;
        t << (c.bar != bar ? (bar < 0 ? "" : " | ") : ", ") << spelled (u8 (c.chord.name()), flat);
        if (at > 0.01) t << " on beat " << String (at + 1.0, 2);
        bar = c.bar;
    }
    t << ".";
    for (int lane = 0; lane < kNumLanes; ++lane)
    {
        if (std::find (without.begin(), without.end(), lane) != without.end()) continue;
        std::vector<TextNote> n;
        for (const auto& x : snap.notes) if (laneOf (x.part) == lane) n.push_back ({ x.pitch, x.startBeat, x.lengthBeats });
        if (n.empty()) continue;
        if (lane == 6)
        {
            // The rhythm the others have to lock into; two bars show it.
            t << "\nkick: on every beat.";
            for (const auto& [pitch, name] : { std::pair { kHatNote, "closed hat" }, { kOpenHatNote, "open hat" }, { kShakerNote, "shaker" }, { kClapNote, "clap" } })
            {
                String at;
                for (const auto& x : n) if (x.pitch == pitch && x.at < 7.99) at << (at.isEmpty() ? "" : ", ") << String (x.at + 1.0, 2);
                if (at.isNotEmpty()) t << " " << name << " on beats " << at << " (of 8).";
            }
        }
        else t << "\n" << voiceOf (lane).key << (lane == 1 ? " chords" : "") << ": " << notesText (std::move (n), lane == 1 ? juce::jmin (4, bars) : bars, flat, 16);
    }
    if (q.parts.around.isNotEmpty()) t << "\nOther tracks of the song:\n" << q.parts.around;
    return t;
}

String partsBody (const Request& q, int direction)
{
    const auto& s = q.seed;
    const int bars = lineBars (s);
    // One bar is a list of notes, a note is [start, length, pitch], times in sixteenths.
    const auto whole = obj ({ { "type", "integer" } });
    const auto note = obj ({ { "type", "array" }, { "items", whole } });
    const auto part = obj ({ { "type", "array" }, { "items", obj ({ { "type", "array" }, { "items", note } }) } });
    juce::NamedValueSet top;
    String wanted;
    for (const int lane : q.parts.lanes)
    {
        const auto& v = voiceOf (lane);
        top.set (v.key, part);
        wanted << "\n" << v.key << ": " << v.what << ". MIDI pitches " << v.lo << " to " << v.hi << ", at most " << v.most << " notes in a bar.";
    }
    String sys = "You are a producer and composer of electronic music. A song already plays; you write new parts that belong to it. Answer with JSON only. "
                 "Each part is a list of exactly the requested number of bars, each bar a list of notes, each note [start, length, pitch]: start 0 to 15 and length 1 to 32 in sixteenths, pitch as a MIDI number. "
                 "Notes on a beat and long notes belong to the chord that sounds then, short notes between them may pass through the scale. "
                 "Listen to what is there: play where the others leave room, answer their rhythm, avoid their register, never double another part note for note. "
                 "The kick marks every beat and beat 1 of each bar is where all parts meet: each part starts with a note at start 0 in bar 1 and at the beginning of every phrase, and stays locked to the grid of the drums. "
                 "Repeat a motif so that one remembers it, vary its ending, and let the last bar lead back into the first.";
    String user;
    user << "Style: " << (q.parts.style.isEmpty() ? String ("electronic") : q.parts.style) << ".\n" << songText (q, fullest (s), q.parts.lanes)
         << "\n\nWrite " << bars << (bars == 1 ? " bar" : " bars") << " for:" << wanted << "\n";
    static const char* const ways[] = { "Simple and memorable, with space.", "Lively, with syncopation and a clear high point." };
    if (q.hint.isNotEmpty()) user << "The lines before were refused: " << q.hint << ". Do better there. ";
    user << ways[direction % 2] << " Take " << int ((q.dice >> (direction * 8)) % 1000) << ".";
    juce::Array<var> messages { obj ({ { "role", "system" }, { "content", sys } }), obj ({ { "role", "user" }, { "content", user } }) };
    auto body = obj ({ { "model", q.model }, { "messages", messages }, { "max_tokens", 1500 + 1500 * (int) q.parts.lanes.size() },
                       { "response_format", obj ({ { "type", "json_schema" },
                           { "json_schema", obj ({ { "name", "parts" }, { "strict", true }, { "schema", object (top) } }) } }) },
                       { "provider", obj ({ { "require_parameters", true }, { "sort", "latency" }, { "data_collection", "deny" } }) } });
    for (const auto& m : models())
        if (q.model == m.id && m.effort != nullptr) body.getDynamicObject()->setProperty ("reasoning", obj ({ { "effort", m.effort } }));
    return juce::JSON::toString (body, true);
}

bool partLines (const var& v, const Request& q, std::vector<Line>& out, String& why)
{
    out.clear();
    const int bars = lineBars (q.seed), key = detail::geneIndex (q.seed.genome[gene::Key], 12), up = (key + 6) % 12 - 6;
    for (const int lane : q.parts.lanes)
    {
        const auto& voice = voiceOf (lane);
        const auto* list = v[voice.key].getArray();
        if (list == nullptr || list->size() < bars) { why = String ("too few bars for ") + voice.key; return false; }
        Line line { partOfLane (lane), bars, {} };
        int filled = 0;
        for (int b = 0; b < bars; ++b)
        {
            const auto* notes = list->getReference (b).getArray();
            if (notes == nullptr) { why = String ("bad bar for ") + voice.key; return false; }
            int count = 0;
            std::set<int> used;
            for (const auto& n : *notes)
            {
                if (! n.isArray() || n.size() < 3 || count >= 2 * voice.most) continue;
                const int at = (int) n[0], length = (int) n[1];
                int p = (int) n[2];
                if (at < 0 || at > 15 || length < 1 || p < 1 || p > 127) continue;
                while (p < voice.lo) p += 12;
                while (p > voice.hi) p -= 12;
                if (! used.insert (at).second) continue;        // these parts sing one note at a time
                line.notes.push_back ({ b, at * 0.25, juce::jmin (32, length) * 0.25, p - up, at % 8 == 0 ? 0.74f : at % 4 == 0 ? 0.68f : 0.6f });
                ++count;
            }
            filled += count > 0;
        }
        // Everybody starts on the one: at the beginning, and wherever a phrase begins a little late.
        for (int b = 0; b < bars; ++b)
        {
            const bool phrase = b % 2 == 0 || lane == 0 || lane == 3;
            LineNote* first = nullptr;
            for (auto& n : line.notes) if (n.bar == b && (first == nullptr || n.at < first->at)) first = &n;
            if (first == nullptr || first->at < 0.01 || ! (b == 0 || (phrase && first->at <= 1.0))) continue;
            first->length += first->at;
            first->at = 0.0;
            first->velocity = 0.74f;
        }
        if (filled * 2 < bars) { why = String ("too few notes for ") + voice.key; return false; }
        // One voice: a note ends where the next one begins.
        std::stable_sort (line.notes.begin(), line.notes.end(), [] (const LineNote& a, const LineNote& b) { return a.bar * 4 + a.at < b.bar * 4 + b.at; });
        for (size_t i = 0; i < line.notes.size(); ++i)
        {
            auto& n = line.notes[i];
            const double next = i + 1 < line.notes.size() ? line.notes[i + 1].bar * 4 + line.notes[i + 1].at : bars * 4.0;
            n.length = juce::jmin (n.length, next - n.bar * 4 - n.at);
        }
        out.push_back (std::move (line));
    }
    return ! out.empty();
}

String partsJev (const Request& q, const std::vector<Line>& lines)
{
    auto s = q.seed;
    for (const auto& l : lines) s.lines.push_back (l);
    sanitise (s);
    const auto snap = fullest (s);
    auto choice = [] (const char* ask, const char* good, const char* bad)
    { return obj ({ { "type", "choice" }, { "instructions", ask }, { "criteria", obj ({ { "good", good }, { "bad", bad } }) } }); };
    String fresh;
    for (const int lane : q.parts.lanes)
    {
        std::vector<TextNote> n;
        for (const auto& x : snap.notes) if (laneOf (x.part) == lane) n.push_back ({ x.pitch, x.startBeat, x.lengthBeats });
        fresh << voiceOf (lane).key << ": " << notesText (std::move (n), lineBars (s), flatKey (s), 16) << "\n";
    }
    return juce::JSON::toString (obj ({ { "model", "typesafe/jev-1.13" },
        { "state", obj ({ { "song", songText (q, snap, q.parts.lanes) }, { "new_parts", fresh }, { "style", q.parts.style } }) },
        { "questions", obj ({
            { "harmony", choice ("Judge as an experienced producer. Do the new parts fit the chords and the key of the song, bar by bar?",
                                 "the notes support the chords and passing notes are resolved", "several notes clash with the chords") },
            { "parts", choice ("Do the new parts belong to the parts that already play, in rhythm and register?",
                               "they complement each other and leave room", "they get in each other's way or ignore each other") } }) } }), true);
}

// Which of the questions a refused proposal failed, as advice for the next round.
static String weakness (const var& scores)
{
    String t;
    static const std::pair<const char*, const char*> what[] = { { "harmony", "the harmony did not lead or notes clashed with the chords" },
                                                                { "parts", "the parts got in each other's way" }, { "stages", "the course did not build up" } };
    for (const auto& [q, words] : what)
        if (const auto p = scores["answers"][q]["probabilities"]["good"]; (p.isDouble() || p.isInt()) && (double) p < 0.5) t << (t.isEmpty() ? "" : "; ") << words;
    return t.isEmpty() ? String ("it was not convincing") : t;
}

// Lines for q.parts.lanes. Jev refuses until they fit, at most kRounds times.
bool Job::findLines (Request q, Result& res)
{
    double own = -2.0;   // Jev on what Keimling plays there by itself, asked once
    const auto begin = juce::Time::getMillisecondCounter();
    for (int round = 0; round < kRounds; ++round)
    {
        const auto answers = askAll ({ chatUrl }, { partsBody (q, 0), partsBody (q, 1) }, 20000);
        if (threadShouldExit()) return false;
        std::vector<std::vector<Line>> good;
        for (const auto& a : answers)
        {
            std::vector<Line> lines;
            String why;
            if (a.status != 200) continue;
            if (partLines (answerOf (a), q, lines, why)) good.push_back (std::move (lines));
            else res.log.add (why);
        }
        if (good.empty())
        {
            res.note = troubleText (answers);
            if (std::none_of (answers.begin(), answers.end(), [] (const Reply& a) { return a.status == 200; })) return false;
        }
        else
        {
            juce::StringArray ask;
            for (const auto& g : good) ask.add (partsJev (q, g));
            if (own < -1.5) ask.add (partsJev (q, {}));
            const auto scores = askAll ({ jevUrl }, ask, 4000);
            if (threadShouldExit()) return false;
            auto score = [&] (size_t i) { return scores[i].status == 200 ? jevScore (juce::JSON::parse (scores[i].body)) : -1.0; };
            if (own < -1.5) own = score (good.size());
            size_t best = 0;
            for (size_t i = 0; i < good.size(); ++i)
            {
                res.log.add ("jev " + String (score (i), 2) + " against " + String (own, 2));
                if (score (i) > score (best)) best = i;
            }
            res.jev = score (best);
            const double bar = own < 0.0 ? kJevAccept : juce::jlimit (kJevFloor, kJevAccept, own);
            if (res.jev < 0.0 || res.jev >= bar) { res.lines = std::move (good[best]); return true; }
            res.note = u8 ("Jev hat die Linien der KI abgelehnt.");
            q.hint = weakness (juce::JSON::parse (scores[best].body));
        }
        q.dice = q.dice * 31 + 0x51ED270B;
        if (juce::Time::getMillisecondCounter() - begin > 25000) break;
    }
    return false;
}

Result Job::composeParts()
{
    Result res;
    if (req_.key.isEmpty()) req_.key = key::load();
    if (req_.key.isEmpty()) { res.note = u8 ("Der KI-Schlüssel ließ sich nicht lesen."); return res; }
    if (! findLines (req_, res)) return res;
    res.ok = true;
    res.note = res.jev < 0.0 ? u8 ("Von der KI an das Stück angepasst, nur mit festen Regeln geprüft") : u8 ("Von der KI an das Stück angepasst, von Jev geprüft");
    res.seed = req_.seed;
    for (const auto& l : res.lines)
    {
        if (const int lane = laneOf (l.part); lane >= 0 && lane < (int) res.seed.sequences.size()) res.seed.sequences[(size_t) lane].clear();
        res.seed.lines.push_back (l);
    }
    sanitise (res.seed);
    hear (res);
    return res;
}

// The chords stand; now every part of the song gets a line over them. Lanes the user gave a
// sequence keep it, sequences follow the chords by themselves.
void Job::writeSong (Result& song)
{
    Request q = req_;
    q.seed = song.seed;
    q.seed.lines.clear();       // were written over the old chords
    q.parts.lanes.clear();
    const int has = elementsOf (q.seed);
    for (const int lane : { 0, 2, 3, 4, 5 })
        if ((has >> lane & 1) && q.seed.sequences[(size_t) lane].empty()) q.parts.lanes.push_back (lane);
    song.seed.lines.clear();
    if (q.parts.lanes.empty()) return;
    Result lines;
    if (findLines (std::move (q), lines))
    {
        song.seed.lines = std::move (lines.lines);
        sanitise (song.seed);
        song.note << u8 (", mit neuen Linien für ") << (int) song.seed.lines.size() << (song.seed.lines.size() == 1 ? " Spur" : " Spuren");
    }
    else song.note << u8 (", die Linien spielt Keimling selbst");
    for (const auto& l : lines.log) song.log.add (l);
}

// Jev reads, it does not hear. So the finished song is played to a model that does, at its peak where
// everybody plays. What it does not like is changed and played once more, and the better version stays.
// Pitch and beat need no ear: accord::settle() has put every note into the chord and on the grid.
void Job::hear (Result& r)
{
    if (! req_.player) return;
    const auto gone = [this] { return threadShouldExit(); };
    auto judged = [&] (const Seed& s, Verdict& v) -> bool
    {
        const auto take = play (s, *req_.player, s.stage (Stage::Bluehen).on ? Stage::Bluehen : s.currentStage, 0, juce::jmin (4, s.loopBars), gone);
        if (gone()) return false;
        juce::StringArray bodies;
        for (int i = 0; i < kListeners; ++i) bodies.add (hearBody (s, *req_.player, take));
        const auto answers = askAll ({ chatUrl }, bodies, 15000);
        if (gone()) return false;
        std::vector<Verdict> all;
        bool reached = false;
        for (const auto& a : answers)
        {
            Verdict one;
            String why;
            reached = reached || a.status == 200;
            if (a.status == 200 && readVerdict (answerOf (a), one, why)) all.push_back (one);
            else r.log.add ("ear: " + (why.isEmpty() ? "status " + String (a.status) : why));
        }
        if (! all.empty()) { v = agreed (std::move (all)); return true; }
        if (! reached) r.note << u8 (". Angehört hat es die KI nicht: ") << troubleText (answers);
        return false;
    };
    listening_ = true;
    Verdict first, second;
    if (judged (r.seed, first))
    {
        r.log.add ("ear " + String (first.score(), 2));
        // A track was added: the others keep their notes and sounds, only the balance may move.
        for (int lane = 0; lane < 6 && ! req_.parts.lanes.empty(); ++lane)
            if (auto& f = first.fault[(size_t) lane]; f > Fault::tooQuiet && std::find (req_.parts.lanes.begin(), req_.parts.lanes.end(), lane) == req_.parts.lanes.end()) f = Fault::none;
        auto better = r.seed;
        const auto done = mend (better, first, req_.dice);
        if (done.isEmpty()) r.note << u8 (". Die KI hat das Stück angehört, es passt zusammen");
        else if (judged (better, second) && second.score() >= first.score() - 0.02)
        {
            r.log.add ("ear again " + String (second.score(), 2));
            r.seed = std::move (better);
            r.mended = true;
            r.note << u8 (". Nach dem Anhören geändert: ") << done;
        }
        else if (! gone()) r.note << u8 (". Die KI hat das Stück angehört, eine Änderung klang nicht besser");
    }
    listening_ = false;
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
    String hint;
    const auto begin = juce::Time::getMillisecondCounter();
    for (int round = 0; round < kRounds; ++round)
    {
        juce::StringArray bodies;
        Request q = req_;
        q.hint = hint;
        q.dice += (uint64_t) round * 0x51ED270B;
        for (int i = 0; i < 3; ++i) bodies.add (requestBody (q, i));
        const auto answers = askAll ({ chatUrl }, bodies, q.song ? 14000 : 8000);
        if (threadShouldExit()) return {};

        std::vector<Result> good;
        std::vector<std::array<km::Character, 3>> tastes;
        for (const auto& a : answers)
        {
            if (a.status != 200) continue;
            const auto v = answerOf (a);
            Result r;
            std::array<km::Character, 3> taste {};
            String why;
            q.dice = q.dice * 31 + 7;
            if (! v.isObject() || ! applyProposal (v, q, r.seed, taste, why)) { res.log.add (v.isObject() ? why : String ("no JSON")); continue; }
            r.judge = judge (r.seed).score;
            r.check = v["check"].toString().trim().substring (0, 160);
            good.push_back (std::move (r));
            tastes.push_back (taste);
        }
        if (! good.empty())
        {
            juce::StringArray ask;
            for (const auto& g : good) ask.add (jevBody (g.seed, q.song));
            // What the user would get otherwise. A proposal has to be at least as good.
            if (own < 0.0) ask.add (jevBody (q.turnsOnly ? q.seed : vary (q.seed, q.dice), q.song));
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
                if (q.everything && q.scene)
                    res.seed.layerSounds = km::growLayers (q.scene->dna, tastes[size_t (best - good.data())], (juce::uint32) q.dice, q.scene->sound);
                res.ok = true;
                if (q.turnsOnly) res.note = anyJev ? u8 ("Akkordwechsel von der KI, von Jev geprüft") : u8 ("Akkordwechsel von der KI, nur mit festen Regeln geprüft");
                else res.note = anyJev ? u8 ("KI-Vorschlag, von Jev geprüft") : u8 ("KI-Vorschlag, nur mit festen Regeln geprüft");
                if (q.song) writeSong (res);
                if (threadShouldExit()) return {};
                if (q.song) hear (res);
                if (threadShouldExit()) return {};
                return res;
            }
            res.note = u8 ("Kein Vorschlag der KI hat die Prüfung bestanden.");
            hint = weakness (juce::JSON::parse (scores[0].body));
        }
        else
        {
            res.note = troubleText (answers);
            if (! res.log.isEmpty()) hint = res.log[res.log.size() - 1];
            if (std::none_of (answers.begin(), answers.end(), [] (const Reply& a) { return a.status == 200; })) return res;  // asking again would not help
        }
        if (juce::Time::getMillisecondCounter() - begin > (q.song ? 25000u : 5000u)) return res;
    }
    return res;
}

// Render, measure, let the model listen, let Jev compare its words with the measurements,
// then grow. One analysis at a time: a second one in parallel only made both slower.
Result Job::listen()
{
    Result res;
    if (req_.key.isEmpty()) req_.key = key::load();
    if (req_.key.isEmpty()) { res.note = u8 ("Der KI-Schlüssel ließ sich nicht lesen."); return res; }
    const auto& sc = *req_.scene;
    const auto gone = [this] { return threadShouldExit(); };
    const auto sound = render (sc, 6.0f, gone);
    if (gone()) return {};
    const auto facts = factsText (sc, req_.seed, sound);
    const auto begin = juce::Time::getMillisecondCounter();
    for (int round = 0; round < 2; ++round)
    {
        const auto answers = askAll ({ chatUrl }, { listenBody (sc, sound, facts, int (req_.dice % 2) ^ round, req_.dice) }, 25000);
        if (gone()) return {};
        Analysis an;
        String why;
        if (answers[0].status != 200)
        {
            res.note = troubleText (answers);
            return res;
        }
        if (! readAnalysis (answerOf (answers[0]), an, why))
        {
            res.log.add (why);
            res.note = troubleText (answers);
        }
        else
        {
            const auto r = askAll ({ jevUrl }, { jevEarBody (sc, facts, an) }, 4000);
            if (gone()) return {};
            res.jev = r[0].status == 200 ? jevEarScore (juce::JSON::parse (r[0].body)) : -1.0;
            res.log.add ("jev " + String (res.jev, 2));
            if (res.jev >= kJevEar || res.jev < 0.0)
            {
                Rng rng (req_.dice);   // the model has its favourites, a little chance keeps the sounds apart
                for (auto& t : an.target)
                    for (auto& x : t) x = juce::jlimit (0.0f, 1.0f, x + 0.3f * float (rng.uniform() - 0.5));
                const auto grown = km::growLayers (sc.dna, an.target, (juce::uint32) req_.dice, sc.sound);
                res.seed = req_.seed;
                for (size_t i = 0; i < 3; ++i)
                    if (sc.grow[i]) res.seed.layerSounds[i] = grown[i];
                res.heard = an.heard;
                res.issue = an.issue;
                res.ok = true;
                res.note = an.summary.isNotEmpty() ? an.summary : u8 ("Neue Klänge nach der Analyse der KI");
                if (res.jev < 0.0) res.note << u8 (" (Jev war nicht erreichbar.)");
                return res;
            }
            res.note = u8 ("Jev hat die Klanganalyse abgelehnt.");
        }
        if (juce::Time::getMillisecondCounter() - begin > 25000) break;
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
