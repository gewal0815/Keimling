// Test von Keimling Studio ohne Oberfläche: Wiedergabe, Effekte, Presets, Projekte,
// Undo, MIDI-Lernen, Programmwechsel, Aufnahme, Akkord-Generator, Cycle und VST3-Hosting.
#include <set>
#include "studio/StudioProcessor.h"
#include "Presets.h"
#include "Synth.h"
#include "PluginProcessor.h"
#include <cstdio>
#include <functional>

using namespace st;
juce::AudioProcessorEditor* StudioProcessor::createEditor() { return nullptr; }   // Test ohne Oberfläche
juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return nullptr; }
static int fails = 0;
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FEHLER: %s\n", msg); ++fails; } else std::printf ("ok: %s\n", msg); } while (0)

struct Stats { double rms = 0; float peak = 0; bool finite = true; };

static Stats render (StudioProcessor& p, double seconds, juce::MidiBuffer* firstMidi = nullptr, int block = 512)
{
    juce::AudioBuffer<float> buf (2, block);
    Stats s; double sum = 0; long n = 0;
    const int blocks = (int) (seconds * 48000 / block);
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer m;
        if (b == 0 && firstMidi) m = *firstMidi;
        p.processBlock (buf, m);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < block; ++i)
            {
                const float x = buf.getSample (c, i);
                if (! std::isfinite (x)) s.finite = false;
                s.peak = std::max (s.peak, std::abs (x));
                sum += x * x; ++n;
            }
        if (b % 4 == 0) p.pumpMessages();
    }
    p.pumpMessages();
    s.rms = std::sqrt (sum / std::max (1L, n));
    return s;
}

static juce::var args (std::initializer_list<std::pair<const char*, juce::var>> kv)
{
    auto* o = new juce::DynamicObject();
    for (auto& x : kv) o->setProperty (x.first, x.second);
    return juce::var (o);
}

// Audio-Clips: Import, samplegenaue Wiedergabe, Schneiden, Blenden, Cycle, andere Samplerate, Speicher
static juce::File makeWav (double rate, double secs, const std::function<float (juce::int64)>& f)
{
    auto file = juce::File::createTempFile (".wav");
    std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (file);
    auto w = juce::WavAudioFormat().createWriterFor (os, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (1).withBitsPerSample (24));
    juce::AudioBuffer<float> b (1, (int) (rate * secs));
    for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, f (i));
    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    return file;
}

static juce::String importWav (StudioProcessor& p, const juce::File& f, double start = 0, const juce::String& track = {})
{
    p.command ("importAudio", args ({ { "path", f.getFullPathName() }, { "track", track }, { "start", start } }));
    for (int i = 0; i < 3000 && p.audioPool().pendingImports() > 0; ++i) { juce::Thread::sleep (2); p.pumpMessages(); }
    f.deleteFile();
    return p.project().tracks.empty() ? juce::String() : juce::String (p.project().tracks[(size_t) p.project().sel].id);
}

static std::vector<float> renderMono (StudioProcessor& p, int n, int block)
{
    std::vector<float> out; juce::AudioBuffer<float> b (2, block); juce::MidiBuffer m;
    while ((int) out.size() < n) { m.clear(); p.processBlock (b, m); out.insert (out.end(), b.getReadPointer (0), b.getReadPointer (0) + block); }
    return out;
}

static float worst (const std::vector<float>& x, size_t from, size_t to, const std::function<float (size_t)>& want)
{
    float d = 0; for (size_t i = from; i < to && i < x.size(); ++i) d = std::max (d, std::abs (x[i] - want (i))); return d;
}

static void audioClipTests()
{
    const auto sine = [] (double hz, double rate) { return [hz, rate] (juce::int64 i) { return 0.4f * (float) std::sin (2 * juce::MathConstants<double>::pi * hz * (double) i / rate); }; };
    std::vector<std::string> files;
    auto fresh = [] (StudioProcessor& p, int block)
    {
        p.setNonRealtime (true);                    // wartet auf die Festplatte: Ergebnis hängt nicht vom Rechner ab
        p.prepareToPlay (48000, block);
        p.command ("new", {});
        for (auto& f : p.project().master.fx) f.bypass = true;
        p.command ("transport", args ({ { "bpm", 120 }, { "loop", false } }));
    };
    auto op = [] (StudioProcessor& p, std::initializer_list<std::pair<const char*, juce::var>> kv) { juce::Array<juce::var> l { args (kv) }; return p.command ("clipOps", args ({ { "ops", l } })); };

    for (int block : { 64, 441 })
    {
        auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; fresh (p, block);
        const auto want = sine (331, 48000);
        const auto id = importWav (p, makeWav (48000, 6, want), 0.5);          // 0,5 Viertel = 12000 Samples
        auto& t = p.project().tracks[0];
        files.push_back (t.clips.empty() ? "" : t.clips[0].file);
        CHECK (t.inst == Inst::Audio && t.clips.size() == 1 && std::abs (t.clips[0].len - 12) < 1e-6, "Import legt Audio-Spur und Clip in richtiger Länge an");
        // an ungeraden Stellen teilen: muss weiter samplegenau und ohne Knackser klingen
        const juce::String c0 (t.clips[0].id);
        op (p, { { "op", "split" }, { "track", id }, { "clip", c0 }, { "at", 1.2345678 } });
        op (p, { { "op", "split" }, { "track", id }, { "clip", juce::String (p.project().tracks[0].clips[1].id) }, { "at", 3.33333333 } });
        auto pv = p.projectVar(); p.applyProjectVar (pv);                      // gespeichert und wieder geladen
        CHECK (p.project().tracks[0].clips.size() == 3, "Audio-Clip geteilt, gespeichert und geladen");
        p.command ("play", {});
        const auto x = renderMono (p, 48000 * 4, block);
        const float e = worst (x, 2400, x.size(), [&] (size_t i) { return i < 12000 ? 0.0f : want ((juce::int64) i - 12000); });
        std::printf ("   Block %d: groesste Abweichung %.6f, %d kB geladen\n", block, e, (int) (p.audioPool().loadedBytes() / 1024));
        CHECK (e < 2e-3f, "Clip spielt samplegenau, Schnitte sind unhörbar");
    }

    {
        // Verdecken, Stumm, Lautstaerke, Blenden, linker Rand
        auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; fresh (p, 128);
        const auto id = importWav (p, makeWav (48000, 4, [] (juce::int64) { return 0.5f; }), 0);
        importWav (p, makeWav (48000, 1, [] (juce::int64) { return -0.25f; }), 2, id);
        auto clipId = [&] (size_t i) { return juce::String (p.project().tracks[0].clips[i].id); };
        CHECK (p.project().tracks.size() == 1 && p.project().tracks[0].clips.size() == 2, "zweite Datei landet auf derselben Spur");
        op (p, { { "op", "set" }, { "track", id }, { "clip", clipId (0) }, { "fadeIn", 0.5 }, { "gain", 0.5 } });
        op (p, { { "op", "set" }, { "track", id }, { "clip", clipId (0) }, { "len", 99 } });
        CHECK (std::abs (p.project().tracks[0].clips[0].len - 8) < 1e-6, "Clip wird nicht länger als seine Datei");
        p.command ("play", {});
        const auto x = renderMono (p, 48000 * 5, 128);
        auto at = [&] (double s) { return x[(size_t) (s * 48000)]; };
        CHECK (std::abs (at (0.25) - 0.25f * 0.7071f) < 0.01f && std::abs (at (0.8) - 0.25f) < 0.01f, "Einblenden und Clip-Lautstärke");
        CHECK (std::abs (at (1.5) + 0.25f) < 0.01f && std::abs (at (2.5) - 0.25f) < 0.01f && std::abs (at (4.5)) < 1e-4f, "oberer Clip verdeckt den unteren, am Ende Stille");
        float step = 0; for (size_t i = 1; i < x.size(); ++i) step = std::max (step, std::abs (x[i] - x[i - 1]));
        CHECK (step < 0.03f, "Übergänge zwischen Clips knacken nicht");
        op (p, { { "op", "set" }, { "track", id }, { "clip", clipId (0) }, { "trimTo", 1 } });
        auto& c = p.project().tracks[0].clips[0];
        CHECK (c.start == 1 && std::abs (c.offset - 0.5) < 1e-6, "linker Rand kürzt, Inhalt bleibt an seinem Platz");
        op (p, { { "op", "set" }, { "track", id }, { "clip", clipId (0) }, { "start", 4 } });
        op (p, { { "op", "set" }, { "track", id }, { "clip", clipId (0) }, { "trimTo", 0 } });
        CHECK (std::abs (p.project().tracks[0].clips[0].start - 3) < 1e-6, "linker Rand geht höchstens bis zum Dateianfang");
        p.command ("transport", args ({ { "bpm", 60 } }));
        CHECK (std::abs (p.project().tracks[0].clips[1].len - 1) < 1e-6, "Tempowechsel: Audio dauert gleich lang");
        const auto syn = p.command ("addTrack", args ({ { "inst", "synth" } }))["id"];
        op (p, { { "op", "set" }, { "track", id }, { "clip", clipId (0) }, { "toTrack", syn } });
        CHECK (p.project().tracks[1].clips.empty(), "Audio-Clip bleibt auf Audio-Spuren");
        for (auto& k : p.project().tracks[0].clips) files.push_back (k.file);
    }

    {
        // Cycle: nahtlos, jeder Durchgang gleich. Datei mit 44,1 kHz in 48 kHz
        auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; fresh (p, 256);
        importWav (p, makeWav (44100, 5, sine (440, 44100)), 0);
        files.push_back (p.project().tracks[0].clips[0].file);
        p.command ("transport", args ({ { "loop", true }, { "loopStart", 0 }, { "loopEnd", 4 } }));
        p.command ("play", {});
        const auto x = renderMono (p, 48000 * 6, 256);
        const auto want = sine (440, 48000);
        const float e = worst (x, 4800, 95000, [&] (size_t i) { return want ((juce::int64) i); }), e2 = worst (x, 96000 + 4800, 190000, [&] (size_t i) { return want ((juce::int64) i - 96000); });
        std::printf ("   44,1 -> 48 kHz: Abweichung %.6f, zweiter Durchgang %.6f\n", e, e2);
        CHECK (e < 1e-3f && e2 < 1e-3f, "andere Samplerate klingt richtig, Cycle springt genau");
    }

    {
        // Lange Datei: nur ein kleiner Teil im Speicher; auch nach dem Springen
        auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; fresh (p, 512);
        importWav (p, makeWav (48000, 180, sine (100, 48000)), 0);
        files.push_back (p.project().tracks[0].clips[0].file);
        p.command ("play", {});
        size_t most = 0; bool heard = true;
        for (int k = 0; k < 6; ++k)
        {
            p.command ("seek", args ({ { "beat", k * 50 } }));
            auto x = renderMono (p, 48000, 512);
            heard = heard && worst (x, 24000, x.size(), [] (size_t) { return 0.0f; }) > 0.3f;
            most = std::max (most, p.audioPool().loadedBytes());
        }
        for (int k = 0; k < 100 && p.audioPool().loadedBytes() >= 3u << 20; ++k) juce::Thread::sleep (100);       // langsame Rechner brauchen länger als die eine Sekunde
        std::printf ("   3 Minuten: hoechstens %d kB, danach %d kB im Speicher\n", (int) (most / 1024), (int) (p.audioPool().loadedBytes() / 1024));
        CHECK (heard && p.audioPool().loadedBytes() < 3u << 20, "lange Datei wird gestreamt, Unbenutztes entladen");
        CHECK (p.command ("peaks", args ({ { "file", juce::String (files.back()) } }))["data"].toString().length() > 40000, "Wellenform vorhanden");
        CHECK ((bool) p.command ("peaks", args ({ { "file", "../geheim.wav" } }))["missing"], "nur Dateien aus dem Audio-Ordner");
    }
    {
        // Eine DAW rendert offline ab einer neuen Stelle: der erste Block darf weder warten noch still sein
        struct Head : juce::AudioPlayHead { double beat = 200; juce::Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setIsPlaying (true); i.setPpqPosition (beat); i.setBpm (120.0); return i; } } head;
        auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; fresh (p, 512);
        importWav (p, makeWav (48000, 120, [] (juce::int64) { return 0.5f; }), 0);
        files.push_back (p.project().tracks[0].clips[0].file);
        juce::Thread::sleep (100); p.setPlayHead (&head);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto x = renderMono (p, 512, 512);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("   erster Block: %.3f nach %.0f ms\n", x.back(), ms);
        CHECK (x.back() > 0.1f && ms < 1000, "Offline-Rendern ab einer neuen Stelle");
        p.setPlayHead (nullptr);
    }
    for (auto& f : files) { audioFile (f).deleteFile(); audioFile (f).withFileExtension ("peaks").deleteFile(); }
}

// Mehrere Keimlinge im Arrangement: eigene Akkorde, Noten in der Spur, nur diese Noten klingen
static void keimlingTests()
{
    auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; p.prepareToPlay (48000, 256);
    p.command ("new", {});
    auto add = [&] { return p.command ("addTrack", args ({ { "inst", "keimling" } }))["id"].toString(); };
    const auto a = add(), b = add();
    auto trk = [&] (const juce::String& id) -> Track& { for (auto& t : p.project().tracks) if (juce::String (t.id) == id) return t; return p.project().tracks[0]; };
    auto key = [&] (const juce::String& id) { std::string s; for (auto& c : trk (id).clips) for (auto& n : c.notes) s += std::to_string (n.pitch) + "@" + std::to_string (n.t) + " "; return s; };
    auto inst = [&] (const juce::String& id) { return dynamic_cast<KeimlingProcessor*> (p.instrumentOf (id)); };
    CHECK (trk (a).name == "Keimling" && trk (b).name == "Keimling 2", "Keimlinge bekommen eigene Namen");
    CHECK (trk (a).clips.size() == 1 && trk (a).clips[0].notes.size() > 8 && trk (b).clips[0].notes.size() > 8, "neue Keimling-Spur hat ihre Noten als Clip");
    CHECK (inst (a) != inst (b) && key (a) != key (b), "zwei Keimlinge sind getrennt und spielen Verschiedenes");
    {
        auto chords = [&] (const juce::String& id) { std::string s; auto v = inst (id)->command ("h.chords", args ({ { "s", 2 } })); for (auto& c : *v["chords"].getArray()) s += c[2].toString().toStdString() + " "; return s; };
        CHECK (chords (a) == chords (b) && inst (a)->harmonyVar()["key"] == inst (b)->harmonyVar()["key"], "der neue Keimling übernimmt Tonart und Akkorde des Stücks");
        CHECK ((inst (a)->lanesInUse() & inst (b)->lanesInUse()) == 0 && inst (b)->lanesInUse() != 0, "er spielt, was noch fehlt");
        const auto around = inst (b)->onAround();
        CHECK (around.contains ("bass:") && ! around.contains ("Keimling"), "die KI bekommt die Noten der anderen Spuren, keine Namen");
        auto settleAll = [&] { juce::Thread::sleep (170); for (auto& t : p.project().tracks) if (auto* k = inst (t.id)) k->syncNow(); p.pumpMessages(); };
        // Eine Phase kommt dazu, der Clip wächst mit; ein Sprung führt im Song dorthin
        CHECK (trk (a).clips[0].len >= inst (a)->naturalBeats() - 1e-6, "der Clip reicht für alle Phasen");
        const auto len = trk (a).clips[0].len;
        inst (a)->command ("h.stageSet", args ({ { "s", 3 }, { "k", "lengthBars" }, { "v", 16 } }));
        juce::Thread::sleep (170); inst (a)->syncNow(); p.pumpMessages();
        CHECK (trk (a).clips[0].len > len && (int) inst (a)->harmonyVar()["clipShort"] == 0, "längeres Wuchern: der Clip wächst mit");
        p.command ("clip", args ({ { "track", a }, { "clip", juce::String (trk (a).clips[0].id) }, { "len", 32 } })); settleAll();
        CHECK ((int) inst (a)->harmonyVar()["clipShort"] == 8, "zu kurzer Clip wird gemeldet");
        inst (a)->command ("h.fitClip", {}); settleAll();
        CHECK (trk (a).clips[0].len > len && (int) inst (a)->harmonyVar()["clipShort"] == 0, "Clip verlängern");
        // Auch ein altes Projekt: laden, dann eine Phase einschalten
        inst (a)->command ("h.stageSet", args ({ { "s", 4 }, { "k", "on" }, { "v", false } }));
        juce::Thread::sleep (170); inst (a)->syncNow(); p.pumpMessages();
        juce::MemoryBlock mb; p.getStateInformation (mb);
        auto old = std::make_unique<StudioProcessor>(); old->prepareToPlay (48000, 256); old->setStateInformation (mb.getData(), (int) mb.getSize());
        auto* k = dynamic_cast<KeimlingProcessor*> (old->instrumentOf (a));
        double was = 0; for (auto& t : old->project().tracks) if (juce::String (t.id) == a) was = t.clips[0].len;
        k->command ("h.stageSet", args ({ { "s", 4 }, { "k", "on" }, { "v", true } }));
        juce::Thread::sleep (170); k->syncNow(); old->pumpMessages();
        double now = 0; for (auto& t : old->project().tracks) if (juce::String (t.id) == a) now = t.clips[0].len;
        CHECK (now >= was + 4, "nach dem Laden: eine neue Phase verlängert den Clip");
    }
    {
        // Ein Stück aus MIDI-Noten: der neue Keimling hört Tonart und Akkorde heraus
        auto q = std::make_unique<StudioProcessor>(); q->prepareToPlay (48000, 256); q->command ("new", {});
        for (bool gone = true; gone;) { gone = false; for (auto& t : q->project().tracks) if (t.inst == Inst::Keimling) { q->command ("delTrack", args ({ { "id", juce::String (t.id) } })); gone = true; break; } }
        const auto lead = q->command ("addTrack", args ({ { "inst", "synth" } }))["id"].toString();
        for (auto& t : q->project().tracks)
            if (juce::String (t.id) == lead)
            {
                Clip c; c.id = "midi"; c.len = 32;
                const int roots[] = { 57, 53, 60, 55 }, third[] = { 3, 4, 4, 4 };        // Am F C G
                for (int b = 0; b < 8; ++b) for (int n : { 0, third[b % 4], 7 }) c.notes.push_back ({ b * 4.0, 4.0, roots[b % 4] + n, 0.8f });
                t.clips.push_back (c);
            }
        const auto id = q->command ("addTrack", args ({ { "inst", "keimling" } }))["id"].toString();
        auto* k = dynamic_cast<KeimlingProcessor*> (q->instrumentOf (id));
        juce::String s; auto v = k->command ("h.chords", args ({ { "s", 2 } })); for (auto& c : *v["chords"].getArray()) s << c[2].toString() << " ";
        std::printf ("   aus MIDI gehört: %s\n", s.toRawUTF8());
        CHECK (s.startsWith ("Am"), "der neue Keimling spielt die Akkorde der MIDI-Spur");
    }

    auto settle = [&] { juce::Thread::sleep (170); for (auto& t : p.project().tracks) if (auto* k = inst (t.id)) k->syncNow(); p.pumpMessages(); };      // Keimling meldet eine Änderung, sobald sie zur Ruhe kommt
    auto matches = [&] (const juce::String& id) { const auto w = inst (id)->trackNotes (trk (id).clips[0].len); auto& n = trk (id).clips[0].notes; return w.size() == n.size() && std::all_of (w.begin(), w.end(), [&] (auto& x) { return std::any_of (n.begin(), n.end(), [&] (auto& y) { return x.pitch == y.pitch && std::abs (x.start - y.t) < 1e-6; }); }); };
    settle();
    const auto a0 = key (a), b0 = key (b); const auto n0 = p.project().tracks.size();
    inst (b)->command ("h.variation", {}); settle();                              // Knopf in der Keimling-Ansicht
    CHECK (key (a) == a0 && key (b) != b0 && trk (b).clips.size() == 1 && p.project().tracks.size() == n0, "neue Variation im zweiten Keimling ändert nur seine Spur");
    const auto b1 = key (b);
    p.command ("chords", args ({ { "track", a } }));                              // Würfeln im Arrangement
    settle();
    CHECK (key (a) != a0 && key (b) == b1 && trk (a).clips.size() == 1 && p.project().tracks.size() == n0, "Würfeln im Arrangement schreibt nur in die eigene Spur");
    p.command ("undo", {});
    settle();
    CHECK (key (a) == a0 && key (b) == b1, "ein Undo bringt die alten Akkorde zurück");
    CHECK (matches (a) && matches (b), "Keimling-Fenster und Spur zeigen danach dieselben Akkorde");

    p.command ("redo", {}); settle();
    CHECK (key (a) != a0 && matches (a), "Redo ebenso");
    {
        // Klang ändern, dann im Fenster neue Akkorde, dann Undo: der Klang bleibt
        const auto a1 = key (a);
        auto* gene = inst (a)->getParameters()[5]; gene->setValueNotifyingHost (gene->getValue() > 0.5f ? 0.2f : 0.8f);
        const float want = gene->getValue();
        settle(); p.pumpMessages(); juce::Thread::sleep (1050); p.pumpMessages();
        inst (a)->command ("h.variation", {}); settle();
        CHECK (key (a) != a1, "neue Akkorde nach der Klangänderung");
        p.command ("undo", {}); settle();
        CHECK (key (a) == a1 && std::abs (gene->getValue() - want) < 0.01f, "Undo der Akkorde lässt den Klang in Ruhe");
        std::printf ("   geprüfter Regler: %s\n", gene->getName (40).toRawUTF8());
    }

    // Von Hand bearbeitete Takte bleiben, die anderen folgen dem Keimling
    {
        auto& c = trk (a).clips[0];
        auto bar = [&] (int b) { std::string s; for (auto& n : trk (a).clips[0].notes) if ((int) std::floor (n.t / 4 + 1e-6) == b) s += std::to_string (n.pitch) + "@" + std::to_string (n.t) + " "; return s; };
        auto send = [&] (auto change) { juce::Array<juce::var> ns; for (auto& n : trk (a).clips[0].notes) { Note m = n; change (m); juce::Array<juce::var> q { m.t, m.len, m.pitch, m.vel, m.ch }; ns.add (q); }
                                        p.command ("notes", args ({ { "track", a }, { "clip", juce::String (trk (a).clips[0].id) }, { "notes", ns } })); };
        send ([] (Note&) {});
        CHECK (c.hand.empty(), "unveränderte Noten gelten nicht als Handarbeit");
        const auto old1 = bar (1);
        send ([] (Note& n) { if (n.t >= 4 && n.t < 8) n.pitch += 1; });
        CHECK (trk (a).clips[0].hand == std::vector<int> { 1 }, "nur der bearbeitete Takt ist als Handarbeit markiert");
        const auto mine = bar (1), all = key (a);
        inst (a)->command ("h.variation", {}); settle();
        CHECK (bar (1) == mine && key (a) != all, "neue Akkorde lassen den bearbeiteten Takt stehen");
        {
            auto* k = inst (a); auto& cl = trk (a).clips[0];
            auto shown = [] (KeimlingProcessor* x) { return x->command ("h.clipChords", {}); };
            auto shownBars = [&] (KeimlingProcessor* x) { std::set<int> r; const auto v = shown (x); if (auto* l = v["chords"].getArray()) for (auto& e : *l) if ((bool) e[6]) r.insert ((int) std::floor ((double) e[0] / 4)); return r; };
            CHECK (shownBars (k) == std::set<int> { 1 } && (int) shown (k)["notes"] == (int) cl.notes.size() && (double) shown (k)["loopLen"] == cl.len && (double) shown (k)["start"] == cl.start, "das Keimling-Fenster zeigt die Noten der Spur samt bearbeitetem Takt");
            CHECK (shownBars (inst (b)).empty(), "der andere Keimling zeigt seine eigenen");
            const auto undos = (int) p.command ("project", {})["undo"];
            k->onSendToTrack(); settle();
            CHECK (trk (a).clips[0].hand.empty() && matches (a) && shownBars (k).empty() && (int) p.command ("project", {})["undo"] == undos + 1, "In die Spur schreibt alles, als ein Undo-Schritt");
            p.command ("undo", {}); settle();
            CHECK (bar (1) == mine && shownBars (k) == std::set<int> { 1 }, "Undo bringt den bearbeiteten Takt zurück, auch im Fenster");
            const auto parts = p.command ("keimParts", args ({ { "id", a }, { "part", 1 }, { "solo", true }, { "on", true } }));
            CHECK (parts.size() == 6 && (bool) parts[4] && ! (bool) parts[1] && ! (bool) p.command ("keimParts", args ({ { "id", b } }))[4], "Pad solo gilt nur für diesen Keimling");
            settle(); CHECK (bar (1) == mine, "stumm und solo ändern keine Noten");
            p.command ("keimParts", args ({ { "id", a }, { "part", 1 }, { "solo", true }, { "on", false } }));
            const bool was = p.engine().playing.load(); k->onTransport(); CHECK (p.engine().playing.load() != was, "Leertaste im Keimling-Fenster startet das Arrangement"); k->onTransport();
        }
        p.command ("undo", {}); settle();
        send ([] (Note& n) { if (n.t >= 4 && n.t < 8) n.pitch -= 1; });
        CHECK (trk (a).clips[0].hand.empty() && bar (1) == old1, "zurückgestellte Noten folgen wieder dem Keimling");
        send ([] (Note& n) { if (n.t >= 4 && n.t < 8) n.pitch += 1; });
        p.command ("keimWrite", args ({ { "id", a } })); settle();
        CHECK (trk (a).clips[0].hand.empty() && matches (a), "auf Wunsch schreibt der Keimling alle Takte");
        p.command ("undo", {}); settle();
        CHECK (bar (1) == mine, "auch das nimmt ein Undo zurück");
        p.command ("keimWrite", args ({ { "id", a } })); settle();
    }

    // Nur was im Clip steht, klingt
    p.command ("transport", args ({ { "loop", false } }));
    p.command ("track", args ({ { "id", b }, { "mute", true } }));
    p.command ("delClip", args ({ { "track", a }, { "clip", juce::String (trk (a).clips[0].id) } }));
    p.command ("play", {});
    CHECK (render (p, 3).peak < 1e-4f, "Keimling-Spur ohne Clip bleibt still");
    p.command ("stop", {}); render (p, 0.5); p.command ("undo", {}); p.command ("seek", args ({ { "beat", 0 } })); p.command ("play", {});
    CHECK (render (p, 3).rms > 0.003, "mit ihrem Clip klingt sie wieder");
    p.command ("stop", {}); render (p, 0.5);

    // Teilen, verlängern, laden
    {
        auto op = [&] (std::initializer_list<std::pair<const char*, juce::var>> kv) { juce::Array<juce::var> l { args (kv) }; p.command ("clipOps", args ({ { "ops", l } })); };
        const double len = trk (a).clips[0].len;
        op ({ { "op", "split" }, { "track", a }, { "clip", juce::String (trk (a).clips[0].id) }, { "at", 8 } });
        inst (a)->command ("h.variation", {}); settle();
        auto& cs = trk (a).clips;
        const auto whole = inst (a)->trackNotes (len);
        bool same = cs.size() == 2; size_t n = 0;
        for (auto& c : cs) for (auto& x : c.notes) { ++n; same &= std::any_of (whole.begin(), whole.end(), [&] (auto& w) { return w.pitch == x.pitch && w.part + 1 == x.ch && std::abs (w.start - c.start - x.t) < 1e-6; }); }
        CHECK (same && n == whole.size(), "geteilter Clip folgt weiter seinem Keimling");
        const auto before = cs.back().notes.size(); const double l1 = cs.back().len;
        op ({ { "op", "set" }, { "track", a }, { "clip", juce::String (cs.back().id) }, { "len", l1 + 16 } });
        CHECK (trk (a).clips.back().notes.size() > before, "am rechten Rand ziehen setzt die Akkorde fort");
        auto qMem = std::make_unique<StudioProcessor>(); auto& q = *qMem; q.prepareToPlay (48000, 256); auto pv = p.projectVar(); q.applyProjectVar (pv);
        std::string s; for (auto& c : q.project().tracks[0].clips) for (auto& x : c.notes) s += std::to_string (x.pitch) + "@" + std::to_string (x.ch) + " ";
        std::string s2; for (auto& c : trk (a).clips) for (auto& x : c.notes) s2 += std::to_string (x.pitch) + "@" + std::to_string (x.ch) + " ";
        CHECK (s == s2 && ! s.empty(), "Noten und Stimmen überstehen Speichern und Laden");
        // altes Projekt: Keimling-Spur ohne Clips
        for (auto& t : p.project().tracks) t.clips.clear();
        auto v = p.projectVar(); v.getDynamicObject()->setProperty ("version", 1); q.applyProjectVar (v);
        CHECK (q.project().tracks[0].clips.size() == 1 && ! q.project().tracks[0].clips[0].notes.empty(), "Projekt aus der letzten Version bekommt den Clip nachgetragen");
    }
    // Akkord-Tab auf einer Synth-Spur
    {
        const auto s = p.command ("addTrack", args ({ { "inst", "synth" } }))["id"].toString();
        const auto n1 = p.project().tracks.size();
        for (int i = 0; i < 2; ++i) p.command ("chords", args ({ { "track", s }, { "parts", "chords" }, { "bars", 4 }, { "start", 4 } }));
        CHECK (p.project().tracks.size() == n1 && trk (s).clips.size() == 1 && trk (s).clips[0].start == 4 && trk (s).clips[0].len == 16 && trk (s).clips[0].notes.size() >= 12, "Akkord-Tab schreibt einen Clip in die gewählte Spur");
    }
}

// Gruppenspuren: Mischweg, Solo und Stumm, Inserts, Kreise, Undo, Speichern
static void groupTests()
{
    auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; p.prepareToPlay (48000, 256);
    p.command ("new", {});
    while (! p.project().tracks.empty()) p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks[0].id) } }));
    auto trk = [&] (const juce::String& id) -> Track& { for (auto& t : p.project().tracks) if (juce::String (t.id) == id) return t; return p.project().tracks[0]; };
    auto add = [&] (const char* inst, int pitch)
    {
        const auto id = p.command ("addTrack", args ({ { "inst", inst } }))["id"].toString();
        if (pitch > 0)
        {
            const auto c = p.command ("addClip", args ({ { "track", id }, { "start", 0 }, { "len", 64 } }));
            juce::Array<juce::var> ns, n { 0.0, 64.0, pitch, 0.8 }; ns.add (n);
            p.command ("notes", args ({ { "track", id }, { "clip", juce::String (trk (id).clips[0].id) }, { "notes", ns } }));
        }
        return id;
    };
    auto set = [&] (const juce::String& id, const char* k, juce::var v) { return p.command ("track", args ({ { "id", id }, { k, v } })); };
    const auto a = add ("synth", 57), b = add ("synth", 69);
    p.command ("transport", args ({ { "loop", false } }));
    auto level = [&] { p.command ("stop", {}); p.command ("seek", args ({ { "beat", 0 } })); render (p, 0.4); p.command ("play", {}); render (p, 1.0); return render (p, 0.5).rms; };
    const double both = level();
    set (b, "mute", true); const double onlyA = level(); set (b, "mute", false);

    juce::Array<juce::var> ids { a, b };
    const auto g = p.command ("addTrack", args ({ { "inst", "group" }, { "route", ids } }))["id"].toString();
    CHECK (trk (g).inst == Inst::Group && trk (a).out == g.toStdString() && trk (b).out == g.toStdString() && trk (g).out.empty(), "neue Gruppe nimmt die gewählten Spuren auf");
    CHECK (std::abs (level() / both - 1) < 0.1, "Gruppe auf 0 dB klingt wie ohne Gruppe");
    set (g, "vol", 0.63); const double half = level(); set (g, "vol", 0.7937);
    CHECK (std::abs (half / both - 0.5) < 0.06, "Fader der Gruppe regelt alle Spuren");
    set (g, "mute", true); CHECK (level() < 1e-5, "Stumm auf der Gruppe"); set (g, "mute", false);
    set (a, "solo", true); CHECK (std::abs (level() / onlyA - 1) < 0.1, "Solo einer Spur in der Gruppe"); set (a, "solo", false);
    const auto c = add ("synth", 64);
    set (g, "solo", true); CHECK (std::abs (level() / both - 1) < 0.1, "Solo der Gruppe spielt ihre Spuren und sonst nichts"); set (g, "solo", false);

    const auto outer = p.command ("addTrack", args ({ { "inst", "group" } }))["id"].toString();
    CHECK ((int) set (g, "out", outer)["v"] > 0 && trk (g).out == outer.toStdString(), "Gruppe in Gruppe");
    CHECK (! (bool) set (outer, "out", g) && ! (bool) set (g, "out", g) && ! (bool) set (a, "out", b) && trk (outer).out.empty(), "kein Kreis, keine Spur als Ausgang");
    set (c, "mute", true); set (outer, "vol", 0.63); CHECK (std::abs (level() / both - 0.5) < 0.06, "zwei Gruppen hintereinander"); set (outer, "vol", 0.7937);
    trk (outer).out = g.toStdString(); p.command ("transport", args ({ { "loop", false } }));       // beschädigtes Projekt mit Kreis
    CHECK (std::isfinite (level()), "ein Kreis im Projekt wird gelöst"); trk (outer).out.clear(); p.command ("transport", args ({ { "loop", false } }));

    CHECK (! (bool) p.command ("addClip", args ({ { "track", g }, { "start", 0 } })) && ! (bool) p.command ("setInstrument", args ({ { "id", g }, { "inst", "synth" } })), "Gruppen haben keine Clips und kein Instrument");
    {
        auto qMem = std::make_unique<StudioProcessor>(); auto& q = *qMem; q.prepareToPlay (48000, 256); q.applyProjectVar (p.projectVar());
        bool ok = q.project().tracks.size() == p.project().tracks.size();
        for (size_t i = 0; ok && i < q.project().tracks.size(); ++i) ok = q.project().tracks[i].out == p.project().tracks[i].out && q.project().tracks[i].inst == p.project().tracks[i].inst;
        CHECK (ok, "Gruppen gespeichert und geladen");
    }
    p.command ("delTrack", args ({ { "id", g } }));
    CHECK (trk (a).out == outer.toStdString() && std::abs (level() / both - 1) < 0.1, "Gruppe gelöscht: Spuren laufen eine Ebene weiter außen");
    p.command ("undo", {});
    CHECK (trk (a).out == g.toStdString() && std::abs (level() / both - 1) < 0.1, "Undo bringt die Gruppe zurück");
}

// FX-Kanäle mit Sends und Kompressor mit Sidechain
static void sendTests()
{
    auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; p.prepareToPlay (48000, 256);
    p.command ("new", {});
    while (! p.project().tracks.empty()) p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks[0].id) } }));
    auto trk = [&] (const juce::String& id) -> Track& { for (auto& t : p.project().tracks) if (juce::String (t.id) == id) return t; return p.project().tracks[0]; };
    auto add = [&] (const char* inst, int pitch, double len)
    {
        const auto id = p.command ("addTrack", args ({ { "inst", inst } }))["id"].toString();
        const auto c = p.command ("addClip", args ({ { "track", id }, { "start", 0 }, { "len", 64 } }));
        juce::Array<juce::var> ns, n { 0.0, len, pitch, 0.8 }; ns.add (n);
        p.command ("notes", args ({ { "track", id }, { "clip", juce::String (trk (id).clips[0].id) }, { "notes", ns } }));
        return id;
    };
    auto set = [&] (const juce::String& id, const char* k, juce::var v) { return p.command ("track", args ({ { "id", id }, { k, v } })); };
    const auto a = add ("synth", 57, 64);
    p.command ("transport", args ({ { "loop", false } }));
    auto level = [&] { p.command ("stop", {}); p.command ("seek", args ({ { "beat", 0 } })); render (p, 1.0); p.command ("play", {}); render (p, 1.0); return render (p, 0.5).rms; };
    const double dry = level();

    // ein leerer FX-Kanal gibt weiter, was der Send schickt
    juce::Array<juce::var> ids { a };
    const auto f = p.command ("addTrack", args ({ { "inst", "fx" }, { "route", ids } }))["id"].toString();
    CHECK (trk (f).inst == Inst::Fx && trk (a).sends.size() == 1 && trk (a).sends[0].to == f.toStdString(), "FX-Kanal mit Send von der gewählten Spur");
    set (a, "send", args ({ { "to", f }, { "level", 0.7937 } }));
    CHECK (std::abs (level() / dry - 2) < 0.1, "Send auf 0 dB kommt voll im FX-Kanal an");
    set (f, "mute", true); CHECK (std::abs (level() / dry - 1) < 0.05, "FX-Kanal stumm"); set (f, "mute", false);
    set (a, "solo", true); CHECK (std::abs (level() / dry - 2) < 0.1, "Solo einer Spur lässt ihren FX-Kanal offen"); set (a, "solo", false);
    set (a, "mute", true); CHECK (level() < 1e-5, "stumme Spur schickt nichts"); set (a, "mute", false);
    const auto b = add ("synth", 69, 64);
    set (f, "solo", true); CHECK (std::abs (level() / dry - 2) < 0.1, "Solo auf dem FX-Kanal öffnet nur, was ihn speist"); set (f, "solo", false);
    set (b, "mute", true);
    p.command ("track", args ({ { "id", a }, { "live", true }, { "send", args ({ { "to", f }, { "level", 0.63 } }) } }));
    CHECK (std::abs (level() / dry - 1.5) < 0.08, "Send als Regler");

    const auto f2 = p.command ("addTrack", args ({ { "inst", "fx" }, { "fx", "reverb" } }))["id"].toString();
    CHECK (trk (f2).name == "FX Hall" && trk (f2).fx.size() == 1 && trk (f2).fx[0].params[4] == 100, "FX-Kanal mit Hall, nur Effektanteil");
    CHECK ((int) set (f, "send", args ({ { "to", f2 } }))["v"] > 0 && ! (bool) set (f2, "send", args ({ { "to", f } })) && ! (bool) set (a, "send", args ({ { "to", b } })), "FX in FX, aber nie im Kreis");
    {
        auto qMem = std::make_unique<StudioProcessor>(); auto& q = *qMem; q.prepareToPlay (48000, 256); q.applyProjectVar (p.projectVar());
        CHECK (q.project().tracks[0].sends.size() == 1 && std::abs (q.project().tracks[0].sends[0].level - 0.63f) < 1e-3f, "Sends gespeichert und geladen");
    }
    p.command ("delTrack", args ({ { "id", f } }));
    CHECK (trk (a).sends.empty() && std::abs (level() / dry - 1) < 0.05, "FX-Kanal gelöscht, Send weg");
    p.command ("undo", {});
    CHECK (trk (a).sends.size() == 1 && trk (f).sends.size() == 1, "Undo bringt FX-Kanal und Sends zurück");
    set (a, "send", args ({ { "to", f }, { "off", true } })); CHECK (trk (a).sends.empty(), "Send entfernt");

    // Sidechain: eine stumme Spur drückt a
    const auto ta = "t:" + a;
    p.command ("addFx", args ({ { "target", ta }, { "kind", "comp" } }));
    for (auto [i, v] : { std::pair<int, double> { 0, 0.0 }, { 1, 20.0 }, { 4, 0.0 } }) p.command ("fxParam", args ({ { "target", ta }, { "slot", 0 }, { "i", i }, { "v", v } }));
    const double open = level();
    CHECK (std::abs (open / dry - 1) < 0.05, "Schwelle 0 dB: der Kompressor greift nicht ein");
    p.command ("fxParam", args ({ { "target", ta }, { "slot", 0 }, { "i", 0 }, { "v", -48.0 } }));
    const auto kick = add ("synth", 45, 1.0);                       // nur der erste Schlag
    set (kick, "mute", true);
    CHECK ((int) p.command ("fxKey", args ({ { "target", ta }, { "slot", 0 }, { "key", kick } }))["v"] > 0, "Sidechain gewählt");
    p.command ("stop", {}); p.command ("seek", args ({ { "beat", 0 } })); render (p, 2.0); p.command ("play", {});
    render (p, 0.2); const double ducked = render (p, 0.1).rms; render (p, 3.0); const double free = render (p, 0.5).rms;
    CHECK (ducked < 0.3 * dry && std::abs (free / dry - 1) < 0.1, "die stumme Spur drückt, danach ist der Klang wieder da");
    CHECK (! (bool) p.command ("fxKey", args ({ { "target", ta }, { "slot", 0 }, { "key", a } })), "keine Sidechain auf sich selbst");
    p.command ("delTrack", args ({ { "id", kick } })); CHECK (trk (a).fx[0].key.empty(), "Quelle gelöscht, Sidechain gelöst");
}

// Einfrieren: klingt gleich, das Instrument ist entladen, die Spur gesperrt
// Marker und MIDI-Dateien: hinaus und wieder herein ergibt dieselben Noten
static void midiFileTests()
{
    auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; p.prepareToPlay (48000, 256);
    p.command ("new", {});
    p.command ("transport", args ({ { "bpm", 97 } }));
    const auto synth = p.command ("addTrack", args ({ { "inst", "synth" }, { "name", juce::String::fromUTF8 ("Fläche") } }))["id"].toString();
    const auto drums = p.command ("addTrack", args ({ { "inst", "drums" }, { "name", "Beat" } }))["id"].toString();
    auto put = [&] (const juce::String& t, double start, std::vector<std::array<double, 4>> ns)
    {
        juce::Array<juce::var> l; for (auto& n : ns) { juce::Array<juce::var> a { n[0], n[1], (int) n[2], n[3] }; l.add (a); }
        return p.command ("addClip", args ({ { "track", t }, { "start", start }, { "len", 8 }, { "notes", l } }))["id"].toString();
    };
    put (synth, 4, { { 0, 1.5, 60, 0.5 }, { 0, 4, 64, 1 }, { 6, 9, 67, 0.25 }, { 8, 1, 70, 1 } });       // die letzte liegt hinter dem Clip-Ende, die davor ragt hinaus
    put (synth, 20, { { 1.0 / 3, 0.25, 72, 0.8 } });
    const auto muted = put (synth, 40, { { 0, 1, 30, 1 } });
    p.command ("clip", args ({ { "track", synth }, { "clip", muted }, { "mute", true } }));
    put (drums, 0, { { 0, 0.25, 36, 1 }, { 1, 0.25, 38, 1 } });
    p.project().tracks[0].clips[0].ctl.push_back ({ 2, 128, 0.75f });
    p.project().tracks[0].clips[0].ctl.push_back ({ 3, 1, 1.0f });

    const auto m1 = p.command ("marker", args ({ { "start", 16 }, { "name", "Refrain" } }))["id"].toString();
    p.command ("marker", args ({ { "start", 0 }, { "name", "Intro" } }));
    p.command ("marker", args ({ { "start", 32 }, { "end", 48 } }));
    auto& mk = p.project().markers;
    CHECK (mk.size() == 3 && mk[0].name == "Intro" && mk[1].name == "Refrain" && mk[2].end == 48, "Marker sortiert, mit Bereich");
    p.command ("marker", args ({ { "id", m1 }, { "start", 64 } }));
    CHECK (mk[2].name == "Refrain" && mk[1].end == 48, "Marker verschoben");
    p.command ("marker", args ({ { "id", m1 }, { "del", true } }));
    CHECK (mk.size() == 2, "Marker gelöscht");
    p.command ("undo", {});
    CHECK (p.project().markers.size() == 3 && ! p.command ("marker", args ({ { "id", "gibtsnicht" }, { "start", 1 } })).isObject(), "Undo bringt ihn zurück");
    auto pv = p.projectVar(); p.applyProjectVar (pv);
    CHECK (p.project().markers.size() == 3 && p.project().markers[2].name == "Refrain" && p.project().markers[1].end == 48, "Marker gespeichert und geladen");

    // Cycle, Klick und Raster legen keinen Undo-Schritt an und bleiben bei Undo stehen
    p.command ("track", args ({ { "id", synth }, { "vol", 0.3 } }));
    const int steps = (int) p.command ("project", {})["undo"];
    p.command ("transport", args ({ { "loop", false }, { "loopStart", 8 }, { "loopEnd", 24 }, { "metronome", true }, { "snap", 0.25 } }));
    p.command ("view", args ({ { "view", args ({ { "ppb", 77 } }) } }));
    CHECK ((int) p.command ("project", {})["undo"] == steps, "Cycle, Klick und Raster sind kein Undo-Schritt");
    p.command ("undo", {});
    CHECK (p.project().tracks[0].vol > 0.5f && ! p.project().loop && p.project().loopEnd == 24 && p.project().metronome && p.project().snap == 0.25, "Undo nimmt die Bearbeitung zurück, nicht den Cycle");
    pv = p.projectVar(); p.applyProjectVar (pv);
    CHECK ((int) p.project().view["ppb"] == 77, "Ansicht wird mit dem Projekt gespeichert");

    p.command ("new", {}); p.command ("undo", {});
    CHECK (! p.project().tracks.empty() && ! p.project().loop && (int) p.project().view["ppb"] == 77, "Undo nach „Neues Projekt“ bringt auch Cycle und Ansicht zurück");

    const auto f = juce::File::createTempFile (".mid");
    CHECK (p.command ("exportMidi", args ({ { "path", f.getFullPathName() } })).isObject() && f.getSize() > 100, "MIDI-Datei geschrieben");
    auto qMem = std::make_unique<StudioProcessor>(); auto& q = *qMem; q.prepareToPlay (48000, 256);
    q.command ("new", {}); while (! q.project().tracks.empty()) q.command ("delTrack", args ({ { "id", juce::String (q.project().tracks[0].id) } }));
    CHECK (q.command ("importMidi", args ({ { "path", f.getFullPathName() } })).isObject(), "MIDI-Datei gelesen");
    const auto& b = q.project();
    CHECK (b.tracks.size() == 2 && b.tracks[0].name == juce::String::fromUTF8 ("Fläche").toStdString() && b.tracks[0].inst == Inst::Synth && b.tracks[1].inst == Inst::Drums, "eine Spur je Stimme, Kanal 10 wird Drums");
    CHECK (std::abs (b.bpm - 97) < 0.01 && b.markers.size() == 3 && b.markers[0].name == "Intro", "leeres Projekt übernimmt Tempo und Marker");
    if (b.tracks.size() == 2)
    {
        const auto& n = b.tracks[0].clips[0].notes;
        auto has = [&] (double t, double len, int pitch, double vel) { return std::any_of (n.begin(), n.end(), [&] (const Note& x) { return std::abs (x.t - t) < 0.001 && std::abs (x.len - len) < 0.002 && x.pitch == pitch && std::abs (x.vel - vel) < 0.01; }); };
        CHECK (n.size() == 4 && has (4, 1.5, 60, 0.5) && has (4, 4, 64, 1) && has (10, 2, 67, 0.25) && has (20 + 1.0 / 3, 0.25, 72, 0.8), "Noten an ihrem Platz, am Clip-Ende gekürzt, stumme Clips fehlen");
        const auto& c = b.tracks[0].clips[0].ctl;
        CHECK (c.size() == 2 && c[0].num == 128 && std::abs (c[0].val - 0.75f) < 0.001f && std::abs (c[0].t - 6) < 0.001 && c[1].num == 1, "Pitchbend und Controller bleiben");
    }
    // eine einzelne Spur in eine vorhandene; Tempo und Marker bleiben dann, wie sie sind
    CHECK (p.command ("exportMidi", args ({ { "path", f.getFullPathName() }, { "track", drums } })).isObject(), "einzelne Spur exportiert");
    q.command ("transport", args ({ { "bpm", 140 } }));
    const juce::String into (q.project().tracks[0].id);
    juce::MemoryBlock raw; f.loadFileAsData (raw);
    CHECK (q.command ("importMidi", args ({ { "data", juce::Base64::toBase64 (raw.getData(), raw.getSize()) }, { "name", "beat.mid" }, { "track", into }, { "start", 12 } })).isObject()
           && q.project().tracks.size() == 2 && q.project().tracks[0].clips.size() == 2 && q.project().tracks[0].clips[1].start == 12 && q.project().bpm == 140 && q.project().markers.size() == 3,
           "in die gewählte Spur eingefügt");
    const int v = q.version();
    CHECK (! q.command ("importMidi", args ({ { "data", "AAAA" }, { "name", "x.mid" } })).isObject() && q.project().tracks.size() == 2 && q.version() == v, "kaputte Datei ändert nichts");
    // abgeschnittene Dateien dürfen nichts zum Absturz bringen
    for (size_t k = 0; k < raw.getSize(); k += 3) q.command ("importMidi", args ({ { "data", juce::Base64::toBase64 (raw.getData(), k) }, { "name", "x.mid" }, { "track", into } }));
    CHECK (render (q, 0.2).finite, "abgeschnittene Dateien werden vertragen");
    f.deleteFile();
}

// Wiedergabe mitten in einer langen Note, Cycle über einer Note, Clip löschen, während er klingt
static void chaseTests()
{
    auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; p.prepareToPlay (48000, 256);
    p.command ("new", {});
    while (! p.project().tracks.empty()) p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks[0].id) } }));
    p.command ("transport", args ({ { "bpm", 120 }, { "loop", false } }));
    const auto id = p.command ("addTrack", args ({ { "inst", "synth" } }))["id"].toString();
    juce::Array<juce::var> n { 0, 16, 60, 0.9 }, notes; notes.add (n);
    auto clip = [&] { return p.command ("addClip", args ({ { "track", id }, { "start", 0 }, { "len", 16 }, { "notes", notes } }))["id"].toString(); };
    auto c = clip();
    p.command ("seek", args ({ { "beat", 6 } })); p.command ("play", {});
    CHECK (render (p, 1.0).rms > 0.001, "Start mitten in einer langen Note: sie klingt");
    p.command ("seek", args ({ { "beat", 30 } })); render (p, 6.0);
    CHECK (render (p, 0.5).rms < 1e-4, "hinter dem Clip ist es still");
    p.command ("seek", args ({ { "beat", 9 } }));
    CHECK (render (p, 1.0).rms > 0.001, "Sprung in die Note während der Wiedergabe");
    p.command ("delClip", args ({ { "track", id }, { "clip", c } })); render (p, 6.0);
    CHECK (render (p, 0.5).rms < 1e-4, "gelöschter Clip lässt keine Note hängen");
    clip(); p.command ("transport", args ({ { "loop", true }, { "loopStart", 4 }, { "loopEnd", 6 } })); p.command ("seek", args ({ { "beat", 4 } }));
    render (p, 5.0);
    CHECK (render (p, 1.0).rms > 0.001, "Cycle innerhalb einer Note: sie klingt in jedem Durchgang");
    p.command ("stop", {}); render (p, 6.0);
    CHECK (render (p, 0.5).rms < 1e-4, "Stopp beendet sie");
    // Schläge klingen nicht nach
    p.command ("setInstrument", args ({ { "id", id }, { "inst", "drums" } })); p.project().tracks[0].clips[0].notes = { { 0, 16, 36, 1.0f } };
    p.command ("transport", args ({ { "loop", false } })); p.command ("seek", args ({ { "beat", 6 } })); p.command ("play", {});
    CHECK (render (p, 0.5).rms < 1e-4, "Drums werden nicht nachgeholt");
}

static void freezeTests()
{
    auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem; p.prepareToPlay (48000, 256);
    p.setNonRealtime (true);             // der Test rechnet schneller als Echtzeit: auf die Datei warten, statt Lücken zu hören
    p.command ("new", {});
    while (! p.project().tracks.empty()) p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks[0].id) } }));
    p.command ("transport", args ({ { "loop", false }, { "bpm", 120 } }));
    const auto id = p.command ("addTrack", args ({ { "inst", "keimling" } }))["id"].toString();
    auto trk = [&]() -> Track& { for (auto& t : p.project().tracks) if (juce::String (t.id) == id) return t; return p.project().tracks[0]; };
    p.command ("addFx", args ({ { "target", "t:" + id }, { "kind", "eq" } }));
    p.command ("track", args ({ { "id", id }, { "vol", 0.7 }, { "pan", 0.3 } }));
    auto listen = [&]
    {
        p.command ("stop", {}); p.command ("seek", args ({ { "beat", 0 } })); render (p, 1.0); p.command ("play", {});
        std::vector<double> v; for (int i = 0; i < 24; ++i) { v.push_back (render (p, 0.25).rms); }
        p.command ("stop", {}); return v;
    };
    auto freeze = [&]
    {
        if (! p.command ("freeze", args ({ { "id", id }, { "on", true } })).isObject()) return false;
        const auto end = juce::Time::getMillisecondCounter() + 40000;
        while (trk().frozen.empty() && juce::Time::getMillisecondCounter() < end) p.pumpMessages();
        return ! trk().frozen.empty();
    };
    const auto before = listen();
    CHECK (freeze(), "Keimling-Spur eingefroren");
    CHECK (p.instrumentOf (id) == nullptr && p.engine().graph()->nodes[0].fx.empty(), "Instrument und Inserts sind entladen");
    const auto after = listen();
    double worst = 0, loud = 0; for (size_t i = 0; i < before.size(); ++i) { worst = std::max (worst, std::abs (before[i] - after[i])); loud = std::max (loud, before[i]); }
    std::printf ("   lautestes Stueck %.4f, groesster Unterschied %.4f\n", loud, worst);
    CHECK (loud > 0.01 && worst < 0.12 * loud, "eingefroren klingt wie vorher, mit Fader und Pan");
    const auto cid = juce::String (trk().clips[0].id); const auto n = trk().clips[0].notes.size();
    CHECK (! p.command ("notes", args ({ { "track", id }, { "clip", cid }, { "notes", juce::Array<juce::var>() } })).isObject() && trk().clips[0].notes.size() == n && ! p.command ("addFx", args ({ { "target", "t:" + id }, { "kind", "eq" } })).isObject(), "gesperrt, solange sie eingefroren ist");
    CHECK (p.command ("track", args ({ { "id", id }, { "vol", 0.5 } })).isObject() && trk().vol == 0.5f, "Fader bleibt frei");
    {
        const auto v = p.projectVar();
        auto qMem = std::make_unique<StudioProcessor>(); auto& q = *qMem; q.prepareToPlay (48000, 256); q.applyProjectVar (v);
        CHECK (q.project().tracks[0].frozen == trk().frozen && q.instrumentOf (id) == nullptr, "eingefroren gespeichert und geladen");
        const auto f = audioFile (trk().frozen), away = f.withFileExtension ("weg"); f.moveFileTo (away);
        q.applyProjectVar (v); CHECK (q.project().tracks[0].frozen.empty() && q.instrumentOf (id) != nullptr, "fehlt die Datei, spielt die Spur wieder selbst");
        away.moveFileTo (f);
    }
    std::vector<std::string> files { trk().frozen };
    p.command ("freeze", args ({ { "id", id }, { "on", false } }));
    CHECK (trk().frozen.empty() && p.instrumentOf (id) != nullptr && trk().fx.size() == 1, "aufgetaut: Instrument und Inserts sind zurück");
    p.command ("track", args ({ { "id", id }, { "vol", 0.7 } }));
    const auto thawed = listen(); worst = 0; for (size_t i = 0; i < before.size(); ++i) worst = std::max (worst, std::abs (before[i] - thawed[i]));
    CHECK (worst < 0.12 * loud, "aufgetaut klingt wie vorher");
    CHECK (freeze(), "noch einmal eingefroren"); files.push_back (trk().frozen);
    p.command ("transport", args ({ { "bpm", 100 } })); CHECK (trk().frozen.empty(), "neues Tempo taut auf");
    p.command ("undo", {}); CHECK (trk().frozen == files.back(), "Undo friert wieder ein");
    p.command ("undo", {}); CHECK (trk().frozen.empty(), "Undo taut auf");
    p.command ("freeze", args ({ { "id", id }, { "on", true } })); p.pumpMessages(); p.pumpMessages();
    const int count = audioDir().getNumberOfChildFiles (juce::File::findFiles);
    p.command ("freeze", args ({ { "id", id }, { "on", false } })); for (int i = 0; i < 5; ++i) p.pumpMessages();
    CHECK (trk().frozen.empty() && audioDir().getNumberOfChildFiles (juce::File::findFiles) == count - 1, "Abbrechen lässt keine Datei liegen");
    const auto g = p.command ("addTrack", args ({ { "inst", "group" } }))["id"].toString();
    CHECK (! p.command ("freeze", args ({ { "id", g }, { "on", true } })).isObject(), "Gruppen lassen sich nicht einfrieren");
    pMem.reset();
    for (auto& f : files) { audioFile (f).deleteFile(); audioFile (f).withFileExtension ("peaks").deleteFile(); }
}

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);       // auch bei einem Absturz ist zu sehen, wie weit der Test kam
    juce::SystemStats::setApplicationCrashHandler ([] (void*) { std::printf ("ABSTURZ\n%s\n", juce::SystemStats::getStackBacktrace().toRawUTF8()); });
    juce::ScopedJuceInitialiser_GUI gui;
    groupTests();
    sendTests();
    midiFileTests();
    chaseTests();
    freezeTests();
    keimlingTests();
    audioClipTests();

    // ---------- Presets ----------
    {
        int bad = 0, silent = 0; double lo = 1e9, hi = 0;
        for (auto& pr : km::factoryPresets())
        {
            km::Synth s; s.prepare (48000); s.setPatch (pr.genes); s.provide();
            s.noteOn (pr.category == "Bass" ? 36 : 60, 0.8f);
            float L[256], R[256]; double sum = 0, cross = 0; float pk = 0, prev = 0;
            for (int b = 0; b < 375; ++b)   // 2 s
            {
                if (b == 250) s.noteOff (pr.category == "Bass" ? 36 : 60);
                s.render (L, R, 256);
                for (int i = 0; i < 256; ++i)
                {
                    if (! std::isfinite (L[i])) ++bad;
                    pk = std::max (pk, std::abs (L[i])); sum += L[i] * L[i];
                    if ((L[i] >= 0) != (prev >= 0)) ++cross; prev = L[i];
                }
            }
            const double rms = std::sqrt (sum / (375 * 256));
            if (rms < 0.003) { ++silent; std::printf ("   leise: %s (%.4f)\n", pr.name.c_str(), rms); }
            if (pk > 1.0f) ++bad;
            const double zc = cross / 2.0;   // Nulldurchgänge pro Sekunde ~ Helligkeit
            lo = std::min (lo, zc); hi = std::max (hi, zc);
            std::printf ("   %-16s %-7s RMS %.3f  Spitze %.2f  Helligkeit %5.0f\n", pr.name.c_str(), pr.category.c_str(), rms, pk, zc);
        }
        CHECK (bad == 0, "Presets: keine ungültigen Werte, kein Clipping");
        CHECK (silent == 0, "Presets: alle hörbar");
        CHECK (km::factoryPresets().size() >= 30, "mindestens 30 Presets");
    }

    // ---------- Effekte ----------
    {
        int bad = 0;
        for (auto& t : fxTypes())
        {
            auto fx = createFx (t.id); fx->prepare (48000, 512);
            juce::Random r (1); float peak = 0;
            for (int b = 0; b < 200; ++b)
            {
                float L[512], R[512];
                for (int i = 0; i < 512; ++i) { L[i] = r.nextFloat() * 0.5f - 0.25f + 0.4f * std::sin (i * 0.05f); R[i] = L[i] * 0.8f; }
                fx->process (L, R, 512);
                for (int i = 0; i < 512; ++i) { if (! std::isfinite (L[i]) || ! std::isfinite (R[i])) ++bad; peak = std::max (peak, std::abs (L[i])); }
            }
            std::printf ("   %-12s Spitze %.2f\n", t.name, peak);
            if (peak > 4) ++bad;
        }
        CHECK (bad == 0, "alle Effekte stabil und endlich");
    }

    auto pMem = std::make_unique<StudioProcessor>(); auto& p = *pMem;      // 140 KB: nicht auf den Stapel (Windows: 1 MB)
    p.prepareToPlay (48000, 512);

    // ---------- Wiedergabe des Startprojekts ----------
    CHECK (p.project().tracks.size() == 2 && p.project().tracks[0].inst == Inst::Keimling, "Startprojekt: Keimling-Spur und Drums");
    p.command ("play", {});
    auto s1 = render (p, 4.0);
    std::printf ("   Startprojekt: RMS %.4f, Spitze %.3f\n", s1.rms, s1.peak);
    CHECK (s1.finite && s1.rms > 0.01 && s1.peak <= 1.0f, "Startprojekt klingt, endlich, nicht übersteuert");
    auto tick = p.tickVar();
    CHECK (tick["m"].size() == 2, "Pegelanzeigen für alle Spuren");
    {
        // Keimling allein: klingt im Takt des Arrangements
        p.command ("track", args ({ { "id", juce::String (p.project().tracks[1].id) }, { "mute", true } }));
        auto sk = render (p, 3.0);
        std::printf ("   Keimling-Spur allein: RMS %.4f\n", sk.rms);
        CHECK (sk.finite && sk.rms > 0.005, "Keimling-Spur klingt im Arrangement");
        p.command ("track", args ({ { "id", juce::String (p.project().tracks[1].id) }, { "mute", false } }));
    }
    // Akkord-Generator legt Bass/Akkorde/Arpeggio an (für die folgenden Tests)
    p.command ("chords", args ({ { "bars", 8 }, { "key", 9 }, { "scale", 1 }, { "start", 0 } }));
    CHECK (p.project().tracks.size() == 5, "Akkord-Generator legt 3 Spuren an");
    CHECK ((double) tick["b"] > 1.0, "Abspielposition läuft");

    // ---------- Cycle ----------
    p.command ("transport", args ({ { "loop", true }, { "loopStart", 0 }, { "loopEnd", 4 } }));
    render (p, 5.0);
    CHECK (p.engine().position.load() < 4.0001, "Cycle bleibt im Bereich");

    // ---------- Undo/Redo ----------
    const auto n0 = p.project().tracks.size();
    p.command ("addTrack", args ({ { "inst", "synth" } }));
    CHECK (p.project().tracks.size() == n0 + 1, "Spur hinzugefügt");
    p.command ("undo", {});
    CHECK (p.project().tracks.size() == n0, "Undo entfernt sie wieder");
    p.command ("redo", {});
    CHECK (p.project().tracks.size() == n0 + 1, "Redo stellt sie wieder her");
    p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks.back().id) } }));

    // ---------- Effekte in Spuren ----------
    const auto bassId = juce::String (p.project().tracks[2].id);
    const auto keimId = juce::String (p.project().tracks[0].id);
    for (auto& t : fxTypes()) p.command ("addFx", args ({ { "target", "t:" + bassId }, { "kind", t.id } }));
    CHECK (p.project().tracks[2].fx.size() == (size_t) maxInserts, "höchstens 8 Inserts pro Spur");
    auto s2 = render (p, 2.0);
    CHECK (s2.finite && s2.peak <= 1.0f, "volle Insert-Kette stabil");
    p.command ("fxParam", args ({ { "target", "t:" + bassId }, { "slot", 0 }, { "i", 0 }, { "v", 6.0 } }));
    CHECK (std::abs (p.project().tracks[2].fx[0].params[0] - 6.0f) < 1e-4f, "Effekt-Parameter gesetzt");

    // ---------- MIDI-Lernen ----------
    p.command ("learn", args ({ { "target", "t:" + bassId + ".vol" } }));
    {
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::controllerEvent (1, 21, 64), 0);
        render (p, 0.05, &m);
    }
    CHECK (p.project().maps.size() == 1 && p.project().maps[0].cc == 21, "CC 21 gelernt");
    {
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::controllerEvent (1, 21, 0), 0);
        render (p, 0.05, &m);
    }
    CHECK (p.project().tracks[2].vol < 0.01f, "CC 21 steuert die Lautstärke");
    p.command ("track", args ({ { "id", bassId }, { "vol", 0.79 } }));

    // ---------- Programmwechsel ----------
    p.command ("select", args ({ { "id", bassId } }));
    {
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::programChange (1, 3), 0);
        render (p, 0.05, &m);
    }
    CHECK (p.project().tracks[2].preset == km::factoryPresets()[3].name, "Programmwechsel lädt Preset 3");

    // ---------- Aufnahme ----------
    {
        p.command ("stop", {}); p.command ("stop", {});
        p.command ("transport", args ({ { "loop", false } }));
        p.command ("track", args ({ { "id", bassId }, { "arm", true } }));
        const auto clipsBefore = p.project().tracks[2].clips.size();
        p.command ("rec", {});
        juce::MidiBuffer m;
        m.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 100), 100);
        render (p, 0.5, &m);
        juce::MidiBuffer m2; m2.addEvent (juce::MidiMessage::noteOff (1, 48), 10);
        render (p, 0.2, &m2);
        p.command ("rec", {}); p.command ("stop", {});
        render (p, 0.05);
        const auto& cl = p.project().tracks[2].clips;
        CHECK (cl.size() == clipsBefore + 1 && ! cl.back().notes.empty() && cl.back().notes[0].pitch == 48, "Aufnahme erzeugt Clip mit Note");
        p.command ("track", args ({ { "id", bassId }, { "arm", false } }));
    }

    // ---------- Controller in Clips ----------
    {
        p.command ("track", args ({ { "id", bassId }, { "arm", true } }));
        const auto before = p.project().tracks[2].clips.size();
        p.command ("rec", {});
        juce::MidiBuffer m;
        m.addEvent (juce::MidiMessage::controllerEvent (1, 1, 90), 50);
        m.addEvent (juce::MidiMessage::pitchWheel (1, 12000), 60);
        m.addEvent (juce::MidiMessage::noteOn (1, 50, (juce::uint8) 90), 70);
        render (p, 0.3, &m);
        p.command ("rec", {}); p.command ("stop", {});
        render (p, 0.05);
        const auto& cl = p.project().tracks[2].clips;
        bool cc1 = false, pb = false;
        if (cl.size() == before + 1) for (auto& e : cl.back().ctl) { cc1 |= e.num == 1; pb |= e.num == 128; }
        CHECK (cc1 && pb, "Aufnahme speichert Controller und Pitchbend im Clip");
        auto ev = buildEvents (p.project().tracks[2]);
        int ctlEv = 0; for (auto& e : ev->ev) ctlEv += e.on >= 2;
        CHECK (ctlEv >= 2, "Controller werden wieder abgespielt");
        p.command ("track", args ({ { "id", bassId }, { "arm", false } }));
    }

    // ---------- Keimling spielt eine andere Spur (MIDI-Quelle) und wird aufgenommen ----------
    {
        auto r = p.command ("addTrack", args ({ { "inst", "synth" }, { "name", "Keimling-Noten" } }));
        const auto dst = r["id"].toString();
        p.command ("track", args ({ { "id", dst }, { "midiSrc", keimId }, { "arm", true } }));
        p.command ("stop", {}); p.command ("stop", {});
        p.command ("rec", {});
        render (p, 4.0);
        p.command ("rec", {}); p.command ("stop", {});
        render (p, 0.05);
        Track* t = nullptr; for (auto& x : p.project().tracks) if (x.id == dst.toStdString()) t = &x;
        const size_t notes = t && ! t->clips.empty() ? t->clips.back().notes.size() : 0;
        std::printf ("   aufgenommene Keimling-Noten: %zu\n", notes);
        CHECK (notes > 4, "Keimling-Noten spielen die Zielspur und werden aufgenommen");
        p.command ("delTrack", args ({ { "id", dst } }));
    }

    // ---------- Automation aufnehmen und abspielen ----------
    {
        p.command ("stop", {}); p.command ("stop", {});
        p.command ("rec", {});
        render (p, 0.3);
        p.command ("track", args ({ { "id", bassId }, { "vol", 0.2 }, { "live", true } }));
        render (p, 0.5);
        p.command ("track", args ({ { "id", bassId }, { "vol", 0.9 }, { "live", true } }));
        render (p, 0.3);
        p.command ("rec", {}); p.command ("stop", {});
        render (p, 0.05);
        bool lane = false; for (auto& l : p.project().autom) if (l.target == ("t:" + bassId + ".vol").toStdString() && l.pts.size() >= 2) lane = true;
        CHECK (lane, "Reglerbewegung als Automation aufgenommen");
        p.command ("track", args ({ { "id", bassId }, { "vol", 0.5 } }));
        p.command ("stop", {}); p.command ("stop", {});
        p.command ("play", {});
        render (p, 0.2);
        const float v1 = p.project().tracks[2].vol;
        render (p, 0.7);
        const float v2 = p.project().tracks[2].vol;
        p.command ("stop", {});
        std::printf ("   Automation: %.2f -> %.2f\n", v1, v2);
        CHECK (std::abs (v1 - 0.5f) > 0.05f && v2 > v1, "Automation wird abgespielt");
        p.command ("autoDel", args ({ { "i", 0 } }));
    }

    // ---------- Parameter des Keimling-Instruments ----------
    {
        auto ps = p.command ("pluginParams", args ({ { "id", keimId } }));
        CHECK (ps.isArray() && ps.size() > 3, "Keimling-Parameter als Regler verfügbar");
        auto r = p.command ("pluginParam", args ({ { "id", keimId }, { "i", 0 }, { "v", 0.4 } }));
        CHECK (r.isObject(), "Keimling-Parameter setzen");
    }

    // ---------- WAV-Export ----------
    {
        p.command ("transport", args ({ { "loop", true }, { "loopStart", 0 }, { "loopEnd", 4 } }));
        auto r = p.command ("exportAudio", {});
        CHECK (r.isObject(), "Export gestartet");
        for (int k = 0; k < 40 && p.tickVar()["export"]["on"]; ++k) render (p, 0.25);
        const juce::File f (r["file"].toString());
        std::printf ("   Export: %s (%lld Bytes)\n", f.getFileName().toRawUTF8(), (long long) f.getSize());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::InputStream> in (f.createInputStream());
        std::unique_ptr<juce::AudioFormatReader> rd (in ? wav.createReaderFor (in.release(), true) : nullptr);
        const double secs = rd ? (double) rd->lengthInSamples / rd->sampleRate : 0;
        float hi = 0; if (rd) { juce::AudioBuffer<float> b (2, (int) rd->lengthInSamples); rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true); hi = b.getMagnitude (0, b.getNumSamples()); }
        CHECK (rd && secs > 2.0 && hi > 0.01f, "WAV enthält den Cycle-Bereich (ca. 2,2 s bei 110 BPM + Ausklang)");
        CHECK (p.project().loop, "Cycle nach dem Export wiederhergestellt");
        f.deleteFile();
    }

    // ---------- altes Keimling-Projekt (vor dem Arrangement) ----------
    {
        KeimlingProcessor k; k.prepareToPlay (48000, 512);
        juce::MemoryBlock mb; k.getStateInformation (mb);
        auto qMem = std::make_unique<StudioProcessor>(); auto& q = *qMem; q.prepareToPlay (48000, 512);
        q.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (q.project().tracks.size() == 1 && q.project().tracks[0].inst == Inst::Keimling, "altes Keimling-Projekt wird als Keimling-Spur geöffnet");
    }

    // ---------- Akkord-Generator ----------
    p.command ("chords", args ({ { "bars", 16 }, { "key", 0 }, { "scale", 0 }, { "start", 64 } }));
    {
        bool found = false;
        for (auto& c : p.project().tracks[3].clips) if (std::abs (c.start - 64) < 1e-6 && std::abs (c.len - 64) < 1e-6 && ! c.notes.empty()) found = true;
        CHECK (found, "Akkord-Generator schreibt 16 Takte ab Takt 17");
        int empty = 0;
        for (int i = 0; i < 60; ++i)
        {
            p.command ("chords", args ({ { "bars", 16 }, { "key", 0 }, { "scale", 0 }, { "start", 64 } }));
            for (auto& t : p.project().tracks) for (auto& c : t.clips) if (std::abs (c.start - 64) < 1e-6 && c.notes.empty()) ++empty;
        }
        CHECK (empty == 0, "Akkord-Generator schreibt nie einen leeren Clip");
    }

    // ---------- Arrangement: mehrere Clips, Instrument wechseln, Automation (Befehle der Oberfläche) ----------
    {
        auto list = [] (std::initializer_list<juce::var> v) { juce::Array<juce::var> l; for (auto& x : v) l.add (x); return juce::var (l); };
        auto qMem = std::make_unique<StudioProcessor>(); auto& q = *qMem; q.prepareToPlay (48000, 512);
        const auto id = q.command ("addTrack", args ({ { "inst", "synth" } }))["id"].toString();
        auto trk = [&]() -> Track& { for (auto& t : q.project().tracks) if (t.id == id.toStdString()) return t; return q.project().tracks[0]; };
        const auto cid = q.command ("addClip", args ({ { "track", id }, { "start", 0 }, { "len", 4 }, { "notes", list ({ list ({ 0, 1, 60, 0.8 }), list ({ 2, 1, 64, 0.8 }) }) } }))["id"].toString();
        trk().clips[0].ctl.push_back ({ 3.0, 1, 0.5f });
        q.command ("clipOps", args ({ { "ops", list ({ args ({ { "op", "split" }, { "track", id }, { "clip", cid }, { "at", 2 } }) }) } }));
        CHECK (trk().clips.size() == 2 && trk().clips[0].ctl.empty() && trk().clips[1].ctl.size() == 1 && std::abs (trk().clips[1].ctl[0].t - 1.0) < 1e-9, "Teilen nimmt Controller richtig mit");
        q.command ("clipOps", args ({ { "ops", list ({ args ({ { "op", "glue" }, { "track", id }, { "clips", list ({ juce::String (trk().clips[0].id), juce::String (trk().clips[1].id) }) } }) }) } }));
        CHECK (trk().clips.size() == 1 && trk().clips[0].notes.size() == 2 && std::abs (trk().clips[0].len - 4) < 1e-9, "Verbinden macht das Teilen rückgängig");
        auto trim = [&] (double to) { q.command ("clipOps", args ({ { "ops", list ({ args ({ { "op", "set" }, { "track", id }, { "clip", juce::String (trk().clips[0].id) }, { "trimTo", to } }) }) } })); };
        trim (1); CHECK (std::abs (trk().clips[0].start - 1) < 1e-9 && trk().clips[0].notes[0].t < 0 && buildEvents (trk())->ev.size() == 3, "linker Rand verbirgt Noten");
        trim (0); CHECK (std::abs (trk().clips[0].notes[0].t) < 1e-9, "und holt sie wieder hervor");

        // Automation folgt dem Effekt, wenn sich die Reihenfolge ändert
        const auto tgt = "t:" + id;
        q.command ("addFx", args ({ { "target", tgt }, { "kind", "eq" } })); q.command ("addFx", args ({ { "target", tgt }, { "kind", "reverb" } }));
        q.command ("autoSet", args ({ { "target", tgt + ".fx1.p0" }, { "pts", list ({ list ({ 4, 2.0 }), list ({ 0, 0.25 }) }) } }));
        auto& au = q.project().autom;
        CHECK (au.size() == 1 && au[0].pts.size() == 2 && au[0].pts[0].first == 0 && au[0].pts[1].second == 1.0f, "Automation gesetzt, sortiert und begrenzt");
        q.command ("moveFx", args ({ { "target", tgt }, { "slot", 1 }, { "to", 0 } }));
        CHECK (q.project().autom[0].target == (tgt + ".fx0.p0").toStdString(), "Automation folgt dem verschobenen Effekt");
        q.command ("delFx", args ({ { "target", tgt }, { "slot", 0 } }));
        CHECK (q.project().autom.empty(), "Automation entfällt mit dem Effekt");
        CHECK (! q.command ("autoSet", args ({ { "target", "t:gibtsnicht.vol" } })).isObject(), "Automation für unbekannte Spur abgelehnt");

        CHECK (q.command ("setInstrument", args ({ { "id", id }, { "inst", "keimling" } })).isObject() && trk().inst == Inst::Keimling && trk().clips.size() == 1 && trk().fx.size() == 1, "Instrument gewechselt, Clips und Inserts bleiben");
        CHECK (! q.command ("setInstrument", args ({ { "id", id }, { "inst", "plugin" }, { "pluginId", "gibtsnicht" } })).isObject() && trk().inst == Inst::Keimling, "unbekanntes Plugin ändert nichts");

        // Regler in der Ansicht von Keimling: Bewegung wird als Automation geschrieben, eigene Werte laufen nicht im Kreis
        {
            const auto k0 = juce::String (q.project().tracks[0].id);
            auto* par = q.instrumentOf (k0)->getParameters()[0];
            q.pumpMessages(); q.command ("autoWrite", args ({ { "on", true } })); q.command ("play", {}); render (q, 0.3);
            par->setValueNotifyingHost (0.3f); render (q, 0.1);
            CHECK (q.project().autom.empty(), "von außen gesetzte Werte werden nicht aufgezeichnet");
            par->beginChangeGesture(); par->setValueNotifyingHost (0.7f); render (q, 0.2); par->setValueNotifyingHost (0.5f); render (q, 0.1); par->endChangeGesture(); render (q, 0.1);
            CHECK (q.project().autom.size() == 1 && q.project().autom[0].target == ("t:" + k0 + ".pp.0").toStdString() && q.project().autom[0].pts.size() == 2, "Reglerbewegung im Keimling-Fenster wird Automation");
            q.command ("stop", {}); q.command ("autoWrite", args ({ { "on", false } })); q.command ("autoRemove", args ({ { "target", "t:" + k0 + ".pp.0" } }));
        }

        // Laden stellt den gespeicherten Klang wieder her, auch wenn die Spur schon offen ist
        const auto keim = juce::String (q.project().tracks[0].id);
        auto val = [&] { return (double) q.command ("pluginParams", args ({ { "id", keim } }))[0]["v"]; };
        q.command ("pluginParam", args ({ { "id", keim }, { "i", 0 }, { "v", 0.2 } }));
        const auto before = val();
        const auto sv = q.command ("save", args ({ { "asNew", true }, { "name", "Klangtest" } }));
        q.command ("pluginParam", args ({ { "id", keim }, { "i", 0 }, { "v", 0.9 } }));
        const auto moved = val();
        q.command ("load", args ({ { "uuid", sv["uuid"] } }));
        std::printf ("   Keimling-Parameter: gespeichert %.3f, verstellt %.3f, geladen %.3f\n", before, moved, val());
        CHECK (std::abs (before - moved) > 0.05 && std::abs (val() - before) < 0.02, "Laden stellt den Keimling-Klang wieder her");
        q.command ("delete", args ({ { "uuid", sv["uuid"] } }));
    }

    // ---------- Projekt speichern / laden ----------
    {
        auto json = juce::JSON::toString (p.projectVar());
        Project q;
        CHECK (fromVar (juce::JSON::parse (json), q), "Projekt-JSON lesbar");
        CHECK (q.tracks.size() == p.project().tracks.size() && q.tracks[2].fx.size() == p.project().tracks[2].fx.size()
               && q.tracks[2].clips.size() == p.project().tracks[2].clips.size() && q.maps.size() == 1, "Spuren, Inserts, Clips und MIDI-Zuordnung bleiben erhalten");
        juce::MemoryBlock mb; p.getStateInformation (mb);
        auto p2Mem = std::make_unique<StudioProcessor>(); auto& p2 = *p2Mem; p2.prepareToPlay (48000, 512);
        p2.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (p2.project().tracks.size() == p.project().tracks.size() && ! p2.project().tracks[0].keimState.empty(), "DAW-Zustand wiederhergestellt (mit Keimling-Zustand)");
        auto sv = p.command ("save", args ({ { "asNew", true }, { "name", "Testprojekt" } }));
        CHECK ((bool) sv["saved"], "Projekt gespeichert");
        auto list = p.command ("list", {});
        bool inList = false; for (auto& x : *list.getArray()) if (x["uuid"] == sv["uuid"]) inList = true;
        CHECK (inList, "Projekt in der Liste");
        CHECK (p.command ("load", args ({ { "uuid", sv["uuid"] } })).isObject(), "Projekt per UUID geladen");
        p.command ("delete", args ({ { "uuid", sv["uuid"] } }));
    }

    // ---------- VST3-Host ----------
    if (argc > 1)
    {
        const juce::File vst { juce::String (argv[1]) };
        p.command ("addPluginFile", args ({ { "path", vst.getFullPathName() } }));
        auto list = p.command ("plugins", {});
        juce::String id;
        for (auto& x : *list.getArray()) if (x["name"].toString().contains ("Keimling")) id = x["id"].toString();
        CHECK (id.isNotEmpty(), "VST3-Plugin gefunden");
        auto r = p.command ("addTrack", args ({ { "inst", "plugin" }, { "pluginId", id } }));
        CHECK (r.isObject(), "VST3 als Instrument-Spur geladen");
        p.command ("stop", {});
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
        p.command ("select", args ({ { "id", r["id"] } }));
        for (auto& t : p.project().tracks) if (t.id != r["id"].toString().toStdString()) t.mute = true;
        p.command ("track", args ({ { "id", r["id"] }, { "mute", false } }));
        auto s3 = render (p, 1.0, &m);
        std::printf ("   VST3-Spur: RMS %.4f\n", s3.rms);
        CHECK (s3.finite && s3.rms > 0.001, "gehostetes VST3 klingt");
        juce::MemoryBlock mb; p.getStateInformation (mb);
        auto p3Mem = std::make_unique<StudioProcessor>(); auto& p3 = *p3Mem; p3.prepareToPlay (48000, 512);
        p3.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (p3.project().tracks.back().inst == Inst::Plugin && ! p3.project().tracks.back().pluginState.empty(), "Plugin-Zustand im Projekt gespeichert");

        // Einfrieren eines fremden Plugins
        const auto tid = r["id"].toString();
        auto hosted = [&]() -> Track& { for (auto& t : p.project().tracks) if (juce::String (t.id) == tid) return t; return p.project().tracks[0]; };
        const auto cid = p.command ("addClip", args ({ { "track", tid }, { "start", 0 }, { "len", 4 } }))["id"];
        juce::Array<juce::var> note { 0.0, 4.0, 60, 0.9 }, notes; notes.add (note);
        p.command ("notes", args ({ { "track", tid }, { "clip", cid }, { "notes", notes } }));
        CHECK (p.command ("freeze", args ({ { "id", tid }, { "on", true } })).isObject(), "Einfrieren des VST3 gestartet");
        const auto until = juce::Time::getMillisecondCounter() + 40000;
        while (hosted().frozen.empty() && juce::Time::getMillisecondCounter() < until) p.pumpMessages();
        CHECK (! hosted().frozen.empty() && p.instrumentOf (tid) == nullptr, "VST3 eingefroren und entladen");
        p.setNonRealtime (true);
        p.command ("seek", args ({ { "beat", 0 } })); p.command ("play", {});
        CHECK (render (p, 1.0).rms > 0.001, "eingefrorenes VST3 klingt"); p.command ("stop", {}); p.setNonRealtime (false);
        const auto file = audioFile (hosted().frozen);
        p.command ("freeze", args ({ { "id", tid }, { "on", false } }));
        CHECK (p.instrumentOf (tid) != nullptr, "VST3 nach dem Auftauen wieder geladen");
        file.deleteFile(); file.withFileExtension ("peaks").deleteFile();
    }
    else std::printf ("(VST3-Host-Test übersprungen: Pfad zu einem .vst3 als Argument angeben)\n");

    std::printf (fails ? "\n%d Fehler\n" : "\nAlle Tests bestanden\n", fails);
    return fails ? 1 : 0;
}
