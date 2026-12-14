// Test von Keimling Studio ohne Oberfläche: Wiedergabe, Effekte, Presets, Projekte,
// Undo, MIDI-Lernen, Programmwechsel, Aufnahme, Akkord-Generator, Cycle und VST3-Hosting.
#include "studio/StudioProcessor.h"
#include "Presets.h"
#include "Synth.h"
#include <cstdio>

using namespace st;
juce::AudioProcessorEditor* StudioProcessor::createEditor() { return nullptr; }   // Test ohne Oberfläche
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

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    // ---------- Presets ----------
    {
        int bad = 0, silent = 0; double lo = 1e9, hi = 0;
        for (auto& pr : km::factoryPresets())
        {
            km::Synth s; s.prepare (48000); s.setPatch (pr.genes);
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

    StudioProcessor p;
    p.prepareToPlay (48000, 512);

    // ---------- Wiedergabe des Startprojekts ----------
    CHECK (p.project().tracks.size() == 4, "Startprojekt hat 4 Spuren (Drums, Bass, Akkorde, Arpeggio)");
    p.command ("play", {});
    auto s1 = render (p, 4.0);
    std::printf ("   Startprojekt: RMS %.4f, Spitze %.3f\n", s1.rms, s1.peak);
    CHECK (s1.finite && s1.rms > 0.01 && s1.peak <= 1.0f, "Startprojekt klingt, endlich, nicht übersteuert");
    auto tick = p.tickVar();
    CHECK (tick["m"].size() == 4, "Pegelanzeigen für alle Spuren");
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
    const auto bassId = juce::String (p.project().tracks[1].id);
    for (auto& t : fxTypes()) p.command ("addFx", args ({ { "target", "t:" + bassId }, { "kind", t.id } }));
    CHECK (p.project().tracks[1].fx.size() == (size_t) maxInserts, "höchstens 8 Inserts pro Spur");
    auto s2 = render (p, 2.0);
    CHECK (s2.finite && s2.peak <= 1.0f, "volle Insert-Kette stabil");
    p.command ("fxParam", args ({ { "target", "t:" + bassId }, { "slot", 0 }, { "i", 0 }, { "v", 6.0 } }));
    CHECK (std::abs (p.project().tracks[1].fx[0].params[0] - 6.0f) < 1e-4f, "Effekt-Parameter gesetzt");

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
    CHECK (p.project().tracks[1].vol < 0.01f, "CC 21 steuert die Lautstärke");
    p.command ("track", args ({ { "id", bassId }, { "vol", 0.79 } }));

    // ---------- Programmwechsel ----------
    p.command ("select", args ({ { "id", bassId } }));
    {
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::programChange (1, 3), 0);
        render (p, 0.05, &m);
    }
    CHECK (p.project().tracks[1].preset == km::factoryPresets()[3].name, "Programmwechsel lädt Preset 3");

    // ---------- Aufnahme ----------
    {
        p.command ("stop", {}); p.command ("stop", {});
        p.command ("transport", args ({ { "loop", false } }));
        p.command ("track", args ({ { "id", bassId }, { "arm", true } }));
        const auto clipsBefore = p.project().tracks[1].clips.size();
        p.command ("rec", {});
        juce::MidiBuffer m;
        m.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 100), 100);
        render (p, 0.5, &m);
        juce::MidiBuffer m2; m2.addEvent (juce::MidiMessage::noteOff (1, 48), 10);
        render (p, 0.2, &m2);
        p.command ("rec", {}); p.command ("stop", {});
        render (p, 0.05);
        const auto& cl = p.project().tracks[1].clips;
        CHECK (cl.size() == clipsBefore + 1 && ! cl.back().notes.empty() && cl.back().notes[0].pitch == 48, "Aufnahme erzeugt Clip mit Note");
        p.command ("track", args ({ { "id", bassId }, { "arm", false } }));
    }

    // ---------- Akkord-Generator ----------
    p.command ("chords", args ({ { "bars", 16 }, { "key", 0 }, { "scale", 0 }, { "start", 64 } }));
    {
        bool found = false;
        for (auto& c : p.project().tracks[2].clips) if (std::abs (c.start - 64) < 1e-6 && std::abs (c.len - 64) < 1e-6 && ! c.notes.empty()) found = true;
        CHECK (found, "Akkord-Generator schreibt 16 Takte ab Takt 17");
    }

    // ---------- Projekt speichern / laden ----------
    {
        auto json = juce::JSON::toString (p.projectVar());
        Project q;
        CHECK (fromVar (juce::JSON::parse (json), q), "Projekt-JSON lesbar");
        CHECK (q.tracks.size() == p.project().tracks.size() && q.tracks[1].fx.size() == p.project().tracks[1].fx.size()
               && q.tracks[2].clips.size() == p.project().tracks[2].clips.size() && q.maps.size() == 1, "Spuren, Inserts, Clips und MIDI-Zuordnung bleiben erhalten");
        juce::MemoryBlock mb; p.getStateInformation (mb);
        StudioProcessor p2; p2.prepareToPlay (48000, 512);
        p2.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (p2.project().tracks.size() == p.project().tracks.size(), "DAW-Zustand wiederhergestellt");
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
        StudioProcessor p3; p3.prepareToPlay (48000, 512);
        p3.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (p3.project().tracks.back().inst == Inst::Plugin && ! p3.project().tracks.back().pluginState.empty(), "Plugin-Zustand im Projekt gespeichert");
    }
    else std::printf ("(VST3-Host-Test übersprungen: Pfad zu einem .vst3 als Argument angeben)\n");

    std::printf (fails ? "\n%d Fehler\n" : "\nAlle Tests bestanden\n", fails);
    return fails ? 1 : 0;
}
