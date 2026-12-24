// Ein Lied auf den Ästen: Import fertiger Spuren, Schnipsel, Kreuzung, Tonhöhe, Undo, Zustand, Spur.
//   InstrumentTests lied                      künstliche Spuren, ohne Netz
//   InstrumentTests lied <datei(en)>          ganzer Weg mit einem echten Lied; <ordner>/keimling-lied.wav mit "wav=<ordner>"
#include "PluginProcessor.h"
#include "song/Gentle.h"
#include "Factory.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <cstdlib>
#include <map>

static int fails = 0;
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FEHLER (Zeile %d): %s\n", __LINE__, msg); ++fails; } else std::printf ("ok: %s\n", msg); } while (0)
using juce::var;

static var args (std::initializer_list<std::pair<const char*, var>> kv)
{
    auto* o = new juce::DynamicObject();
    for (auto& x : kv) o->setProperty (x.first, x.second);
    return var (o);
}

static void setFolder (const char* name, const juce::File& f)
{
   #if JUCE_WINDOWS
    _putenv_s (name, f.getFullPathName().toRawUTF8());
   #else
    setenv (name, f.getFullPathName().toRawUTF8(), 1);
   #endif
}

// ---- Künstliche Spuren: 16 Takte in A-Moll bei 124 BPM ----
static constexpr double sr = 44100, bpm = 124;
static double hz (int note) { return 440.0 * std::pow (2.0, (note - 69) / 12.0); }

static void tone (juce::AudioBuffer<float>& b, double beat, double beats, int note, float level, int kind)
{
    const int a = (int) (beat * 60 / bpm * sr), n = (int) (beats * 60 / bpm * sr);
    for (int i = 0; i < n && a + i < b.getNumSamples(); ++i)
    {
        const double t = i / sr, p = juce::MathConstants<double>::twoPi * hz (note) * t;
        double y = 0;
        const int partials = kind == 0 ? 4 : kind == 1 ? 6 : 10;
        for (int k = 1; k <= partials; ++k) y += std::sin (p * k) / std::pow (k, kind == 1 ? 1.8 : 1.2) * std::exp (-t * (kind == 2 ? 2.0 * k : 0.4 * k));
        const double env = juce::jmin (1.0, t / (kind == 1 ? 0.08 : 0.004)) * juce::jmin (1.0, (n - i) / (0.02 * sr));
        for (int c = 0; c < 2; ++c) b.addSample (c, a + i, (float) (level * env * y * (c == 0 ? 1.0 : 0.9)));
    }
}

static void writeStem (const juce::File& dir, const char* name, const juce::AudioBuffer<float>& b)
{
    const auto f = dir.getChildFile (juce::String (name) + ".wav");
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
    if (w != nullptr) w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}

static juce::Array<var> makeStems (const juce::File& dir)
{
    dir.createDirectory();
    const int bars = 16, len = (int) (bars * 4 * 60 / bpm * sr);
    std::array<juce::AudioBuffer<float>, 6> t;
    for (auto& b : t) { b.setSize (2, len); b.clear(); }
    static constexpr int roots[4] = { 45, 41, 48, 43 };                                      // Am F C G
    static constexpr int chords[4][3] = { { 57, 60, 64 }, { 57, 60, 65 }, { 55, 60, 64 }, { 55, 59, 62 } };
    juce::Random r (5);
    for (int bar = 0; bar < bars; ++bar)
    {
        const double at = bar * 4;
        const auto& c = chords[bar % 4];
        for (const double q : { 0.0, 0.75, 1.5, 2.5, 3.0 }) tone (t[0], at + q, 0.45, roots[bar % 4], 0.35f, 0);
        for (const int n : c) { tone (t[1], at, 3.9, n, 0.14f, 1); for (const double q : { 0.5, 1.5, 2.75 }) tone (t[2], at + q, 0.3, n + 12, 0.14f, 2); }
        for (int s = 0; s < 8; ++s) if (s % 3 != 1) tone (t[3], at + s * 0.5, 0.42, c[(s + bar) % 3] + 12, 0.25f, 0);
        if (bar % 2 == 0) for (int s = 0; s < 3; ++s) tone (t[4], at + 0.5 + s, 0.8, c[s] + 5 * 0, 0.3f, 1);
        for (int b = 0; b < 4; ++b)
        {
            const int a = (int) ((at + b) * 60 / bpm * sr);
            for (int i = 0; i < 9000 && a + i < len; ++i)
            {
                const double x = std::sin (2 * 3.14159 * (50 * i / sr + 6 * (1 - std::exp (-i / 900.0)))) * std::exp (-i / 2500.0) * 0.8 + (i < 200 ? r.nextDouble() * 0.2 : 0);
                for (int ch = 0; ch < 2; ++ch) t[5].addSample (ch, a + i, (float) x);
            }
        }
    }
    juce::AudioBuffer<float> mix (2, len);
    mix.clear();
    for (auto& b : t) for (int c = 0; c < 2; ++c) mix.addFrom (c, 0, b, c, 0, len, 0.5f);
    writeStem (dir, "Mischung", mix);
    static const char* const names[6] = { "Test Bass", "Test Pad", "Test Chords", "Test Lead", "Test Vocals", "Test Drums" };
    juce::Array<var> out;
    for (int i = 0; i < 6; ++i) { writeStem (dir, names[i], t[(size_t) i]); out.add (dir.getChildFile (juce::String (names[i]) + ".wav").getFullPathName()); }
    return out;
}

struct Clock : juce::AudioPlayHead
{
    double beat = 0; bool playing = false;
    juce::Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setBpm (bpm); p.setIsPlaying (playing); p.setPpqPosition (beat); return p; }
};

struct Out { juce::AudioBuffer<float> audio; int on = 0, off = 0, branch = 0; bool finite = true; float peak = 0; double rms = 0; double worst = 0; };

static Out play (KeimlingProcessor& p, double seconds, Clock* host = nullptr, juce::MidiBuffer first = {}, bool time = false)
{
    Out o;
    const int block = 128, blocks = (int) (seconds * 48000 / block);
    o.audio.setSize (2, block * blocks);
    juce::AudioBuffer<float> b (2, block);
    double sum = 0;
    for (int i = 0; i < blocks; ++i)
    {
        juce::MidiBuffer m; m.swapWith (first); first.clear();
        const auto t0 = juce::Time::getHighResolutionTicks();
        p.processBlock (b, m);
        o.worst = std::max (o.worst, juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0));
        for (const auto e : m)
        {
            const auto msg = e.getMessage();
            if (msg.isNoteOn()) { ++o.on; if (msg.getChannel() >= 5 && msg.getChannel() <= 11) ++o.branch; }
            if (msg.isNoteOff()) ++o.off;
        }
        for (int c = 0; c < 2; ++c)
        {
            o.audio.copyFrom (c, i * block, b, c, 0, block);
            for (int k = 0; k < block; ++k) { const float x = b.getSample (c, k); if (! std::isfinite (x)) o.finite = false; o.peak = std::max (o.peak, std::abs (x)); sum += x * x; }
        }
        if (host != nullptr && host->playing) host->beat += block / 48000.0 * bpm / 60;
        if (! time && i % 8 == 0) p.syncNow();
    }
    o.rms = std::sqrt (sum / std::max (1, 2 * block * blocks));
    return o;
}

static bool import (KeimlingProcessor& p, const juce::Array<var>& files, int seconds)
{
    p.command ("song.import", args ({ { "paths", files } }));
    juce::String last;
    for (int i = 0; i < seconds * 10; ++i)
    {
        const auto s = p.command ("song.state", {})["import"];
        if (s["what"].toString() != last) { last = s["what"].toString(); std::printf ("   %s ...\n", last.toRawUTF8()); std::fflush (stdout); }
        if (! (bool) s["busy"]) { p.syncNow(); std::printf ("   Fehlertext: \"%s\"\n", s["error"].toString().toRawUTF8()); return s["error"].toString().isEmpty() && p.stateVar()["song"]["uuid"].toString().isNotEmpty(); }
        juce::Thread::sleep (100);
    }
    return false;
}

// Tonhöhe der lautesten Periode, in Halbtönen
static double pitchOf (const km::Body& body, int note, float cross)
{
    km::Synth s;
    s.prepare (48000);
    s.setPatch (km::sampledPatch (km::initGenome()));
    s.setBody (std::make_shared<km::Body> (body), cross);
    s.noteOn (note, 0.8f);
    std::vector<float> l (12000), r (12000);
    for (int i = 0; i + 128 <= 12000; i += 128) s.render (l.data() + i, r.data() + i, 128);
    double best = -1e9; double at = 0;
    for (double n = 30; n < 90; n += 0.1)
    {
        const double lag = 48000 / hz (0) / std::pow (2.0, n / 12);
        double xy = 0, xx = 1e-9, yy = 1e-9;
        const int k = (int) lag; const double f = lag - k;
        for (int i = 3000; i < 3000 + 5000 && i + k + 1 < 12000; ++i)
        {
            const double a = l[(size_t) i], b = l[(size_t) (i + k)] * (1 - f) + l[(size_t) (i + k + 1)] * f;
            xy += a * b; xx += a * a; yy += b * b;
        }
        const double v = xy / std::sqrt (xx * yy) + 0.004 * n;          // die kürzeste Periode, die passt
        if (v > best) { best = v; at = n; }
    }
    return at;
}

int songTests (const juce::StringArray& more)
{
    juce::StringArray files;
    juce::File wav;
    const bool net = more.contains ("netz");      // ein künstliches Lied durch Herunterladen und Trennen
    for (const auto& m : more) if (m.startsWith ("wav=")) wav = juce::File (m.substring (4)); else if (m != "netz") files.add (m);
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("keimling-lied-test");
    if (files.isEmpty())
    {
        dir.deleteRecursively();
        setFolder ("KEIMLING_LIEDER", dir.getChildFile ("Lieder"));
        if (std::getenv ("KEIMLING_TRENNUNG") == nullptr) setFolder ("KEIMLING_TRENNUNG", dir.getChildFile ("Trennung"));
    }
    auto make = []
    {
        auto p = std::make_unique<KeimlingProcessor>();
        p->setPlayConfigDetails (0, 2, 48000, 512);
        p->prepareToPlay (48000, 512);
        p->syncNow();
        return p;
    };
    auto p = make();
    juce::Array<var> paths;
    // Die Trennung in einem eigenen Programm, wie in der App. KEIMLING_HELFER nennt die fertige App, sonst dieser Test selbst.
    const auto app = juce::SystemStats::getEnvironmentVariable ("KEIMLING_HELFER", {});
    const auto program = app.isNotEmpty() ? juce::File::getCurrentWorkingDirectory().getChildFile (app) : juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    CHECK (program.existsAsFile(), "Programm für die Trennung vorhanden");
    if (net)
    {
        song::setHelper (program);
        makeStems (dir.getChildFile ("Spuren"));
        paths.add (dir.getChildFile ("Spuren").getChildFile ("Mischung.wav").getFullPathName());
        const auto t0 = juce::Time::getMillisecondCounter();
        CHECK (import (*p, paths, 1500), "Modell geladen, Lied getrennt und gepflanzt");
        if (fails > 0) return fails;
        const auto v = p->stateVar()["song"];
        int filled = 0;
        for (int i = 0; i < 7; ++i) filled += v["ast"][i]["snippet"].toString().isNotEmpty();
        for (int i = 0; i < 7; ++i) std::printf ("   Ast %d: %s\n", i + 1, v["ast"][i]["snippet"].toString().toRawUTF8());
        std::printf ("   %d Äste mit Schnipseln, %.1f BPM, %u s\n", filled, (double) v["bpm"], (juce::Time::getMillisecondCounter() - t0) / 1000);
        CHECK (filled >= 3 && std::abs ((double) v["bpm"] - bpm) < 1, "Schnipsel und Tempo");
        p->command ("h.param", args ({ { "id", "play" }, { "v", 1 } }));
        CHECK (play (*p, 8).rms > 0.005, "spielt");
        p.reset();
        dir.deleteRecursively();
        return fails;
    }
    if (files.isEmpty()) paths = makeStems (dir.getChildFile ("Spuren")); else for (const auto& f : files) paths.add (f);

    const auto keyBefore = (int) p->harmonyVar()["key"];
    CHECK (import (*p, paths, files.isEmpty() ? 120 : 1200), "Lied importiert und gepflanzt");
    if (fails > 0) return fails;
    auto song = [&] { return p->stateVar()["song"]; };
    const auto s = song();
    std::printf ("   %s, %.2f BPM, Tonart %d %s\n", s["name"].toString().toRawUTF8(), (double) s["bpm"], (int) p->harmonyVar()["key"], (int) p->harmonyVar()["scale"] == 0 ? "Dur" : "Moll");
    for (int i = 0; i < 7; ++i)
        std::printf ("   Ast %d: %-10s %-5s mit %s, %s, %d Schnipsel%s\n", i + 1, s["ast"][i]["snippet"].toString().toRawUTF8(), s["ast"][i]["note"].toString().toRawUTF8(),
                     s["ast"][i]["partner"].toString().toRawUTF8(), s["ast"][i]["twist"].toString().toRawUTF8(), (int) s["roles"][i]["n"], (bool) s["ast"][i]["on"] ? ", spielt mit" : "");
    int filled = 0;
    for (int i = 0; i < 7; ++i) filled += s["ast"][i]["snippet"].toString().isNotEmpty();
    CHECK (filled >= 5, "die Äste tragen Schnipsel");

    if (files.isEmpty())
    {
        CHECK (std::abs ((double) s["bpm"] - bpm) < 0.5, "Tempo erkannt");
        const int key = (int) p->harmonyVar()["key"], scale = (int) p->harmonyVar()["scale"];
        CHECK ((key == 9 && scale == 1) || (key == 0 && scale == 0), "Tonart a-Moll oder C-Dur erkannt");
        // Falsche und fehlende Dateien
        auto q = make();
        CHECK (! import (*q, { var (dir.getChildFile ("fehlt.wav").getFullPathName()) }, 20), "fehlende Datei gibt einen Fehler statt Absturz");

        // Dasselbe in einem eigenen Programm
        song::setHelper (program);
        CHECK (! import (*q, { var (dir.getChildFile ("fehlt.wav").getFullPathName()) }, 30), "eigenes Programm: fehlende Datei gibt einen Fehler");
        CHECK (q->command ("song.state", {})["import"]["error"].toString().contains (juce::String::fromUTF8 ("lässt sich nicht lesen")), "der Fehlertext kommt unbeschädigt an");
        CHECK (import (*q, paths, 120), "eigenes Programm: Lied importiert und gepflanzt");
        auto r = make();
        r->command ("song.import", args ({ { "paths", paths } }));
        juce::Thread::sleep (700);
        const auto t0 = juce::Time::getMillisecondCounter();
        r->command ("song.cancel", {});
        CHECK (juce::Time::getMillisecondCounter() - t0 < 1500 && ! (bool) r->command ("song.state", {})["import"]["busy"], "Abbrechen wirkt sofort");
        song::setHelper (dir.getChildFile ("Spuren"));      // lässt sich nicht starten
        CHECK (import (*r, paths, 120), "ohne eigenes Programm rechnet der Import hier");
        song::setHelper ({});
    }

    // ---------- Tonhöhe ----------
    if (const auto sg = song::load (s["uuid"].toString()); sg != nullptr && files.isEmpty())
        for (const int role : { (int) song::Bass, (int) song::Lead })
        {
            const auto* sn = sg->best (role);
            const auto body = song::makeBody (*sg, *sn, sg->best (song::Chords), 0);
            const int note = juce::roundToInt (sn->root) + 3;
            const double own = pitchOf (*body, note, 0), crossed = pitchOf (*body, note, 1);
            std::printf ("   %s: soll %d, neu gewachsen %.1f, gekreuzt %.1f\n", song::roleName (role), note, own, crossed);
            CHECK (std::abs (own - note) < 0.35, "Schnipsel spielt die verlangte Tonhöhe");
            CHECK (std::abs (crossed - note) < 0.35, "auch gekreuzt");
        }

    // ---------- Spielen ----------
    p->command ("h.param", args ({ { "id", "phase" }, { "v", 3 } }));
    p->command ("h.param", args ({ { "id", "play" }, { "v", 1 } }));
    const auto grown = play (*p, 16);
    std::printf ("   neu gewachsen: RMS %.3f, Spitze %.2f, %d Noten auf den Ästen\n", grown.rms, grown.peak, grown.branch);
    CHECK (grown.finite && grown.rms > 0.01 && grown.peak <= 1.0f, "klingt und übersteuert nicht");
    CHECK (grown.branch > 4, "Äste spielen eigene Noten (Kanal 5 bis 11)");
    auto notesOf = [&] { juce::String t; for (const auto& n : p->trackNotes (64)) if (n.part >= 4) t << n.part << ":" << n.pitch << "@" << juce::String (n.start, 2) << " "; return t; };
    const auto notes0 = notesOf();
    p->command ("h.param", args ({ { "id", "cross" }, { "v", 1.0 } }));
    p->syncNow();
    const auto crossed = play (*p, 16);
    std::printf ("   gekreuzt: RMS %.3f, Spitze %.2f, %d Noten auf den Ästen\n", crossed.rms, crossed.peak, crossed.branch);
    CHECK (crossed.finite && crossed.rms > 0.01 && crossed.peak <= 1.0f, "auch ganz gekreuzt");
    CHECK (notesOf() != notes0, "Kreuzung ändert den Rhythmus");
    p->command ("h.param", args ({ { "id", "cross" }, { "v", 0.0 } }));
    p->syncNow();
    CHECK (notesOf() == notes0, "zurück ist genau wie vorher");

    // DNA wirkt auf den Schnipsel: jede zufällige DNA bleibt hörbar, und keine klingt wie die andere
    {
        const auto sg = song::load (s["uuid"].toString());
        const auto* sn = sg->best (song::Chords);
        const auto body = song::makeBody (*sg, *sn, sg->best (song::Lead), 0);
        auto listen = [&] (const km::Genome& g)
        {
            km::Synth syn;
            syn.prepare (48000); syn.setPatch (km::sampledPatch (g)); syn.setBody (body, 0.5f);
            syn.noteOn (juce::roundToInt (sn->root), 0.8f);
            std::vector<float> l (24000), r (24000);
            for (int i = 0; i + 128 <= 24000; i += 128) syn.render (l.data() + i, r.data() + i, 128);
            double low = 1e-9, high = 0;
            for (size_t i = 1; i < l.size(); ++i) { low += l[i] * l[i]; high += (l[i] - l[i - 1]) * (l[i] - l[i - 1]); }
            return std::pair<double, double> { std::sqrt (low / 24000), std::sqrt (high / low) };
        };
        const auto plain = listen (km::initGenome());
        auto dark = km::initGenome(); dark[km::F1C] = 0.05f;
        CHECK (listen (dark).second < plain.second * 0.85, "das Filter-Gen macht den Schnipsel dunkler");
        juce::Random r (3);
        int quiet = 0, other = 0;
        for (int i = 0; i < 40; ++i)
        {
            auto g = km::initGenome();
            for (auto& v : g) v = r.nextFloat();
            g[km::VO] = 0.7f;
            const auto x = listen (g);
            quiet += ! std::isfinite (x.first) || x.first < plain.first * 0.1;
            other += std::abs (x.second / plain.second - 1) > 0.05 || std::abs (x.first / plain.first - 1) > 0.15;
        }
        std::printf ("   40 zufällige DNAs: %d zu leise, %d klingen deutlich anders\n", quiet, other);
        CHECK (quiet <= 4 && other >= 30, "die DNA verändert den Schnipsel hörbar und zerstört ihn nicht");

        // Wie gut passen Schnipsel mit mehreren Tönen auf die Akkorde? 0.25 bis 0.33 wäre Zufall.
        double fit = 0; int n = 0;
        for (const int role : { (int) song::Chords, (int) song::Pad, (int) song::Harmony })
            for (const auto& q : sg->snippets)
            {
                if (q.role != role || ! q.poly) continue;
                km::Body b; b.tonal = q.tonal; b.poly = true; b.chroma = q.chroma; b.root = q.root;
                std::map<double, unsigned> at;
                for (const auto& t : p->trackNotes (32)) if (t.part == 1) at[t.start] |= 1u << (t.pitch % 12);
                double all = 1e-9; for (const float c : q.chroma) all += c;
                for (const auto& [time, pcs] : at)
                {
                    if (juce::BigInteger ((int) pcs).countNumberOfSetBits() < 3) continue;
                    const int k = (int) b.shiftFor (pcs, 60);
                    double in = 0; for (int i = 0; i < 12; ++i) if ((pcs >> ((i + k + 12) % 12)) & 1u) in += q.chroma[(size_t) i];
                    fit += in / all; ++n;
                }
            }
        if (n > 0) std::printf ("   Akkordtöne in den Schnipseln: %.0f %%\n", 100 * fit / n);
        CHECK (n > 0 && fit / n > 0.45, "Schnipsel werden auf die Akkorde gelegt");
    }

    // ---------- Übersicht ----------
    const auto list = p->command ("song.snips", args ({ { "role", 0 } }));
    CHECK (list.size() > 0 && list[0]["wave"].size() == 48, "Übersicht mit Wellenform");
    if (list.size() > 1)
    {
        const auto old = song()["ast"][0]["snippet"].toString();
        p->command ("song.set", args ({ { "b", 0 }, { "snippet", list[1]["id"] } }));
        CHECK (song()["ast"][0]["snippet"] == list[1]["id"], "anderer Schnipsel gewählt");
        p->command ("undo", {});
        CHECK (song()["ast"][0]["snippet"].toString() == old, "Undo bringt ihn zurück");
    }
    CHECK (! (bool) p->command ("song.set", args ({ { "b", 0 }, { "snippet", "gibt-es-nicht" } })), "unbekannter Schnipsel wird abgelehnt");
    p->command ("h.param", args ({ { "id", "play" }, { "v", 0 } }));
    play (*p, 6);
    CHECK ((bool) p->command ("song.hear", args ({ { "b", 0 } })), "Schnipsel vorhören");
    CHECK (play (*p, 0.5).rms > 0.003, "Vorhören klingt");
    p->command ("song.quiet", {});
    play (*p, 3);
    const auto before = song()["ast"][1]["partner"].toString() + song()["ast"][1]["twist"].toString() + song()["ast"][3]["partner"].toString() + song()["ast"][5]["twist"].toString();
    p->command ("regrow", {});
    CHECK (before != song()["ast"][1]["partner"].toString() + song()["ast"][1]["twist"].toString() + song()["ast"][3]["partner"].toString() + song()["ast"][5]["twist"].toString(), "neue Äste kreuzen anders");
    p->command ("undo", {});

    // ---------- KI bleibt außen vor ----------
    const auto growBefore = p->harmonyVar()["ai"]["busy"];
    p->command ("h.grow", args ({ { "ai", true }, { "i", 1 } }));
    CHECK (! (bool) p->harmonyVar()["ai"]["busy"], "vom Lied geht nichts an die KI");
    p->command ("h.undo", {});
    juce::ignoreUnused (growBefore, keyBefore);

    // ---------- Zustand ----------
    p->command ("song.set", args ({ { "b", 2 }, { "t", 0.62 }, { "level", 0.5 } }));
    p->syncNow();
    juce::MemoryBlock state;
    p->getStateInformation (state);
    const auto want = notesOf();
    {
        auto q = make();
        q->setStateInformation (state.getData(), (int) state.getSize());
        q->syncNow();
        const auto x = q->stateVar()["song"];
        CHECK (x["uuid"] == song()["uuid"] && juce::JSON::toString (x["ast"]) == juce::JSON::toString (song()["ast"]), "Projekt speichert und lädt Lied und Äste");
        std::swap (p, q);
        CHECK (notesOf() == want, "mit denselben Noten");
        std::swap (p, q);
    }

    // ---------- Spur im Arrangement ----------
    {
        Clock clock;
        p->setPlayHead (&clock);
        p->setTrackMode (true);
        clock.playing = true;
        juce::MidiBuffer m;
        const auto sg = song::load (song()["uuid"].toString());
        m.addEvent (juce::MidiMessage::noteOn (6, juce::roundToInt (sg->find (song()["ast"][1]["snippet"].toString())->root), 0.9f), 0);
        const auto t = play (*p, 0.8, &clock, m);
        CHECK (t.rms > 0.003, "Clip-Note auf Kanal 6 spielt Ast 2");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::allNotesOff (6), 0);
        play (*p, 0.1, &clock, off);
        clock.playing = false;
        p->setTrackMode (false);
        play (*p, 1, &clock);
        p->setPlayHead (nullptr);
    }

    // ---------- Rechenzeit ----------
    for (int b = 0; b < 7; ++b) p->command ("song.set", args ({ { "b", b }, { "on", true } }));
    p->command ("h.param", args ({ { "id", "play" }, { "v", 1 } }));
    p->syncNow();
    play (*p, 1);
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto all = play (*p, 20, nullptr, {}, true);
        const double load = (juce::Time::getMillisecondCounterHiRes() - t0) / 20000 * 100;
        std::printf ("   alle sieben Äste: %.1f %% eines Kerns, längster Block %.2f ms von 2.67 ms\n", load, all.worst * 1000);
        CHECK (all.finite && load < 60, "alle Äste zusammen laufen in Echtzeit");
    }
    p->command ("h.param", args ({ { "id", "play" }, { "v", 0 } }));

    if (wav != juce::File())
        for (const double c : { 0.0, 0.5, 1.0 })
        {
            auto q = make();
            q->setStateInformation (state.getData(), (int) state.getSize());
            q->command ("h.param", args ({ { "id", "phase" }, { "v", 3 } }));
            q->command ("h.param", args ({ { "id", "cross" }, { "v", c } }));
            q->command ("h.param", args ({ { "id", "play" }, { "v", 1 } }));
            q->syncNow();
            for (int i = 0; i < 40; ++i) { q->syncNow(); juce::Thread::sleep (30); }
            wav.createDirectory();
            const auto o = play (*q, 30);
            std::printf ("   wav %.1f: RMS %.3f Spitze %.2f\n", c, o.rms, o.peak);
            juce::AudioBuffer<float> b (o.audio);
            const auto f = wav.getChildFile ("keimling-lied-" + juce::String (c, 1) + ".wav");
            f.deleteFile();
            std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
            juce::WavAudioFormat format;
            if (auto w = format.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (48000).withNumChannels (2).withBitsPerSample (24))) w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
    p.reset();
    if (files.isEmpty()) dir.deleteRecursively();
    std::printf (fails ? "%d Fehler (Lied)\n" : "Lied: alles gut\n", fails);
    return fails;
}
