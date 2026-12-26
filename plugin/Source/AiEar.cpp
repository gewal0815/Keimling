#include "AiEar.h"
#include "Factory.h"
#include "Kick.h"
#include "Synth.h"

#include <keimling/Accord.h>

#include <juce_audio_basics/juce_audio_basics.h>

namespace ai {
using juce::String;
using juce::var;
using namespace km;

static String u8 (const std::string& s) { return String::fromUTF8 (s.c_str()); }
static const char* const layerNames[] = { "bass", "pad", "arpeggio" };
static const char* const earModel = "qwen/qwen3.8-omni-flash";      // describes sounds, cheap and quick
// Judges a whole piece, kListeners times at once. 0.00015 dollars each and three seconds. It hears level faults as well as
// gemini-4-neon, which costs 120 times more, but no wrong notes. Those are measured, not heard (accord::settle).
static const char* const songModel = "meta/muse-ember-1.1";
static const juce::StringArray issues { "none", "too quiet", "too loud", "too dull", "too harsh", "muddy", "lifeless", "noisy", "out of tune", "does not fit" };

static var obj (std::initializer_list<std::pair<const char*, var>> list)
{
    auto* o = new juce::DynamicObject();
    for (const auto& p : list) o->setProperty (p.first, p.second);
    return var (o);
}
static var closedObject (std::initializer_list<std::pair<const char*, var>> props)
{
    juce::Array<var> need;
    for (const auto& p : props) need.add (p.first);
    return obj ({ { "type", "object" }, { "additionalProperties", false }, { "required", need }, { "properties", obj (props) } });
}

// ---------------------------------------------------------------------------
// Rendering, as in KeimlingProcessor::processBlock but without the live keys
// ---------------------------------------------------------------------------
Rendered render (const Scene& sc, float seconds, const std::function<bool()>& cancelled)
{
    Rendered out;
    constexpr int rate = 48000;                     // halved below, the synth sounds the same as in the app
    const int total = int (seconds * rate) / 128 * 128;
    const double perBeat = 60.0 / juce::jlimit (20.0, 400.0, sc.bpm) * rate;
    std::vector<float> mixL ((size_t) total), mixR ((size_t) total);
    auto halved = [] (const std::vector<float>& l, const std::vector<float>& r)
    {
        std::vector<float> m (l.size() / 2);
        for (size_t i = 0; i < m.size(); ++i)
        {
            const size_t k = 2 * i, prev = k > 0 ? k - 1 : 0;
            m[i] = 0.125f * (l[prev] + r[prev] + 2.0f * (l[k] + r[k]) + l[k + 1] + r[k + 1]);
        }
        return m;
    };
    for (size_t p = 0; p < 3 + sc.more.size(); ++p)
    {
        const bool extra = p >= 3;
        const size_t part = extra ? size_t (sc.more[p - 3].part) : p;
        const float gain = extra ? sc.more[p - 3].gain : sc.gain[p];
        struct Ev { int at, note; float vel; };
        std::vector<Ev> ev;
        for (double loop = 0.0; loop * perBeat < total; loop += juce::jmax (1.0, sc.loopBeats))
            for (const auto& n : sc.notes)
            {
                if (size_t (n.part) != part) continue;
                const int a = int ((loop + n.startBeat) * perBeat), b = int ((loop + n.startBeat + n.lengthBeats) * perBeat);
                if (a >= total) continue;
                const int note = juce::jlimit (0, 127, n.pitch + sc.transpose);
                ev.push_back ({ a, note, float (n.velocity) / 127.0f });
                ev.push_back ({ juce::jmax (a + 1, b), note, 0.0f });
            }
        std::stable_sort (ev.begin(), ev.end(), [] (const Ev& a, const Ev& b) { return a.at != b.at ? a.at < b.at : a.vel < b.vel; });
        auto syn = std::make_unique<Synth>();
        syn->prepare (rate);
        syn->setPatch (extra ? sc.more[p - 3].sound : sc.sound[p]);
        syn->provide();
        std::vector<float> L ((size_t) total), R ((size_t) total);
        size_t next = 0;
        for (int at = 0; at < total;)
        {
            if (cancelled()) return out;
            for (; next < ev.size() && ev[next].at <= at; ++next)
                if (ev[next].vel > 0.0f) syn->noteOn (ev[next].note, ev[next].vel);
                else syn->noteOff (ev[next].note);
            const int to = juce::jmin (total, at + 128);
            syn->render (L.data() + at, R.data() + at, to - at);
            at = to;
        }
        for (size_t i = 0; i < L.size(); ++i)
        {
            if (! std::isfinite (L[i]) || ! std::isfinite (R[i])) L[i] = R[i] = 0.0f;
            L[i] *= gain; R[i] *= gain;
            mixL[i] += L[i]; mixR[i] += R[i];
        }
        if (! extra) out.layer[p] = halved (L, R);
    }
    if (sc.reverb > 0.0f)
    {
        juce::Reverb rev;
        rev.setSampleRate (rate);
        juce::Reverb::Parameters rp;
        rp.roomSize = 0.35f + 0.6f * sc.reverbSize;
        rp.damping = 0.45f;
        rp.wetLevel = sc.reverb * 0.45f;
        rp.dryLevel = 0.5f;
        rp.width = 1.0f;
        rev.setParameters (rp);
        rev.processStereo (mixL.data(), mixR.data(), total);
    }
    out.mix = halved (mixL, mixR);
    out.rate = rate / 2;
    return out;
}

String wavBase64 (const std::vector<float>& mono, int rate)
{
    juce::MemoryOutputStream w;
    const int bytes = (int) mono.size() * 2;
    w.write ("RIFF", 4); w.writeInt (36 + bytes); w.write ("WAVEfmt ", 8);
    w.writeInt (16); w.writeShort (1); w.writeShort (1); w.writeInt (rate); w.writeInt (rate * 2); w.writeShort (2); w.writeShort (16);
    w.write ("data", 4); w.writeInt (bytes);
    for (const float x : mono) w.writeShort ((short) juce::roundToInt (juce::jlimit (-1.0f, 1.0f, x) * 32767.0f));
    return juce::Base64::toBase64 (w.getData(), w.getDataSize());
}

// ---------------------------------------------------------------------------
// What we know ourselves
// ---------------------------------------------------------------------------
static float loudness (const std::vector<float>& x)
{
    double s = 0.0;
    for (const float v : x) s += double (v) * v;
    return float (10.0 * std::log10 (s / juce::jmax ((size_t) 1, x.size()) + 1e-10));
}
static String percent (float v) { return String (juce::roundToInt (v * 100.0f)) + " %"; }

static String geneText (const Genome& g)
{
    // Names a sound designer knows. Everything else hardly matters for the ear.
    struct Show { int gene; const char* name; };
    static const Show show[] = {
        { O1W, "osc1 wave (0 sine, 1 triangle, 2 saw, 3 square)" }, { O1U, "unison voices" }, { O2L, "osc2 level" }, { O3L, "osc3 level" }, { SUB, "sub level" },
        { NL, "noise level" }, { FO, "wavefolder" }, { RS, "string resonator mix" }, { VW, "vowel filter mix" }, { CK, "attack click" }, { FM, "FM amount (0-8)" }, { F1T, "filter type (0 low-pass, 1 band-pass, 2 high-pass)" }, { F1C, "cutoff Hz" }, { F1R, "resonance" },
        { F1E, "filter envelope octaves" }, { AA, "attack s" }, { AD, "decay s" }, { AS, "sustain" }, { AR, "release s" }, { L1R, "LFO Hz" }, { L1C, "LFO to filter octaves" },
        { SP, "stereo width" }, { DR, "saturation" }, { CH, "chorus" }, { EM, "echo mix" }, { ET, "echo ms" } };
    String t;
    for (const auto& s : show)
    {
        const float v = mapGene (geneDefs()[(size_t) s.gene], g[(size_t) s.gene]);
        t << (t.isEmpty() ? "" : ", ") << s.name << " " << (std::abs (v) >= 10.0f ? String (juce::roundToInt (v)) : String (v, 2));
    }
    return t;
}

String factsText (const Scene& sc, const keimling::Seed& s, const Rendered& r)
{
    using namespace keimling;
    String t;
    const auto& prog = progressions()[size_t (s.progression)];
    const auto& st = s.stage (s.currentStage);
    t << "Key " << pitchClassName (keimling::detail::geneIndex (s.genome[gene::Key], 12)) << " "
      << scaleName (ScaleType (keimling::detail::geneIndex (s.genome[gene::Scale], int (ScaleType::Count)))) << ", " << juce::roundToInt (sc.bpm) << " BPM";
    if (*prog.group) t << ", style " << u8 (prog.group);
    t << ". Stage " << stageName (s.currentStage) << ": loudness " << percent (st.velocity) << ", brightness " << percent (st.brightness) << ", density " << percent (st.density)
      << ". Reverb " << percent (sc.reverb) << ", room size " << percent (sc.reverbSize) << ".";
    if (sc.macros.isNotEmpty()) t << " Macros: " << sc.macros << ".";
    if (! sc.more.empty() || sc.kick)
    {
        t << " Also in the mix, with sounds that stay as they are: ";
        for (size_t i = 0; i < sc.more.size(); ++i) t << (i ? ", " : "") << sc.more[i].name;
        if (sc.kick) t << (sc.more.empty() ? "" : ", ") << "drums with a kick on every beat (not in the recording)";
        t << ". Leave them room.";
    }
    t << "\nDNA of the seed: " << geneText (sc.dna) << ".";
    for (size_t i = 0; i < 3; ++i)
    {
        std::vector<int> played;
        for (const auto& n : sc.notes) if (size_t (n.part) == i) played.push_back (n.pitch);
        std::sort (played.begin(), played.end());
        const int note = played.empty() ? layerNote ((int) i) : juce::jlimit (24, 100, played[played.size() / 2] + sc.transpose);
        const auto h = listen (sc.sound[i], note);
        t << "\n" << layerNames[i] << " (" << sc.source[i] << ")";
        if (sc.gain[i] <= 0.0f) t << " is muted";
        t << ". Measured: loudness in the mix " << juce::roundToInt (loudness (r.layer[i])) << " dB, in tune " << percent (h.tune) << ", brightness centre " << juce::roundToInt (h.bright)
          << " Hz, noise share " << percent (h.noise) << ", energy below 150 Hz " << percent (h.low) << ", attack " << String (h.attack, 2) << " s, still sounding after holding "
          << percent (h.sustain) << ", fades in " << String (h.tail, 1) << " s, movement " << percent (h.movement) << ", stereo " << percent (h.width)
          << ". Settings: " << geneText (sc.sound[i]) << ".";
    }
    return t;
}

// ---------------------------------------------------------------------------
// Question and answer
// ---------------------------------------------------------------------------
var characterSchema()
{
    juce::Array<var> v;
    for (int i = 0; i <= 10; ++i) v.add (i);
    const auto number = obj ({ { "type", "integer" }, { "enum", v } });
    auto* o = new juce::DynamicObject();
    const var props (o);
    juce::Array<var> need;
    for (int i = 0; i < numTraits; ++i) { o->setProperty (traitName (i), number); need.add (traitName (i)); }
    return obj ({ { "type", "object" }, { "additionalProperties", false }, { "required", need }, { "properties", props } });
}

bool readCharacter (const var& v, Character& c)
{
    for (int i = 0; i < numTraits; ++i)
    {
        const auto x = v[traitName (i)];
        if (! (x.isInt() || x.isInt64() || x.isDouble())) return false;
        c[(size_t) i] = (float) juce::jlimit (0.0, 10.0, (double) x) / 10.0f;
    }
    return true;
}

const char* traitHelp()
{
    return "Numbers from 0 to 10: brightness 0 dark to 10 brilliant, warmth, soft_attack 0 immediate to 10 fades in slowly, length 0 short pluck to 10 long and sustained, "
           "motion of filter and tone, grit 0 clean to 10 distorted, stereo_width, air 0 none to 10 breathy noise, metallic 0 none to 10 bell-like, space 0 dry to 10 echoes.";
}

const char* mood (uint64_t dice)
{
    static const char* const moods[] = { "warm and analogue", "glassy", "gritty", "airy", "dark and deep", "shimmering", "percussive and dry", "dreamy",
        "raw and edgy", "soft and rounded", "metallic", "pulsing", 
        "hollow and woody", "wide and cinematic", "clean and minimal", "vintage and wobbly" };
    return moods[keimling::Rng (dice).next() % std::size (moods)];
}

String listenBody (const Scene& sc, const Rendered& r, const String& facts, int direction, uint64_t dice)
{
    const auto text = obj ({ { "type", "string" } });
    juce::Array<var> iss;
    for (const auto& i : issues) iss.add (i);
    const auto layer = closedObject ({ { "heard", text }, { "issue", obj ({ { "type", "string" }, { "enum", iss } }) }, { "target", characterSchema() } });
    const auto schema = closedObject ({ { "bass", layer }, { "pad", layer }, { "arpeggio", layer }, { "summary_german", text } });

    juce::Array<var> content;
    auto say = [&] (const String& t) { content.add (obj ({ { "type", "text" }, { "text", t } })); };
    auto play = [&] (const std::vector<float>& x) { content.add (obj ({ { "type", "input_audio" }, { "input_audio", obj ({ { "data", wavBase64 (x, r.rate) }, { "format", "wav" } }) } })); };
    // Each layer alone at a level one can judge, the mix as it is.
    for (size_t i = 0; i < 3; ++i)
    {
        auto x = r.layer[i];
        float peak = 0.0f;
        for (const float v : x) peak = juce::jmax (peak, std::abs (v));
        if (peak < 1e-4f) { say (String ("The ") + layerNames[i] + " alone is silent."); continue; }
        x.resize (juce::jmin (x.size(), size_t (r.rate * 4)));
        for (auto& v : x) v *= 0.6f / peak;
        say (String ("The ") + layerNames[i] + " alone, turned up:");
        play (x);
    }
    say ("All together with effects, as the user hears it:");
    play (r.mix);
    String wanted;
    for (size_t i = 0; i < 3; ++i) if (sc.grow[i]) wanted << (wanted.isEmpty() ? "" : ", ") << layerNames[i];
    String ask;
    ask << "Measurements and settings:\n" << facts << "\n\n"
        << (direction == 0 ? "Plan new sounds that keep the mood of the music, cure every issue and are clearly more interesting than now."
                           : "Plan new sounds with a clearly different character that still fits key, tempo and style.")
        << " Lean towards \"" << mood (dice) << "\" for one layer and \"" << mood (dice / 16 + 7) << "\" for another where it fits. New sounds will be made for: " << wanted << ". Answer as JSON.";
    say (ask);
    const String sys = String ("You are a sound designer with good ears. You hear a loop from a synthesizer: bass, pad and arpeggio alone, then together. "
                       "For each layer write what you really hear in one short sentence (heard), the main issue, and the target for its new sound as numbers from 0 to 10. "
                       "The measurements are exact: never contradict them. "
                       "Bass, pad and arpeggio must differ clearly from each other and leave each other room. Use the whole range of numbers. "
                       "summary_german: one German sentence of at most 25 words for the user: what you heard and what you change. "
                       "Write heard in German too. ") + String (traitHelp());
    const juce::Array<var> messages { obj ({ { "role", "system" }, { "content", sys } }), obj ({ { "role", "user" }, { "content", content } }) };
    return juce::JSON::toString (obj ({ { "model", earModel }, { "messages", messages }, { "max_tokens", 1500 },
        { "reasoning", obj ({ { "effort", "none" } }) },          // thinking first takes 20 to 30 s instead of 8 and hears no better
        { "response_format", obj ({ { "type", "json_schema" }, { "json_schema", obj ({ { "name", "analysis" }, { "strict", true }, { "schema", schema } }) } }) },
        { "provider", obj ({ { "require_parameters", true }, { "data_collection", "deny" } }) } }), true);
}

static String tidy (const String& t, int most)
{
    const auto s = t.replaceCharacters ("\r\n\t", "   ").trim();
    return s.length() > most ? s.substring (0, most - 1).trim() + String::charToString (0x2026) : s;
}

bool readAnalysis (const var& answer, Analysis& a, String& why)
{
    const var v = answer.isArray() && answer.size() > 0 ? answer[0] : answer;   // the model sometimes wraps its answer
    for (size_t i = 0; i < 3; ++i)
    {
        const auto x = v[layerNames[i]];
        a.heard[i] = tidy (x["heard"].toString(), 220);
        a.issue[i] = x["issue"].toString();
        if (a.heard[i].isEmpty() || ! issues.contains (a.issue[i])) { why = String ("bad description of ") + layerNames[i]; return false; }
        if (! readCharacter (x["target"], a.target[i])) { why = String ("bad target for ") + layerNames[i]; return false; }
    }
    a.summary = tidy (v["summary_german"].toString(), 220);
    return true;
}

String jevEarBody (const Scene& sc, const String& facts, const Analysis& a)
{
    auto choice = [] (const char* ask, const char* good, const char* bad)
    { return obj ({ { "type", "choice" }, { "instructions", ask }, { "criteria", obj ({ { "good", good }, { "bad", bad } }) } }); };
    String heard, plan;
    for (size_t i = 0; i < 3; ++i)
    {
        heard << layerNames[i] << ": " << a.heard[i] << " Issue: " << a.issue[i] << ". ";
        if (! sc.grow[i]) continue;
        plan << layerNames[i] << ":";
        for (int t = 0; t < numTraits; ++t) plan << " " << traitName (t) << " " << juce::roundToInt (a.target[i][(size_t) t] * 10.0f) << (t + 1 < numTraits ? "," : ". ");
    }
    return juce::JSON::toString (obj ({ { "model", "typesafe/jev-1.13" },
        { "state", obj ({ { "measurements_and_settings", facts }, { "analysis_by_a_listener", heard }, { "plan_for_new_sounds_0_to_10", plan } }) },
        { "questions", obj ({
            { "analysis", choice ("Compare the listener's analysis with the exact measurements and settings of the same layers.",
                                  "the analysis agrees with the measurements", "the analysis contradicts the measurements or describes another sound") },
            { "plan", choice ("Judge the plan as an experienced sound designer. Does it suit the roles of bass, pad and arpeggio, the style and the tempo, and does it deal with the issues?",
                              "the plan gives three fitting sounds that leave each other room", "the plan does not suit the roles or makes the issues worse") } }) } }), true);
}

double jevEarScore (const var& v)
{
    auto good = [&] (const char* q) -> double
    {
        const auto p = v["answers"][q]["probabilities"]["good"];
        return p.isDouble() || p.isInt() ? juce::jlimit (0.0, 1.0, (double) p) : -1.0;
    };
    const double a = good ("analysis"), p = good ("plan");
    if (a < 0.0 || p < 0.0) return juce::jmax (a, p);
    return 0.5 * juce::jmin (a, p) + 0.25 * (a + p);   // one bad half cannot hide behind the other
}

// ---------------------------------------------------------------------------
// The finished song
// ---------------------------------------------------------------------------
static const char* const laneNames[] = { "bass", "pad", "arpeggio", "harmony", "melody", "second_arpeggio" };
static const char* const laneGerman[] = { "Bass", "Fläche", "Arpeggio", "Harmonie", "Melodie", "zweites Arpeggio" };
static const juce::StringArray faults { "none", "too loud", "too quiet", "wrong notes", "too busy", "sound does not fit" };
static int kindOfLane (int lane) { return lane < 3 ? lane : lane == 3 ? 1 : 2; }

static Genome soundOf (const keimling::Seed& s, const Player& pl, int lane, float brightness)
{
    const auto& text = lane < 3 ? s.layerSounds[(size_t) lane] : s.voices[(size_t) lane - 3].sound;
    Genome g = pl.own[(size_t) lane];
    if (const auto* named = balancedSound (text, kindOfLane (lane))) g = *named;
    else if (const auto grown = parseGrown (text); grown.on) g = grownSound (grown, pl.dna);
    g[F1C] = juce::jlimit (0.0f, 1.0f, g[F1C] + (brightness - 0.5f) * 0.4f);
    fitLane (g, kindOfLane (lane), pl.bpm, s.kick.on);
    return g;
}

Take play (const keimling::Seed& s, const Player& pl, keimling::Stage stage, int fromBar, int bars, const std::function<bool()>& cancelled)
{
    using namespace keimling;
    Take out;
    constexpr int rate = 48000, block = 64;
    const auto snap = buildSnapshot (s, stage, pl.density);
    const double perBeat = 60.0 / juce::jlimit (20.0, 400.0, pl.bpm) * rate, first = fromBar * double (snap.beatsPerBar);
    const int total = juce::roundToInt (bars * snap.beatsPerBar * perBeat) / 256 * 256;
    std::vector<float> mixL ((size_t) total), mixR ((size_t) total), L ((size_t) total), R ((size_t) total);
    auto halved = [] (const std::vector<float>& l, const std::vector<float>& r)
    {
        std::vector<float> m (l.size() / 2);
        for (size_t i = 0; i < m.size(); ++i)
        {
            const size_t k = 2 * i, prev = k > 0 ? k - 1 : 0;
            m[i] = 0.125f * (l[prev] + r[prev] + 2.0f * (l[k] + r[k]) + l[k + 1] + r[k + 1]);
        }
        return m;
    };
    struct Ev { int at, note; float vel; };
    auto events = [&] (int lane)
    {
        std::vector<Ev> ev;
        for (double loop = 0.0; loop < first + bars * snap.beatsPerBar; loop += juce::jmax (1.0, snap.loopLengthBeats))
            for (const auto& n : snap.notes)
            {
                if (laneOf (n.part) != lane) continue;
                const int a = juce::roundToInt ((loop + n.startBeat - first) * perBeat), b = juce::roundToInt ((loop + n.startBeat + n.lengthBeats - first) * perBeat);
                if (a < 0 || a >= total) continue;
                const int note = lane == 6 ? n.pitch : juce::jlimit (0, 127, n.pitch + pl.transpose);
                ev.push_back ({ a, note, float (n.velocity) / 127.0f });
                if (lane != 6) ev.push_back ({ juce::jmax (a + 1, b), note, 0.0f });
            }
        std::stable_sort (ev.begin(), ev.end(), [] (const Ev& a, const Ev& b) { return a.at != b.at ? a.at < b.at : a.vel < b.vel; });
        return ev;
    };
    for (int lane = 0; lane < 6; ++lane)
    {
        const auto ev = events (lane);
        if (ev.empty()) continue;
        const float gain = lane < 3 ? pl.level[(size_t) lane] * s.trim[(size_t) lane] : s.voices[(size_t) lane - 3].level;
        auto syn = std::make_unique<Synth>();
        syn->prepare (rate);
        syn->setPatch (soundOf (s, pl, lane, snap.brightness));
        syn->provide();
        size_t next = 0;
        for (int at = 0; at < total;)
        {
            if (cancelled()) return out;
            for (; next < ev.size() && ev[next].at <= at; ++next)
                if (ev[next].vel > 0.0f) syn->noteOn (ev[next].note, ev[next].vel);
                else syn->noteOff (ev[next].note);
            const int to = juce::jmin (total, at + block, next < ev.size() ? ev[next].at : total);
            syn->render (L.data() + at, R.data() + at, to - at);
            at = to;
        }
        for (size_t i = 0; i < L.size(); ++i)
        {
            if (! std::isfinite (L[i]) || ! std::isfinite (R[i])) L[i] = R[i] = 0.0f;
            L[i] *= gain; R[i] *= gain;
            mixL[i] += L[i]; mixR[i] += R[i];
        }
        out.lane[(size_t) lane] = halved (L, R);
    }
    if (pl.reverb > 0.0f)
    {
        juce::Reverb rev;
        rev.setSampleRate (rate);
        juce::Reverb::Parameters rp;
        rp.roomSize = 0.35f + 0.6f * pl.reverbSize;
        rp.damping = 0.45f;
        rp.wetLevel = pl.reverb * 0.45f;
        rp.dryLevel = 0.5f;
        rp.width = 1.0f;
        rev.setParameters (rp);
        rev.processStereo (mixL.data(), mixR.data(), total);
    }
    // The drums behind all effects, as in the plugin
    std::vector<float> beat ((size_t) total), one ((size_t) total);
    const auto hits = s.kick.on ? events (6) : std::vector<Ev> {};
    for (int piece = -1; piece < kNumDrums && ! hits.empty(); ++piece)
    {
        KickPlayer player;
        player.prepare (rate);
        const auto* sample = piece < 0 ? kickSample (s.kick.sample) : kickSample (s.drums[(size_t) piece].sample, piece);
        player.set (sample, piece < 0 ? s.kick.tune : 0.0f, piece < 0 ? s.kick.decay : 1.0f);
        int at = 0;
        auto until = [&] (int to) { if (to > at) player.render (one.data() + at, to - at); at = juce::jmax (at, to); };
        for (const auto& h : hits)
        {
            if (drumOf (h.note) != piece) continue;
            until (h.at);
            player.noteOn (h.vel, h.note == kOpenHatNote);
        }
        until (total);
        const float gain = piece < 0 ? s.kick.level : s.drums[(size_t) piece].level;
        for (size_t i = 0; i < beat.size(); ++i) beat[i] += gain * one[i];
    }
    if (! hits.empty()) out.drums = halved (beat, beat);
    for (size_t i = 0; i < beat.size(); ++i) { mixL[i] += beat[i]; mixR[i] += beat[i]; }
    out.mix = halved (mixL, mixR);
    out.rate = rate / 2;
    return out;
}

double Verdict::score() const
{
    int bad = 0;
    for (const auto f : fault) bad += f != Fault::none;
    return juce::jlimit (0.0, 1.0, 0.045 * harmony + 0.03 * timing + 0.025 * together - 0.05 * bad);
}
bool Verdict::fine() const
{
    return harmony >= 7 && timing >= 7 && together >= 7 && std::all_of (fault.begin(), fault.end(), [] (Fault f) { return f == Fault::none; });
}

String hearBody (const keimling::Seed& s, const Player& pl, const Take& t)
{
    using namespace keimling;
    const auto text = obj ({ { "type", "string" } });
    juce::Array<var> marks, kinds;
    for (int i = 0; i <= 10; ++i) marks.add (i);
    for (const auto& f : faults) kinds.add (f);
    const auto mark = obj ({ { "type", "integer" }, { "enum", marks } });
    juce::Array<var> content;
    auto say = [&] (const String& x) { content.add (obj ({ { "type", "text" }, { "text", x } })); };
    auto sound = [&] (const std::vector<float>& x) { content.add (obj ({ { "type", "input_audio" }, { "input_audio", obj ({ { "data", wavBase64 (x, t.rate) }, { "format", "wav" } }) } })); };
    auto rms = [] (const std::vector<float>& x) { return loudness (x); };
    auto* tracks = new juce::DynamicObject();
    const var trackProps (tracks);
    juce::Array<var> need;
    const auto& prog = progressions()[size_t (s.progression)];
    String facts;
    facts << "Style: " << (s.strain != "Basis" && ! s.strain.empty() ? u8 (s.strain) : *prog.group ? u8 (prog.group) : String ("electronic")) << ", " << juce::roundToInt (pl.bpm) << " BPM. Loudness:";
    say ("The whole piece:");
    sound (t.mix);
    for (int lane = 0; lane < 6; ++lane)
    {
        auto x = t.lane[(size_t) lane];
        if (x.empty() || rms (x) < -70.0f) continue;
        const auto track = closedObject ({ { "heard", text }, { "problem", obj ({ { "type", "string" }, { "enum", kinds } }) } });
        tracks->setProperty (laneNames[lane], track);
        need.add (laneNames[lane]);
        facts << " " << laneNames[lane] << " " << juce::roundToInt (rms (x)) << " dB,";
        x.resize (juce::jmin (x.size(), size_t (t.rate * 4)));
        float peak = 1e-4f;
        for (const float v : x) peak = juce::jmax (peak, std::abs (v));
        for (auto& v : x) v *= 0.5f / peak;
        say (String (laneNames[lane]) + " alone, first seconds, turned up:");
        sound (x);
    }
    if (! t.drums.empty()) facts << " drums " << juce::roundToInt (rms (t.drums)) << " dB.";
    say (facts + "\nJudge the piece. Answer as JSON.");
    const auto all = obj ({ { "type", "object" }, { "additionalProperties", false }, { "required", need }, { "properties", trackProps } });
    const auto schema = closedObject ({ { "tracks", all }, { "harmony", mark }, { "timing", mark }, { "together", mark }, { "summary_german", text } });
    const String sys = "You are a strict producer who checks a loop before release. You hear the whole piece, then each track alone. "
                       "harmony 0 to 10: do all tracks play in the same key and fit the chords at every moment, 10 = no wrong note, 3 = clearly sour. "
                       "timing 0 to 10: do all tracks start their notes with the drums, 10 = locked, 3 = clearly out of time. "
                       "together 0 to 10: do sounds and levels make one piece of music in its style. "
                       "For each track write in a few words what you hear, and its worst problem or none. Name a problem only when you really hear it. "
                       "summary_german: one German sentence of at most 20 words on how the piece sounds.";
    const juce::Array<var> messages { obj ({ { "role", "system" }, { "content", sys } }), obj ({ { "role", "user" }, { "content", content } }) };
    return juce::JSON::toString (obj ({ { "model", songModel }, { "messages", messages }, { "max_tokens", 1800 },
        { "reasoning", obj ({ { "effort", "minimal" } }) },
        { "response_format", obj ({ { "type", "json_schema" }, { "json_schema", obj ({ { "name", "verdict" }, { "strict", true }, { "schema", schema } }) } }) },
        { "provider", obj ({ { "require_parameters", true }, { "data_collection", "deny" } }) } }), true);
}

bool readVerdict (const var& answer, Verdict& out, String& why)
{
    const var v = answer.isArray() && answer.size() > 0 ? answer[0] : answer;
    auto mark = [&] (const char* name, int& to)
    {
        const auto x = v[name];
        if (! (x.isInt() || x.isInt64() || x.isDouble())) { why = String ("no mark for ") + name; return false; }
        to = juce::jlimit (0, 10, (int) x);
        return true;
    };
    if (! mark ("harmony", out.harmony) || ! mark ("timing", out.timing) || ! mark ("together", out.together)) return false;
    for (int lane = 0; lane < 6; ++lane)
        out.fault[(size_t) lane] = Fault (juce::jmax (0, faults.indexOf (v["tracks"][laneNames[lane]]["problem"].toString())));
    out.summary = tidy (v["summary_german"].toString(), 200);
    return true;
}

Verdict agreed (std::vector<Verdict> all)
{
    if (all.empty()) return {};
    std::stable_sort (all.begin(), all.end(), [] (const Verdict& a, const Verdict& b) { return a.score() < b.score(); });
    Verdict out = all[(all.size() - 1) / 2];     // the middle one, the lower of two
    for (size_t lane = 0; lane < out.fault.size(); ++lane)
    {
        auto said = [&] (Fault f) { return size_t (std::count_if (all.begin(), all.end(), [&] (const Verdict& v) { return v.fault[lane] == f; })); };
        out.fault[lane] = Fault::none;
        for (const auto& v : all)
            if (v.fault[lane] != Fault::wrongNotes && said (v.fault[lane]) * 2 > all.size()) out.fault[lane] = v.fault[lane];
    }
    return out;
}

String mend (keimling::Seed& s, const Verdict& v, uint64_t dice)
{
    using namespace keimling;
    String done;
    for (int lane = 0; lane < 6; ++lane)
    {
        const auto i = (size_t) lane;
        const bool layer = lane < 3;
        const bool here = layer ? s.parts[i] : s.voices[i - 3].on;
        if (! here || v.fault[i] == Fault::none) continue;
        auto louder = [&] (float by)
        {
            auto& x = layer ? s.trim[i] : s.voices[i - 3].level;
            x = layer ? juce::jlimit (0.4f, 1.5f, x * by) : juce::jlimit (0.2f, 1.0f, x * by);
        };
        const char* what = nullptr;
        switch (v.fault[i])
        {
            case Fault::none: break;
            case Fault::tooLoud: louder (0.72f); what = "leiser"; break;
            case Fault::tooQuiet: louder (1.35f); what = "lauter"; break;
            case Fault::wrongNotes:     // back to chord tones only
                s.lines.erase (std::remove_if (s.lines.begin(), s.lines.end(), [&] (const Line& l) { return laneOf (l.part) == lane; }), s.lines.end());
                s.sequences[i] = lane == 0 ? "offbass" : lane == 1 ? "atem" : lane == 3 ? "" : lane == 4 ? "hymne" : "up16";
                what = "neue Töne";
                break;
            case Fault::tooBusy:
                if (layer)
                {
                    s.lines.erase (std::remove_if (s.lines.begin(), s.lines.end(), [&] (const Line& l) { return laneOf (l.part) == lane; }), s.lines.end());
                    s.sequences[i] = lane == 0 ? "offbass" : lane == 1 ? "atem" : "offpluck";
                }
                else s.voices[i - 3].density *= 0.55f;
                what = "ruhiger";
                break;
            case Fault::wrongSound:
            {
                auto& name = layer ? s.layerSounds[i] : s.voices[i - 3].sound;
                name = workingSound (roleOfLane (lane), dice + i, name);
                what = "anderer Klang";
                break;
            }
        }
        if (what != nullptr) done << (done.isEmpty() ? "" : ", ") << u8 (laneGerman[lane]) << ": " << u8 (what);
    }
    sanitise (s);
    return done;
}

} // namespace ai
