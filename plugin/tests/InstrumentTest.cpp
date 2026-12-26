// Test des Keimling-Instruments ohne Oberfläche: Parameter <-> Gene, Slots mit eigenem Klang,
// Phasen nach Songposition, Akkorde wählen und festhalten, Tasten-Akkorde, Undo, Zustand.
#include "Ear.h"
#include "Factory.h"
#include "PluginProcessor.h"
#include "Synth.h"
#include "Recipes.h"
#include "song/Gentle.h"
#include <memory>
#include <cstdio>
#include <map>
#include <set>

juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return nullptr; }
static int fails = 0;
int aiTests();   // AiTest.cpp
int songTests (const juce::StringArray&);   // SongTest.cpp
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FEHLER (Zeile %d): %s\n", __LINE__, msg); ++fails; } else std::printf ("ok: %s\n", msg); } while (0)

using juce::var;
static var args (std::initializer_list<std::pair<const char*, var>> kv)
{
    auto* o = new juce::DynamicObject();
    for (auto& x : kv) o->setProperty (x.first, x.second);
    return var (o);
}

struct Head : juce::AudioPlayHead
{
    double beat = 0; bool playing = false; double bpm = 120;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p; p.setBpm (bpm); p.setIsPlaying (playing); p.setPpqPosition (beat); return p;
    }
};

struct Result { double rms = 0; float peak = 0, step = 0; bool finite = true; std::vector<juce::MidiMessage> midi; };

static Result render (KeimlingProcessor& p, Head& h, double beats, juce::MidiBuffer first = {}, int block = 256)
{
    Result r; double sum = 0; long count = 0; float prev = 0;
    juce::AudioBuffer<float> buf (2, block);
    const double per = h.bpm / 60.0 / 48000.0;
    for (double done = 0; done < beats - 1e-9; done += block * per)
    {
        juce::MidiBuffer m; m.swapWith (first); first.clear();
        p.processBlock (buf, m);
        for (const auto e : m) r.midi.push_back (e.getMessage());
        for (int i = 0; i < block; ++i)
            for (int c = 0; c < 2; ++c)
            {
                const float x = buf.getSample (c, i);
                if (! std::isfinite (x)) r.finite = false;
                r.peak = std::max (r.peak, std::abs (x)); sum += x * x; ++count;
                if (c == 0) { r.step = std::max (r.step, std::abs (x - prev)); prev = x; }
            }
        if (h.playing) h.beat += block * per;
        p.syncNow();
    }
    r.rms = std::sqrt (sum / (double) std::max (1L, count));
    return r;
}

static juce::String chordNames (KeimlingProcessor& p, int stage = 0)
{
    juce::String s;
    const auto v = p.command ("h.chords", args ({ { "s", stage } }));
    for (auto& c : *v["chords"].getArray()) s << c[2].toString() << (((int) c[5]) ? "* " : " ");
    return s.trim();
}

static int balance (const Result& r)    // Note-Ons minus Note-Offs
{
    int n = 0; for (auto& m : r.midi) n += m.isNoteOn() ? 1 : m.isNoteOff() ? -1 : 0; return n;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::StringArray all;
    for (int i = 1; i < argc; ++i) all.add (juce::String::fromUTF8 (argv[i]));
    if (song::runAsHelper (all)) return 0;                                      // vom Lied-Test als eigenes Programm gestartet
    if (argc > 1 && juce::String (argv[1]) == "ki") return aiTests() ? 1 : 0;   // only the language model part
    if (argc > 1 && juce::String (argv[1]) == "lied") { juce::StringArray more; for (int i = 2; i < argc; ++i) more.add (juce::String::fromUTF8 (argv[i])); return songTests (more) ? 1 : 0; }
    auto value = [] (KeimlingProcessor& p, const char* id) { return p.params.getRawParameterValue (id)->load(); };
    auto host = [] (KeimlingProcessor& p, const char* id, float v01) { p.params.getParameter (id)->setValueNotifyingHost (v01); };

    const auto pPtr = std::make_unique<KeimlingProcessor>(); auto& p = *pPtr; Head head;
    p.setPlayHead (&head);
    p.setPlayConfigDetails (0, 2, 48000, 256);
    p.prepareToPlay (48000, 256);

    // ---------- Parameter ----------
    {
        CHECK (p.getParameters().size() < 256, "alle Parameter passen in die Liste des Arrangements");
        CHECK (p.getParameters()[0]->getName (40) == "Ast" && p.getParameters()[7]->getName (40) == "Arpeggio", "alte Parameter behalten ihren Platz");
        p.command ("setGene", args ({ { "i", (int) km::F1C }, { "v", 0.31 } }));
        CHECK (std::abs (value (p, "g_f1c") - 0.31f) < 1e-6f, "Gen in der Oberfläche bewegt den Host-Parameter");
        host (p, "g_f1c", 0.62f); p.syncNow();
        CHECK (std::abs ((double) p.stateVar()["genes"][(int) km::F1C] - 0.62) < 1e-4, "Automation ändert das Gen");
        host (p, "h0", (7 + 0.5f) / 12); p.syncNow();
        CHECK ((int) p.harmonyVar()["key"] == 7, "Automation ändert die Tonart");
        p.command ("h.set", args ({ { "k", "key" }, { "v", 2 } }));
        CHECK (std::abs (value (p, "h0") - 2.5f / 12) < 1e-6f, "Tonart in der Oberfläche bewegt den Parameter");
        CHECK (p.params.getParameter ("h0")->getCurrentValueAsText() == "D", "Tonart als Text");
        std::printf ("   Filter-Text: %s\n", p.params.getParameter ("g_f1c")->getCurrentValueAsText().toRawUTF8());
        p.command ("undo", {});
    }

    // ---------- Akkorde ----------
    {
        p.command ("h.set", args ({ { "k", "progression" }, { "v", 1 } }));
        p.command ("h.set", args ({ { "k", "scale" }, { "v", 0 } }));
        std::printf ("   Akkorde: %s\n", chordNames (p).toRawUTF8());
        const auto before = chordNames (p);
        p.command ("h.gene", args ({ { "i", 12 }, { "v", 0.9 } }));
        CHECK (chordNames (p) == before, "Dynamik würfelt die Akkorde nicht neu");
        const auto list = p.command ("h.choices", args ({ { "s", 0 }, { "bar", 2 }, { "pos", 0 } }));
        CHECK (list.size() > 10, "Auswahl spielbarer Akkorde");
        const auto pick = list[4];
        p.command ("h.fix", args ({ { "bar", 2 }, { "pos", 0 }, { "d", pick["d"] }, { "t", pick["t"] } }));
        const auto want = pick["n"].toString() + "*";
        CHECK (juce::StringArray::fromTokens (chordNames (p), " ", "")[2] == want, "gewählter Akkord steht im Takt");
        p.command ("h.set", args ({ { "k", "progression" }, { "v", 0 } }));
        const auto a = chordNames (p);
        p.command ("h.variation", {});
        const auto b = chordNames (p);
        CHECK (a != b && juce::StringArray::fromTokens (b, " ", "")[2] == want, "neue Variation behält den festen Akkord");
        p.command ("h.undo", {});
        CHECK (chordNames (p) == a, "Undo");
        p.command ("h.redo", {});
        CHECK (chordNames (p) == b, "Redo");
        p.command ("h.reroll", args ({ { "s", 0 }, { "bar", 1 }, { "pos", 0 } }));
        const auto c = juce::StringArray::fromTokens (chordNames (p), " ", "");
        CHECK (c[1].endsWith ("*") && c[1] != juce::StringArray::fromTokens (b, " ", "")[1] + "*", "einzelner Akkord neu gewürfelt");
        p.command ("h.unlockAll", {});
        CHECK (! chordNames (p).contains ("*"), "alle Akkorde gelöst");
        const auto file = p.command ("h.midi", args ({ { "s", 1 } })).toString();
        juce::MidiFile mf; juce::FileInputStream in ((juce::File (file)));
        CHECK (in.openedOk() && mf.readFrom (in) && mf.getNumTracks() == 3 && mf.getTrack (0)->getNumEvents() > 4, "MIDI-Export mit 3 Spuren");
        juce::File (file).deleteFile();
    }

    // ---------- Dialog hinter „Neue Variation“: Wechsel im Takt, Quantisieren, Vorlagen ----------
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("keimling-vorlagen", {});
        recipe::setFolder (dir);
        auto count = [&] { return p.command ("h.chords", args ({ { "s", 0 } }))["chords"].size(); };
        const auto state = juce::JSON::toString (p.harmonyVar()["genes"]);
        const auto plain = chordNames (p);
        p.command ("h.turns", args ({ { "v", 8 } }));
        const auto eighths = chordNames (p);
        CHECK (count() > 8 && (int) p.harmonyVar()["turns"] == 8 && eighths != plain, "Akkordwechsel auf Achteln");
        p.command ("h.turns", args ({ { "amount", 1.0 } }));
        const int many = count();
        p.command ("h.turns", args ({ { "amount", 0.0 } }));
        CHECK (many > count(), "Wie oft: mehr oder weniger Wechsel");
        p.command ("h.undo", {}); p.command ("h.undo", {});
        CHECK (chordNames (p) == plain, "Jede Auswahl lässt sich zurücknehmen");

        // Ein Wechsel mitten im Takt lässt sich wählen und festhalten
        p.command ("h.turns", args ({ { "v", 16 }, { "amount", 1.0 } }));
        const auto all = p.command ("h.chords", args ({ { "s", 0 } }))["chords"];
        for (const auto& c : *all.getArray())
            if ((int) c[4] % 4 == 3)
            {
                const auto place = args ({ { "s", 0 }, { "bar", c[3] }, { "pos", c[4] } });
                CHECK (p.command ("h.choices", place).size() > 10, "Auswahl für einen Akkord auf einem Sechzehntel");
                p.command ("h.lock", place);
                p.command ("h.variation", {});
                bool kept = false;
                const auto after = p.command ("h.chords", args ({ { "s", 0 } }))["chords"];
                for (const auto& x : *after.getArray())
                    kept = kept || (x[3] == c[3] && x[4] == c[4] && x[2] == c[2] && (int) x[5] == 1);
                CHECK (kept, "Festgehaltener Akkord im Takt bleibt");
                break;
            }
        p.command ("h.unlockAll", {});

        const auto grids = p.command ("h.info", {})["quantize"];
        CHECK (grids.size() == 25 && grids[8].toString() == "1/128", "Quantisieren bis 1/128");
        auto starts = [&] { std::vector<int> s; const auto n = p.command ("h.notes", args ({ { "s", 2 }, { "from", 0 }, { "to", 32 } })); for (int i = 2; i < n.size(); i += 5) s.push_back ((int) n[i]); return s; };
        p.command ("h.turns", args ({ { "v", 0 } }));
        for (int k = 0; k < 3; ++k) p.command ("h.stageSet", args ({ { "s", k }, { "k", "swing" }, { "v", 0 } }));
        p.command ("h.quantize", args ({ { "i", 3 } }));   // 1/4
        bool on = true;
        for (int s : starts()) on = on && s % 96 == 0;
        CHECK (on && ! starts().empty(), "1/4 legt alle Noten auf die Schläge");
        p.command ("h.quantize", args ({ { "i", 0 } }));

        // Vorlagen: jede klingt und hält alle Regeln ein
        const auto rec = p.command ("h.recipes", {})["factory"];
        bool good = rec.size() >= 30;
        juce::StringArray groups;
        for (int i = 0; i < rec.size(); ++i)
        {
            groups.addIfNotAlreadyThere (rec[i]["group"].toString());
            const auto before = chordNames (p);
            const auto key = p.harmonyVar()["key"];
            const auto h = p.command ("h.recipe", args ({ { "i", i } }));
            const auto& f = recipe::factory()[(size_t) i];
            if (chordNames (p) == before || h["key"] != key || (int) h["turns"] != f.turns || keimling::progressions()[(size_t) (int) h["prog"]].id != std::string (f.progression)
                || (*f.quantize != 0) != ((int) h["quantize"] > 0)) { good = false; std::printf ("   Vorlage %s\n", f.name); }
        }
        CHECK (good && groups.contains ("EDM") && groups.contains ("Elektronisch") && groups.contains ("Trance"), "Werks-Vorlagen");

        // Eigene: speichern, etwas anderes spielen, laden, löschen
        const auto mine = chordNames (p);
        const auto saved = p.command ("h.recipeSave", args ({ { "name", juce::String::fromUTF8 ("Süße Wechsel") } }));
        const auto id = saved["saved"].toString();
        CHECK (id.isNotEmpty() && saved["own"].size() == 1 && saved["own"][0]["name"].toString() == juce::String::fromUTF8 ("Süße Wechsel"), "Eigene Vorlage gespeichert");
        p.command ("h.recipe", args ({ { "i", 0 } }));
        const auto layer = p.harmonyVar()["layers"];
        CHECK (chordNames (p) != mine, "andere Vorlage klingt anders");
        p.command ("h.recipe", args ({ { "id", id } }));
        CHECK (chordNames (p) == mine && juce::JSON::toString (p.harmonyVar()["layers"]) == juce::JSON::toString (layer), "Eigene Vorlage bringt ihre Akkorde zurück, die Klänge bleiben");
        const auto copy = dir.getParentDirectory().getChildFile ("keimling-vorlage-kopie.json");
        recipe::fileOf (id).copyFileTo (copy);
        CHECK (p.command ("h.recipeSave", args ({ { "name", juce::String::fromUTF8 ("Süße Wechsel") } }))["own"].size() == 1, "Gleicher Name ersetzt");
        CHECK (p.command ("h.recipeDelete", args ({ { "id", id } }))["own"].size() == 0 && ! (bool) p.command ("h.recipe", args ({ { "id", id } })), "Gelöscht");
        CHECK (! (bool) p.command ("h.recipe", args ({ { "id", "../../x" } })), "Falsche Kennung");
        p.command ("h.recipe", args ({ { "i", 1 } }));
        CHECK ((bool) p.command ("h.recipeOpen", args ({ { "path", copy.getFullPathName() } })) && chordNames (p) == mine && p.command ("h.recipes", {})["own"].size() == 1, "Vorlage aus einer Datei");
        copy.replaceWithText ("{\"format\":\"etwas\"}");
        CHECK (! (bool) p.command ("h.recipeOpen", args ({ { "path", copy.getFullPathName() } })) && chordNames (p) == mine, "Fremde Datei wird abgelehnt");
        copy.deleteFile();
        dir.deleteRecursively();
        recipe::setFolder ({});
        // zurück zum Anfang
        while (juce::JSON::toString (p.harmonyVar()["genes"]) != state || (int) p.harmonyVar()["turns"] != 0) if ((int) p.command ("h.undo", {})["undo"] == 0) break;
    }

    // ---------- Phasen folgen der Songposition ----------
    {
        // Grundwerte: Keimen 8, Wachsen 16, Wuchern 8, Blühen 16, Welken 8 Takte
        head.playing = true;
        const std::pair<int, int> at[] = { { 0, 0 }, { 7, 0 }, { 8, 1 }, { 23, 1 }, { 24, 3 }, { 31, 3 }, { 32, 2 }, { 47, 2 }, { 48, 4 }, { 55, 4 }, { 56, 0 }, { 64, 1 } };
        bool ok = true;
        for (auto [bar, stage] : at)
        {
            head.beat = bar * 4.0 + 1;
            render (p, head, 0.1);
            if ((int) p.positionVar()["s"] != stage) { ok = false; std::printf ("   Takt %d: Phase %d\n", bar, (int) p.positionVar()["s"]); }
        }
        CHECK (ok, "jede Songposition hat ihre feste Phase");
        host (p, "phase", 0.6f); p.syncNow(); head.beat = 0; render (p, head, 0.1);
        CHECK ((int) p.positionVar()["s"] == 2 && ! (bool) p.harmonyVar()["autoAdvance"], "Phase automatisierbar");
        host (p, "phase", 0.0f); p.syncNow();
        CHECK ((bool) p.harmonyVar()["autoAdvance"], "zurück auf automatisch");

        // Blockgröße ändert nichts am Gespielten
        p.command ("h.stageSet", args ({ { "s", 0 }, { "k", "mutationRate" }, { "v", 0 } }));
        p.command ("h.stageSet", args ({ { "s", 1 }, { "k", "mutationRate" }, { "v", 0 } }));
        p.command ("h.stageSet", args ({ { "s", 2 }, { "k", "mutationRate" }, { "v", 0 } }));
        p.command ("h.gene", args ({ { "i", 9 }, { "v", 1 } }));       // genug Noten, egal welche Variation
        for (int k = 0; k < 2; ++k) p.command ("h.stageSet", args ({ { "s", k }, { "k", "density" }, { "v", 1 } }));
        std::vector<int> played[2];
        for (int k = 0; k < 2; ++k)
        {
            head.playing = false; render (p, head, 1); head.playing = true; head.beat = 6 * 4.0;
            for (auto& m : render (p, head, 16, {}, k ? 1024 : 64).midi) if (m.isNoteOn()) played[k].push_back (m.getNoteNumber() * 1000 + m.getChannel());
        }
        for (size_t i = 0; i < std::min (played[0].size(), played[1].size()); ++i)
            if (played[0][i] != played[1][i]) { std::printf ("   Unterschied bei Note %d von %d: %d / %d\n", (int) i, (int) played[0].size(), played[0][i], played[1][i]); break; }
        // am Ende darf ein Block Unterschied sein
        const size_t n = std::min (played[0].size(), played[1].size());
        CHECK (n > 20 && std::equal (played[0].begin(), played[0].begin() + (long) n - 8, played[1].begin()), "Phasenwechsel unabhängig von der Blockgröße");
        head.playing = false;
        render (p, head, 1);
    }

    // ---------- Slots mit eigenem Klang ----------
    {
        p.command ("h.slot", args ({ { "i", 0 } }));
        p.command ("preset", args ({ { "name", "Supersaw" } }));
        const auto genesA = juce::JSON::toString (p.stateVar()["genes"]);
        host (p, "slot", 1.0f / 7); p.syncNow();
        p.command ("preset", args ({ { "name", "Marimba" } }));
        const auto genesB = juce::JSON::toString (p.stateVar()["genes"]);
        host (p, "slot", 0.0f); p.syncNow();
        CHECK (juce::JSON::toString (p.stateVar()["genes"]) == genesA && genesA != genesB, "Slot 1 behält seinen Klang");
        host (p, "slot", 1.0f / 7); p.syncNow();
        CHECK (juce::JSON::toString (p.stateVar()["genes"]) == genesB && p.stateVar()["name"].toString() == "Marimba", "Slot 2 behält seinen Klang");
        host (p, "slot", 0.0f); p.syncNow();
    }

    // ---------- Transponieren, während Noten klingen ----------
    {
        head.playing = true; head.beat = 0;
        auto r = render (p, head, 6.3);
        host (p, "transpose", 1.0f);
        auto r2 = render (p, head, 8);
        head.playing = false;
        auto r3 = render (p, head, 0.5);
        std::map<int, int> open;
        for (auto* q : { &r, &r2, &r3 }) for (auto& m : q->midi) { const int key = m.getChannel() * 128 + m.getNoteNumber(); if (m.isNoteOn()) open[key] = 1; else if (m.isNoteOff()) open[key] = 0; }
        int hanging = 0; for (auto& o : open) hanging += o.second;
        CHECK (hanging == 0, "keine hängenden Noten beim Transponieren");
        host (p, "transpose", 0.5f);
        CHECK ((int) value (p, "transpose") == 0, "Transponieren zurück");
    }

    // ---------- Tasten-Akkorde ----------
    {
        render (p, head, 40);
        host (p, "keys", 1.0f);
        p.command ("h.set", args ({ { "k", "key" }, { "v", 0 } })); p.command ("h.set", args ({ { "k", "scale" }, { "v", 0 } }));
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
        auto r = render (p, head, 1, m);
        std::printf ("   Taste C4:"); for (auto& x : r.midi) if (x.isNoteOn()) std::printf (" %s", juce::MidiMessage::getMidiNoteName (x.getNoteNumber(), true, true, 4).toRawUTF8()); std::printf ("\n");
        CHECK (balance (r) >= 3 && r.rms > 0.005, "eine Taste spielt einen Akkord");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
        CHECK (balance (render (p, head, 1, off)) == -balance (r), "Loslassen beendet den ganzen Akkord");
        host (p, "keys", 0.0f);
    }

    // ---------- Makros ----------
    {
        p.command ("preset", args ({ { "name", "Orgel" } }));
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, 48, 0.8f), 0);
        render (p, head, 1, m);
        const auto open = render (p, head, 2);
        host (p, "macro1", 0.0f);
        render (p, head, 1);
        const auto closed = render (p, head, 2);
        std::printf ("   Makro Helligkeit: RMS %.4f -> %.4f, Sprung %.4f -> %.4f\n", open.rms, closed.rms, open.step, closed.step);
        CHECK (closed.rms < open.rms && closed.step < open.step * 0.5, "Makro wirkt in der klingenden Note");
        const float before = value (p, "g_f1c");
        CHECK (std::abs ((double) p.stateVar()["genes"][(int) km::F1C] - before) < 1e-4, "Makro verändert das Gen selbst nicht");
        host (p, "macro1", 0.5f);
        p.command ("h.macro", args ({ { "m", 7 }, { "clear", true }, { "name", "Mein Knopf" }, { "gene", (int) km::O2L }, { "depth", 0.5 } }));
        CHECK (p.harmonyVar()["macros"][7]["name"].toString() == "Mein Knopf", "Makro neu belegt");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 48), 0); render (p, head, 1, off);
    }

    // ---------- Werks-Keimlinge ----------
    {
        int bad = 0;
        const int first = argc > 2 ? juce::String (argv[2]).getIntValue() : 0, last = argc > 3 ? juce::String (argv[3]).getIntValue() : (int) km::factorySeeds().size();
        for (int i = first; i < last; ++i)
        {
            if (! p.command ("h.factory", args ({ { "i", i } })).isObject()) { ++bad; continue; }
            double bloom = 0.0;     // where the song blooms
            for (const auto st : { keimling::Stage::Keimen, keimling::Stage::Wachsen, keimling::Stage::Wuchern }) bloom += 4.0 * p.harmonySeed().stage (st).lengthBars;
            float lv[3]; const char* ids[3] = { "lvlBass", "lvlPad", "lvlArp" };
            for (int k = 0; k < 3; ++k) lv[k] = value (p, ids[k]);
            double part[3];
            head.playing = true;
            for (const char* id : { "muteHarm", "muteMel", "muteArp2", "muteKick" }) host (p, id, 1.0f);
            for (int k = 0; k < 3; ++k)     // jede Ebene allein, 8 Takte in Phase Blühen
            {
                for (int j = 0; j < 3; ++j) host (p, ids[j], j == k ? lv[j] : 0.0f);
                head.beat = bloom; part[k] = render (p, head, 32, {}, 512).rms;
                head.playing = false; render (p, head, 8, {}, 512); head.playing = true;
            }
            for (int j = 0; j < 3; ++j) host (p, ids[j], lv[j]);
            for (const char* id : { "muteHarm", "muteMel", "muteArp2", "muteKick" }) host (p, id, 0.0f);
            head.beat = bloom;
            const auto r = render (p, head, 32, {}, 512);
            head.playing = false; render (p, head, 8, {}, 512);
            std::printf ("   %-18s RMS %.3f Spitze %.2f  Bass %.3f Pad %.3f Arp %.3f  %s\n", km::factorySeeds()[(size_t) i].name, r.rms, r.peak, part[0], part[1], part[2], chordNames (p, 2).substring (0, 50).toRawUTF8());
            const auto top = std::max ({ part[0], part[1], part[2] });
            if (! r.finite || r.rms < 0.02 || r.rms > 0.3 || r.peak > 1.0f || top > 0.22) { ++bad; std::printf ("   zu laut oder zu leise\n"); }
            if (p.harmonyVar()["layers"][0].toString().isEmpty()) ++bad;
            // Every phase plays, the bloom has everybody, and the first phase opens with something tonal.
            const auto s = p.harmonySeed();
            const auto of = [&] (keimling::Stage st) { return keimling::elementsOf (s, st); };
            bool song = of (keimling::Stage::Bluehen) == keimling::elementsOf (s) && (of (keimling::Stage::Keimen) & 63) != 0;
            for (const auto& st : s.stages) song = song && st.on && st.density > 0.0f;
            for (int st = 0; st < keimling::kNumStages; ++st)
            {
                const auto a = keimling::buildSnapshot (s, keimling::Stage (st));
                song = song && ! a.notes.empty() && std::any_of (a.notes.begin(), a.notes.end(), [] (const auto& n) { return n.startBeat < 0.01; });
            }
            if (! song) { ++bad; std::printf ("   kein ganzer Song: %s\n", s.name.c_str()); }
        }
        CHECK (bad == 0, "alle Werks-Keimlinge klingen ohne Clipping");
        p.command ("h.undo", {});
        CHECK (p.harmonyVar()["name"].toString() == juce::String::fromUTF8 (km::factorySeeds()[km::factorySeeds().size() - 2].name), "Undo holt den vorigen Keimling zurück");
    }

    // ---------- Alles passt zusammen: Raster, Akkorde, geprüfte Instrumente ----------
    {
        // Every bar of every phase of every seed, as measured, not as intended.
        int late = 0, foreign = 0, rub = 0, wrongSound = 0, wet = 0;
        for (const auto& f : km::factorySeeds())
        {
            const auto s = km::makeFactorySeed (f);
            for (int st = 0; st < keimling::kNumStages; ++st)
            {
                const auto a = keimling::buildSnapshot (s, keimling::Stage (st));
                const double per = a.arrangement.beatsPerBar;
                for (int bar = 0; bar < a.arrangement.bars; ++bar)
                {
                    const auto r = keimling::accord::measure (a.notes, a.arrangement, bar * per, (bar + 1) * per);
                    late += r.late > 0; foreign += r.foreign > 1e-9; rub += r.rub > 0;
                }
            }
            using R = km::Role;
            const std::vector<km::Role> allowed[] = { { R::Bass }, { R::Pad, R::Keys }, { R::Pluck, R::Keys }, { R::Harmony, R::Keys, R::Pluck }, { R::Lead, R::Pluck, R::Keys } };
            for (size_t k = 0; k < f.sounds.size(); ++k)
            {
                const std::string name (f.sounds[k]);
                bool known = name.empty();
                for (const auto role : allowed[k]) for (const auto* w : km::workingSounds (role)) known = known || name == w;
                if (! known) { ++wrongSound; std::printf ("   %s: %s ist nicht geprüft\n", f.name, f.sounds[k]); }
            }
            wet += s.kick.room > 0 || s.kick.keyed;
        }
        std::printf ("   %d Keimlinge: %d Takte neben dem Raster, %d mit fremden Tönen, %d mit Reibung\n", (int) km::factorySeeds().size(), late, foreign, rub);
        CHECK (late == 0, "Jeder Ton aller Keimlinge liegt auf dem Raster des Schlagzeugs");
        CHECK (foreign == 0 && rub == 0, "Jeder tragende Ton gehört zum Akkord, nichts reibt sich");
        CHECK (wrongSound == 0 && wet == 0, "Nur geprüfte Instrumente, Schlagzeug unbearbeitet");

        // Each instrument: at pitch over its whole range, and there when the drum is.
        int out = 0;
        const int notes[3][3] = { { 31, 40, 50 }, { 52, 62, 74 }, { 60, 74, 88 } };
        for (const auto role : { km::Role::Bass, km::Role::Pad, km::Role::Keys, km::Role::Harmony, km::Role::Pluck, km::Role::Lead })
            for (const auto* name : km::workingSounds (role))
            for (const int layer : { 0, 1, 2 })
            {
                if (! (role == km::Role::Bass ? layer == 0 : role == km::Role::Pad ? layer == 1 : role == km::Role::Keys ? layer > 0 : layer == 2)) continue;
                const auto* found = km::balancedSound (name, layer);
                if (found == nullptr) { ++out; std::printf ("   %s fehlt\n", name); continue; }
                auto g = *found;
                km::fitLane (g, layer, 124, true);
                for (const int note : notes[layer])
                {
                    const float tune = km::listen (g, note, 1.0f).tune;
                    auto y = std::make_unique<km::Synth>();
                    y->prepare (48000); y->setPatch (g); y->provide(); y->noteOn (note, 0.75f);
                    std::vector<float> L (24000), R (24000);
                    y->render (L.data(), R.data(), 24000);
                    std::vector<double> e;
                    for (size_t i = 0; i + 240 <= L.size(); i += 240) { double q = 0; for (size_t j = i; j < i + 240; ++j) q += L[j] * L[j] + R[j] * R[j]; e.push_back (std::sqrt (q / 480)); }
                    const double top = *std::max_element (e.begin(), e.end());
                    const auto ms = 5 * (std::find_if (e.begin(), e.end(), [&] (double x) { return x >= top * 0.4; }) - e.begin());
                    if (tune < 0.94f || ms > (layer == 0 ? 25 : 80) || top < 1e-3) { ++out; std::printf ("   %s, Note %d: Stimmung %.2f, Einsatz %d ms\n", name, note, tune, (int) ms); }
                }
            }
        CHECK (out == 0, "Jedes geprüfte Instrument ist gestimmt und setzt sofort ein");
    }
    {   // Neue Variation, presets, dice and swing: whatever is pressed, it still agrees
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr;
        int off = 0, clash = 0, bars = 0;
        for (int i = 0; i < (int) recipe::factory().size() * 2; ++i)
        {
            if (i % 6 == 0) q.command ("h.factory", args ({ { "i", i * 5 % (int) km::factorySeeds().size() } }));
            q.command ("h.recipe", args ({ { "i", i % (int) recipe::factory().size() } }));
            q.command (i % 3 == 2 ? "h.randomGenes" : "h.variation", {});
            for (int v = 0; v < 3; ++v) if (i % 4 == v) q.command ("h.voice", args ({ { "i", v }, { "k", "on" }, { "v", true } }));
            if (i % 5 == 0) q.command ("h.sequence", args ({ { "i", i % 3 }, { "id", "grow" } }));
            const auto s = q.harmonySeed();
            for (int st = 0; st < keimling::kNumStages; ++st)
            {
                const auto a = keimling::buildSnapshot (s, keimling::Stage (st));
                const double per = a.arrangement.beatsPerBar;
                for (int bar = 0; bar < a.arrangement.bars; ++bar, ++bars)
                {
                    const auto r = keimling::accord::measure (a.notes, a.arrangement, bar * per, (bar + 1) * per);
                    if (r.foreign > 1e-9 || r.rub > 0) { if (clash++ < 5) std::printf ("   %s Phase %d Takt %d: fremd %.2f, Reibung %.2f\n", recipe::factory()[(size_t) i % recipe::factory().size()].name, st, bar + 1, r.foreign, r.rub); }
                }
                if (s.kick.on) for (const auto& n : a.notes)
                {
                    const double x = std::floor (n.startBeat * 2.0 + 1e-6) / 2.0;     // the drums' own steps, swing included
                    double best = 1;
                    for (const double b : { x, x + 0.25, x + 0.5 }) best = std::min (best, std::abs (b + keimling::seq_detail::swingShift (b, s.stages[(size_t) st].swing) - n.startBeat));
                    if (x > 0) best = std::min (best, std::abs (x - 0.25 + keimling::seq_detail::swingShift (x - 0.25, s.stages[(size_t) st].swing) - n.startBeat));
                    if (best > 0.02 && off++ < 5) std::printf ("   %s Phase %d: Spur %d bei %.3f neben dem Schlagzeug\n", recipe::factory()[(size_t) i % recipe::factory().size()].name, st, (int) n.part, n.startBeat);
                }
            }
        }
        std::printf ("   Vorlagen und Variationen: %d Takte, %d unstimmig, %d Töne neben dem Schlagzeug\n", bars, clash, off);
        CHECK (clash == 0 && off == 0, "Auch nach Vorlage, Variation und Würfeln passt jeder Takt");
    }
    {   // Drums stay raw: same samples with all effects open; and every lane sounds together with the kick
        auto takeLane = [&] (const char* solo, float reverb, int block)
        {
            const auto q = std::make_unique<KeimlingProcessor>();
            Head h; q->setPlayHead (&h); q->prepareToPlay (48000, block);
            q->command ("h.factory", args ({ { "i", 2 } }));
            host (*q, "reverb", reverb); host (*q, "reverbSize", reverb);
            for (const char* id : { "soloBass", "soloPad", "soloArp", "soloHarm", "soloMel", "soloArp2", "soloKick" }) host (*q, id, juce::String (id) == solo ? 1.0f : 0.0f);
            q->syncNow();
            juce::AudioBuffer<float> b (2, block);
            juce::MidiBuffer m;
            for (int i = 0; i < 40; ++i) { m.clear(); q->processBlock (b, m); q->syncNow(); }
            h.beat = 16.0; h.playing = true;     // second phase or later: everybody may play
            for (const auto st : { keimling::Stage::Keimen, keimling::Stage::Wachsen, keimling::Stage::Wuchern }) h.beat += 4.0 * q->harmonySeed().stage (st).lengthBars;
            h.beat -= 16.0;
            std::vector<float> x;
            while (x.size() < 48000 * 4) { m.clear(); q->processBlock (b, m); for (int i = 0; i < block; ++i) x.push_back (b.getSample (0, i)); h.beat += block * h.bpm / 60.0 / 48000.0; }
            x.resize (48000 * 4);
            q->setPlayHead (nullptr);
            return x;
        };
        const auto dry = takeLane ("soloKick", 0.0f, 256), open = takeLane ("soloKick", 1.0f, 256);
        float diff = 0, loud = 0;
        for (size_t i = 0; i < dry.size(); ++i) { diff = std::max (diff, std::abs (dry[i] - open[i])); loud = std::max (loud, std::abs (dry[i])); }
        CHECK (loud > 0.2f && diff < 1e-6f, "Schlagzeug bleibt trocken, auch mit offenem Hall");
        auto starts = [] (const std::vector<float>& x) { float top = 0; for (size_t i = 0; i < 24000; ++i) top = std::max (top, std::abs (x[i])); size_t i = 0; while (i < 24000 && std::abs (x[i]) < top * 0.05f) ++i; return top > 1e-3f ? (int) i : -1; };
        const int kick = starts (dry);
        int apart = 0, heard = 0;
        for (const char* id : { "soloBass", "soloPad", "soloArp", "soloHarm", "soloMel" })
        {
            const int at = starts (takeLane (id, 0.0f, 256)), other = starts (takeLane (id, 0.0f, 441));
            std::printf ("   %s: %d Samples nach der Eins (Kick %d)\n", id, at, kick);
            if (at < 0) continue;
            ++heard;
            apart = std::max ({ apart, std::abs (at - kick), std::abs (at - other) });
        }
        CHECK (heard >= 3 && apart < 480, "Alle Spuren klingen innerhalb von 10 ms mit dem Kick");
    }

    // ---------- Zustand ----------
    {
        p.command ("h.lockAll", args ({ { "s", 1 } }));
        host (p, "macro3", 0.8f); host (p, "g_f1r", 0.77f); host (p, "h12", 0.21f);   // noch nicht vom Timer übernommen
        juce::MemoryBlock mb; p.getStateInformation (mb);
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr; q.prepareToPlay (48000, 256);
        q.setStateInformation (mb.getData(), (int) mb.getSize());
        for (int i = 0; i < 3; ++i) { p.syncNow(); q.syncNow(); }
        int diff = 0;
        for (int i = 0; i < p.getParameters().size(); ++i)
            if (std::abs (p.getParameters()[i]->getValue() - q.getParameters()[i]->getValue()) > 1e-4f) { ++diff; std::printf ("   anders: %s\n", p.getParameters()[i]->getName (40).toRawUTF8()); }
        CHECK (diff == 0, "alle Parameter wiederhergestellt");
        CHECK (chordNames (p, 1) == chordNames (q, 1), "Akkorde und feste Akkorde wiederhergestellt");
        CHECK (q.harmonyVar()["macros"][7]["name"].toString() == "Mein Knopf", "Makro-Belegung wiederhergestellt");
        CHECK (q.stateVar()["name"] == p.stateVar()["name"], "Klang wiederhergestellt");
    }

    // ---------- Auf einer Spur des Arrangements ----------
    {
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr; const auto otherPtr = std::make_unique<KeimlingProcessor>(); auto& other = *otherPtr; Head h;
        q.setPlayHead (&h); q.prepareToPlay (48000, 256);
        for (auto* x : { &q, &other }) { x->command ("h.factory", args ({ { "i", 6 } })); x->syncNow(); }
        for (int i = 0; i < 5; ++i) q.command ("h.stageSet", args ({ { "s", i }, { "k", "mutationRate" }, { "v", 0 } }));   // sonst ändert der Zufall mitten im Vergleich ein Gen
        const auto otherBefore = other.trackNotes (other.naturalBeats());

        // trackNotes = das, was die eigene Schleife spielt
        const double len = q.naturalBeats();
        const auto notes = q.trackNotes (len);
        h.playing = true; h.beat = 0;
        int ons = 0; std::map<int, int> want, got;
        for (const auto& m : render (q, h, len).midi) if (m.isNoteOn()) { ++ons; ++got[(m.getChannel() - 1) * 1000 + m.getNoteNumber()]; }
        for (const auto& t : notes) ++want[t.part * 1000 + t.pitch];
        // The last block may reach into the next round and play its first notes.
        const int again = (int) std::count_if (notes.begin(), notes.end(), [] (const auto& n) { return n.start < 0.02; });
        CHECK (len > 0 && ons > 50 && ons >= (int) notes.size() && ons <= (int) notes.size() + again, "trackNotes liefert die Noten der eigenen Schleife");
        int off = 0; for (auto& [k, n] : want) off += std::abs (n - got[k]);
        CHECK (off <= again, "trackNotes: gleiche Tonhöhen je Ebene");
        const auto part2 = q.trackNotes (8, 8);
        CHECK (! part2.empty() && part2.front().start < 8 && part2.back().start < 8, "trackNotes ab einer Stelle im Song");
        h.playing = false; render (q, h, 16);

        // Spurmodus: ohne Noten Stille, sonst nur die Noten der Spur
        q.setTrackMode (true);
        h.playing = true; h.beat = 0;
        auto r = render (q, h, 32);
        CHECK (r.midi.empty() && r.peak < 1e-4f, "Spurmodus: eigene Schleife schweigt");
        for (int ch = 1; ch <= 4; ++ch)
        {
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (ch, 60, 0.8f), 0);
            r = render (q, h, 1, on);
            const bool fwd = r.midi.size() == 1 && r.midi[0].isNoteOn() && r.midi[0].getChannel() == ch && r.midi[0].getNoteNumber() == 60;
            juce::MidiBuffer end; end.addEvent (juce::MidiMessage::noteOff (ch, 60), 0);
            const auto e = render (q, h, 32, end);
            if (! fwd || r.rms <= 1e-4 || e.midi.size() != 1) std::printf ("   Kanal %d: RMS %g, %d Ereignisse, danach %d\n", ch, r.rms, (int) r.midi.size(), (int) e.midi.size());
            CHECK (fwd && r.rms > 1e-4 && e.midi.size() == 1 && e.midi[0].isNoteOff(), "Spurmodus: Note klingt, endet und geht an den MIDI-Ausgang");
        }
        {
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (2, 60, 0.8f), 0);
            render (q, h, 1, on);
            q.setTrackMode (false); h.playing = false;
            const auto e = render (q, h, 1);
            CHECK (e.midi.size() == 1 && e.midi[0].isNoteOff(), "Ende des Spurmodus lässt keine Note hängen");
            q.setTrackMode (true);
        }
        host (q, "play", 1); r = render (q, h, 16);
        CHECK (! r.midi.empty(), "Vorhören, solange das Arrangement steht");
        h.playing = true; h.beat = 0; render (q, h, 1);
        CHECK (value (q, "play") < 0.5f, "Das Vorhören endet, wenn das Arrangement startet");
        h.playing = false; render (q, h, 1);

        // Neue Akkorde melden: einmal je Bewegung, nicht bei Klang oder Name
        int calls = 0; q.onChordsEdited = [&calls] { ++calls; };
        auto settle = [&q] { q.syncNow(); juce::Thread::sleep (180); q.syncNow(); };
        settle(); calls = 0;
        q.command ("h.variation", {}); q.syncNow();
        CHECK (calls == 0, "Meldung wartet, bis die Bewegung ruht");
        settle(); CHECK (calls == 1, "Neue Variation wird gemeldet");
        for (int i = 0; i < 5; ++i) q.command ("h.gene", args ({ { "i", 4 }, { "v", 0.05 * i } }));
        settle(); CHECK (calls == 2, "Eine Reglerbewegung ist eine Meldung");
        q.command ("h.set", args ({ { "k", "name" }, { "v", "Anders" } }));
        q.command ("h.layer", args ({ { "i", 1 }, { "name", "ast:3:0.8" } }));
        settle(); CHECK (calls == 2, "Name und Klang ändern keine Noten");
        q.command ("h.undo", {}); q.command ("h.undo", {}); q.command ("h.undo", {});
        settle(); CHECK (calls == 3, "Undo wird gemeldet");

        // Zweite Instanz bleibt unberührt
        const auto now = other.trackNotes (other.naturalBeats());
        bool same = now.size() == otherBefore.size();
        for (size_t i = 0; same && i < now.size(); ++i) same = now[i].pitch == otherBefore[i].pitch && now[i].start == otherBefore[i].start;
        CHECK (same, "Eine Instanz ändert die andere nicht");

        // Der Spurmodus steht nicht im gespeicherten Zustand
        juce::MemoryBlock mb; q.getStateInformation (mb);
        const auto cPtr = std::make_unique<KeimlingProcessor>(); auto& c = *cPtr; c.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (! c.trackMode(), "Spurmodus wird nicht gespeichert");
    }

    // ---------- Clip der Spur anzeigen ----------
    {
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr; q.prepareToPlay (48000, 256);
        q.command ("h.factory", args ({ { "i", 0 } }));
        q.command ("h.stageSet", args ({ { "s", 0 }, { "k", "lengthBars" }, { "v", 8 } }));
        const auto own = q.command ("h.chords", args ({ { "s", 0 } }))["chords"];
        auto notes = q.trackNotes (64);
        // Takt 2 von Hand: F-Dur statt des erzeugten Akkords
        notes.erase (std::remove_if (notes.begin(), notes.end(), [] (auto& t) { return t.start + t.length > 4 && t.start < 8; }), notes.end());
        for (int k : { 65, 69, 72 }) notes.push_back ({ -1, k, 4.0, 4.0, 90 });
        int calls = 0; q.onChordsEdited = [&calls] { ++calls; };
        q.showTrackNotes (notes, 64, { 1 }, 16);
        const auto c = q.command ("h.clipChords", {});
        auto at = [&c] (int i, int k) { return c["chords"][i][k]; };
        // Durchgangsakkorde teilen einen Takt: der Takt zählt, nicht die Stelle in der Liste
        auto bar = [&c] (int b) { for (int i = 0; i < c["chords"].size(); ++i) if (std::abs ((double) c["chords"][i][0] - b * 4.0) < 0.01) return i; return -1; };
        double beats = 0; for (int i = 0; i < c["chords"].size(); ++i) beats += (double) c["chords"][i][1];
        CHECK (std::abs (beats - 64) < 0.01 && (double) c["loopLen"] == 64 && (double) c["start"] == 16, "Clip: Akkorde über alle Phasen");
        CHECK (at (0, 2) == own[0][2] && (int) at (0, 6) == 0, "Clip: unberührter Takt zeigt den erzeugten Akkord");
        CHECK (at (1, 2).toString() == "F" && (int) at (1, 6) == 1, "Clip: geänderter Takt wird erkannt (F)");
        CHECK ((int) at (bar (8), 7) == 1 && (int) at (bar (8), 3) == 0, "Clip: Takt 9 gehört zur zweiten Phase");
        CHECK (q.command ("h.clipNotes", args ({ { "from", 4 }, { "to", 8 } })).size() == 15, "Clip: Noten eines Takts");
        q.syncNow(); juce::Thread::sleep (180); q.syncNow();
        CHECK (calls <= 1, "Anzeigen löst keine eigene Meldung aus");
        q.showTrackNotes (notes, 64, { 1 }, 16); const int before = calls;
        q.syncNow(); juce::Thread::sleep (180); q.syncNow();
        CHECK (calls == before, "Anzeigen allein meldet nichts");
        CHECK (! (bool) q.command ("h.send", {}), "ohne Spur kein Senden");
        int sent = 0; q.onSendToTrack = [&sent] { ++sent; };
        CHECK ((bool) q.command ("h.send", {}) && sent == 1 && (bool) q.harmonyVar()["send"], "In die Spur");
        q.showTrackNotes ({}, 0, {});
        CHECK ((int) q.harmonyVar()["clip"] == 0, "ohne Clip wieder die eigene Schleife");

        // Akkordnamen: jeder erzeugte Akkord wird aus seinen Noten wiedererkannt
        int right = 0, all = 0;
        for (int f = 0; f < 13; ++f)
        {
            q.command ("h.factory", args ({ { "i", f } }));
            auto t = q.trackNotes (32);
            std::vector<int> bars { 0, 1, 2, 3, 4, 5, 6, 7 };
            q.showTrackNotes (t, 32, {}); const auto x = q.command ("h.clipChords", {})["chords"];
            q.showTrackNotes (t, 32, bars); const auto y = q.command ("h.clipChords", {})["chords"];
            for (int i = 0; i < x.size(); ++i) { ++all; right += x[i][2].toString().substring (0, 2) == y[i][2].toString().substring (0, 2); }
        }
        std::printf ("   Grundton aus den Noten erkannt: %d von %d\n", right, all);
        CHECK (right > all * 0.6, "Akkorde werden aus Noten erkannt");
    }

    // ---------- Äste und Zufallsklänge sind hörbar ----------
    {
        std::vector<double> db;
        for (int k = 0; k < 24; ++k)
        {
            const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr; Head h; q.setPlayHead (&h); q.prepareToPlay (48000, 256); q.setTrackMode (true);
            if (k % 2) q.command ("random", {});
            else { q.command ("preset", args ({ { "name", "E-Piano" } })); q.command ("h.layer", args ({ { "i", 1 }, { "name", "ast:" + juce::String (1 + k / 2 % 7) + ":0.8" } })); }
            q.syncNow(); render (q, h, 0.1);
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (2, 62, 0.8f), 0);
            db.push_back (20 * std::log10 (render (q, h, 3, on).rms + 1e-9));
        }
        std::sort (db.begin(), db.end());
        std::printf ("   Lautheit: leisester %.0f dB, Mitte %.0f dB, lautester %.0f dB\n", db.front(), db[12], db.back());
        CHECK (db[4] > -45, "höchstens wenige Äste und Zufallsklänge sind sehr leise");
    }

    // ---------- Stumm und solo ----------
    for (const bool track : { false, true })
    {
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr; Head h; q.setPlayHead (&h); q.prepareToPlay (48000, 256);
        q.command ("h.factory", args ({ { "i", 6 } })); host (q, "reverb", 0);
        for (int i = 0; i < 3; ++i) q.command ("h.voice", args ({ { "i", i }, { "k", "on" }, { "v", false } }));     // only the three layers here
        q.command ("h.kick", args ({ { "k", "on" }, { "v", false } })); q.syncNow();
        host (q, "phase", 0.6f); q.syncNow();       // blooming, everybody plays
        q.setTrackMode (track);
        // Auf der Spur kommen die Noten von außen, sonst aus der eigenen Schleife.
        auto play = [&] (std::set<int>& chans)
        {
            h.playing = true; h.beat = 0; chans.clear();
            juce::MidiBuffer first;
            if (track) for (int c = 1; c <= 3; ++c) first.addEvent (juce::MidiMessage::noteOn (c, 48 + 7 * c, 0.8f), 0);
            const auto r = render (q, h, track ? 2 : 16, first);
            for (auto& m : r.midi) if (m.isNoteOn()) chans.insert (m.getChannel());
            juce::MidiBuffer end; for (int c = 1; c <= 3; ++c) end.addEvent (juce::MidiMessage::noteOff (c, 48 + 7 * c), 0);
            h.playing = false; render (q, h, 24, track ? end : juce::MidiBuffer());
            return r.rms;
        };
        std::set<int> ch;
        const double all = play (ch);
        CHECK (all > 0.005 && ch == (std::set<int> { 1, 2, 3 }), "ohne Solo klingen alle Ebenen");

        q.command ("h.param", args ({ { "id", "soloBass" }, { "v", 1 }, { "end", true } }));
        const double bass = play (ch);
        CHECK (bass > 1e-4 && ch == (std::set<int> { 1 }), "Solo Bass: nur der Bass");
        q.command ("h.param", args ({ { "id", "soloPad" }, { "v", 1 }, { "end", true } }));
        play (ch); CHECK (ch == (std::set<int> { 1, 2 }), "zwei Ebenen solo");
        q.command ("h.param", args ({ { "id", "muteBass" }, { "v", 1 }, { "end", true } }));
        play (ch); CHECK (ch == (std::set<int> { 2 }), "stumm gewinnt gegen solo");
        for (auto* id : { "soloBass", "soloPad" }) host (q, id, 0);
        host (q, "mutePad", 1); host (q, "muteArp", 1);
        render (q, h, 0.1);     // der Pegel gleitet über einen Block
        CHECK (play (ch) < 1e-5 && ch.empty(), "alles stumm: Stille");
        // Mitten in der Note stumm: der MIDI-Ausgang hält nichts fest
        for (auto* id : { "muteBass", "mutePad", "muteArp" }) host (q, id, 0);
        h.playing = true; h.beat = 0;
        juce::MidiBuffer on; if (track) on.addEvent (juce::MidiMessage::noteOn (2, 60, 0.8f), 0);
        std::map<int, int> held;
        auto count = [&held] (const Result& r) { for (auto& m : r.midi) if (m.isNoteOnOrOff() && m.getChannel() == 2) held[m.getNoteNumber()] += m.isNoteOn() ? 1 : -1; };
        count (render (q, h, 0.5, on)); host (q, "mutePad", 1); count (render (q, h, 0.5));
        int left = 0; for (auto& [n, c] : held) left += c;
        CHECK (left == 0, "stumm beendet gehaltene Noten am MIDI-Ausgang");
        juce::MemoryBlock mb; q.getStateInformation (mb);
        const auto cPtr = std::make_unique<KeimlingProcessor>(); auto& c = *cPtr; c.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (value (c, "mutePad") > 0.5f, "stumm wird gespeichert");
    }

    // ---------- Ebene auf einem Ast ----------
    {
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr; Head h; q.setPlayHead (&h); q.prepareToPlay (48000, 256); q.setTrackMode (true);
        auto hit = [&] (int ch)
        {
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (ch, 60, 0.8f), 0);
            const double v = render (q, h, 1, on).step;
            juce::MidiBuffer end; end.addEvent (juce::MidiMessage::noteOff (ch, 60), 0);
            render (q, h, 24, end); return v;
        };
        const double pad = hit (2), arp = hit (3);
        double moved = 0;
        for (int b = 1; b <= 7; ++b)
        {
            q.command ("h.layer", args ({ { "i", 1 }, { "name", "ast:" + juce::String (b) + ":0.9" } }));
            moved = std::max (moved, std::abs (hit (2) - pad) / pad);
        }
        CHECK (moved > 0.1, "Pad auf einem Ast klingt anders als der Samen");
        CHECK (std::abs (hit (3) - arp) < 0.05 * arp, "Die anderen Ebenen bleiben");
        const auto st = q.command ("h.scatter", {});
        CHECK (st["layers"][0].toString().startsWith ("ast:") && st["layers"][0] != st["layers"][1], "Ebenen verteilen: jede auf ihren Ast");
    }

    // ---------- Klänge aus der DNA ----------
    {
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr;
        std::array<std::vector<km::Heard>, 3> heard;
        int off = 0, quiet = 0, moved = 0, stuck = 0;
        const char* const dnas[] = { "E-Piano", "Acid-Bass", "Warmes Pad", "Arp-Pluck" };
        for (int k = 0; k < 8; ++k)
        {
            if (k % 2) q.command ("random", {}); else q.command ("preset", args ({ { "name", juce::String::fromUTF8 (dnas[k / 2]) } }));
            const auto st = q.command ("h.grow", {});
            for (int i = 0; i < 3; ++i)
            {
                const auto g = km::parseGrown (st["layers"][i].toString().toStdString());
                stuck += ! g.on;
                const auto dna = q.command ("state", {});
                km::Genome base = km::initGenome();
                for (size_t n = 0; n < base.size(); ++n) base[n] = (float) dna["genes"][(int) n];
                const auto h = km::listen (km::grownSound (g, base), km::layerNote (i), 0.7f);
                off += h.tune < 0.7f; quiet += h.level < -32.0f;
                heard[(size_t) i].push_back (h);
                auto other = base; other[km::F1C] = other[km::F1C] > 0.5f ? other[km::F1C] - 0.3f : other[km::F1C] + 0.3f; other[km::DR] = 1.0f - other[km::DR];
                moved += km::distance (h, km::listen (km::grownSound (g, other), km::layerNote (i), 0.7f)) > 0.08f;
            }
        }
        double apart = 0; int pairs = 0;
        for (auto& l : heard) for (size_t a = 0; a < l.size(); ++a) for (size_t b = 0; b < a; ++b) { apart += km::distance (l[a], l[b]); ++pairs; }
        std::printf ("   gewachsen: %d verstimmt, %d leise, %d von 24 folgen der DNA, Abstand %.2f\n", off, quiet, moved, apart / pairs);
        CHECK (stuck == 0 && off <= 1 && quiet <= 1, "Gewachsene Klänge sind in Stimmung und hörbar");
        CHECK (apart / pairs > 0.5, "Gewachsene Klänge unterscheiden sich deutlich");
        CHECK (moved >= 20, "Ein Gen der DNA bewegt alle Ebenen");
        // Zufallsklang: spielt die gespielte Note
        int wrong = 0;
        for (int k = 0; k < 30; ++k)
        {
            const auto s = q.command ("random", {});
            km::Genome g; for (size_t n = 0; n < g.size(); ++n) g[n] = (float) s["genes"][(int) n];
            wrong += km::listen (g, 62, 0.7f).tune < 0.6f;
        }
        std::printf ("   Zufallsklang: %d von 30 verstimmt\n", wrong);
        CHECK (wrong <= 3, "Zufallsklänge spielen die gespielte Note");
        // Gesperrte Gene bleiben, auch wenn sie den Klang verstimmen oder leise machen
        const int locked[] = { km::F1C, km::O1L, km::O2S, km::AA, km::NL };
        const float odd[] = { 0.05f, 0.1f, 0.9f, 0.9f, 0.9f };
        for (int k = 0; k < 5; ++k)
        {
            q.command ("setGene", args ({ { "i", locked[k] }, { "v", odd[k] } }));
            if (! (bool) q.command ("state", {})["locks"][locked[k]]) q.command ("lock", args ({ { "i", locked[k] } }));
        }
        bool kept = true;
        for (int n = 0; n < 10; ++n)
        {
            const auto s = q.command ("random", {});
            for (int k = 0; k < 5; ++k) kept = kept && std::abs ((float) s["genes"][locked[k]] - odd[k]) < 0.001f;
        }
        CHECK (kept, "Gesperrte Gene bleiben beim Zufallsklang stehen");
        CHECK (! km::parseGrown ("dna:zz").on && ! km::parseGrown ("").on && km::parseGrown ("dna:80").on, "Kaputte Klangtexte werden erkannt");
    }

    // ---------- Phasen, weitere Spuren, Kick, Node-Fenster ----------
    {
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr;
        Head h; q.setPlayHead (&h); q.setPlayConfigDetails (0, 2, 48000, 256); q.prepareToPlay (48000, 256);
        auto cmd = [&] (const char* n, std::initializer_list<std::pair<const char*, var>> a = {}) { return q.command (n, args (a)); };
        auto state = [&] { return q.harmonyVar(); };
        auto notes = [&] (int stage, int part, double from = 0, double to = 512)
        {
            std::vector<std::array<int, 3>> out;
            const auto v = cmd ("h.notes", { { "s", stage }, { "from", from }, { "to", to } });
            for (int i = 0; i < v.size(); i += 5) if ((int) v[i] == part) out.push_back ({ (int) v[i + 1], (int) v[i + 2], (int) v[i + 3] });
            return out;
        };
        // Takte und Phasenlänge sind zweierlei
        const auto lengths = juce::JSON::toString (state()["path"]);
        cmd ("h.set", { { "k", "loopBars" }, { "v", 24 } });
        CHECK ((int) state()["loopBars"] == 24 && juce::JSON::toString (state()["path"]) == lengths, "Mehr Takte ändern keine Phasenlänge");
        CHECK (! (bool) state()["ask"], "Mehr Takte sind kein Akkordwechsel");
        cmd ("h.set", { { "k", "loopBars" }, { "v", 8 } });
        // Spuren
        const auto pad = notes (2, 1), arp = notes (2, 2);
        for (int i = 0; i < 3; ++i) cmd ("h.voice", { { "i", i }, { "k", "on" }, { "v", true } });
        cmd ("h.kick", { { "k", "on" }, { "v", true } });
        CHECK (! notes (2, 11).empty() && ! notes (2, 12).empty() && ! notes (2, 13).empty(), "Harmonie, Melodie und zweites Arpeggio spielen");
        const auto drums = notes (2, 14);
        auto hits = [&] (int pitch) { std::vector<int> at; for (const auto& n : drums) if (n[0] == pitch) at.push_back (n[1]); return at; };
        CHECK (hits (keimling::kKickNote).size() == 32 && hits (keimling::kKickNote)[5] == 5 * 96, "Kick auf jedem Viertel");
        CHECK (hits (42).size() + hits (46).size() >= 32 && ! hits (70).empty(), "Hi-Hat und Shaker spielen mit");
        const auto claps = hits (39);
        CHECK (claps.size() >= 16 && std::count_if (claps.begin(), claps.end(), [] (int at) { return at % 192 == 96; }) == 16, "Clap auf zwei und vier");
        CHECK (notes (2, 1) == pad && notes (2, 2) == arp, "Neue Spuren lassen die anderen in Ruhe");
        const auto mel = notes (2, 12);
        cmd ("h.voice", { { "i", 1 }, { "k", "dice" } });
        CHECK (notes (2, 12) != mel && notes (2, 1) == pad, "Melodie einzeln würfeln");
        cmd ("h.kick", { { "k", "sample" }, { "v", "808-tief" } });
        cmd ("h.kick", { { "k", "sample" }, { "v", "gibtsnicht" } });
        CHECK (state()["kick"]["sample"].toString() == "808-tief", "Kick wählen, Unbekanntes wird nicht gespeichert");
        // Der Kick ist zu hören: allein, mit jedem Klang
        q.params.getParameter ("soloKick")->setValueNotifyingHost (1.0f);
        const auto info = cmd ("h.info");
        bool loud = info["kicks"].size() == 8;
        for (const auto& k : *info["kicks"].getArray())
        {
            cmd ("h.kick", { { "k", "sample" }, { "v", k["id"] } });
            h.beat = 32 * 4.0; h.playing = true;
            const auto r = render (q, h, 4);
            loud = loud && r.rms > 0.01 && r.peak < 1.0f && r.finite;
            if (r.rms <= 0.01) std::printf ("   %s: %.4f\n", k["id"].toString().toRawUTF8(), r.rms);
        }
        CHECK (loud, "Alle acht Kicks klingen");
        q.params.getParameter ("muteKick")->setValueNotifyingHost (1.0f);
        render (q, h, 8);
        const auto still = render (q, h, 4);
        CHECK (still.rms < 1e-3 && still.midi.empty(), "Kick stumm: kein Ton, kein MIDI");
        q.params.getParameter ("soloKick")->setValueNotifyingHost (0.0f);
        q.params.getParameter ("muteKick")->setValueNotifyingHost (0.0f);
        std::set<int> channels;
        for (const auto& m : render (q, h, 32).midi) if (m.isNoteOn()) channels.insert (m.getChannel());
        CHECK (channels.count (12) && channels.count (13) && channels.count (14) && channels.count (15), "Neue Spuren auf Kanal 12 bis 15");
        h.playing = false;
        CHECK (balance (render (q, h, 4)) <= 0, "Stopp beendet alle Töne");
        // Wer in einer Phase spielt
        cmd ("h.stageSet", { { "s", 2 }, { "k", "lanes" }, { "v", 127 & ~(1 << 6) & ~1 } });
        CHECK (notes (2, 14).empty() && notes (2, 0).empty() && ! notes (1, 14).empty(), "Spuren je Phase");
        cmd ("h.stageReset", { { "s", 2 } });
        CHECK (! notes (2, 14).empty(), "Phase auf Grundwerte");
        cmd ("h.stageSet", { { "s", 4 }, { "k", "on" }, { "v", true } });
        CHECK (state()["path"].size() == 5 && (int) state()["path"][2][0] == 3 && (int) state()["path"][4][0] == 4, "Fünf Phasen der Reihe nach");
        std::set<juce::String> orders;
        for (int i = 0; i < 6; ++i) orders.insert (juce::JSON::toString (cmd ("h.phaseOrder", { { "wild", true } })["path"]));
        CHECK (orders.size() > 2, "Phasen würfeln");
        cmd ("h.phaseOrder", { { "wild", false } });

        // Mehrere Akkorde auf einmal, die Frage danach
        cmd ("h.save");
        const auto was = chordNames (q);
        const auto uuid = state()["uuid"].toString();
        juce::Array<var> places;
        for (int b : { 0, 2, 5 }) places.add (juce::Array<var> { b, 0 });
        cmd ("h.fix", { { "s", 0 }, { "bar", 0 }, { "pos", 0 }, { "d", 4 }, { "t", 5 }, { "places", places } });
        int same = 0;
        const auto now = cmd ("h.chords", { { "s", 0 } });
        for (const auto& c : *now["chords"].getArray())
            if ((int) c[4] == 0 && ((int) c[3] == 0 || (int) c[3] == 2 || (int) c[3] == 5)) same += (int) c[5];
        CHECK (same == 3 && (bool) state()["ask"], "Drei Akkorde auf einmal, Keimling fragt nach");
        cmd ("h.later");
        CHECK (! (bool) state()["ask"], "Später");
        const auto copied = cmd ("h.saveCopy", { { "name", "Kopie" } });
        CHECK ((bool) copied["saved"] && copied["uuid"].toString() != uuid && ! (bool) copied["ask"], "Als Kopie sichern");
        cmd ("h.undo"); cmd ("h.undo");
        CHECK (chordNames (q) == was && state()["uuid"].toString() == uuid, "Rückgängig bis zum alten Keimling");

        // Ein Entwurf im Node-Fenster ändert nichts, bis er übernommen wird
        auto draft = [] (const char* json) { return juce::JSON::parse (juce::String (json)); };
        const auto steps = draft (R"([{"chords":[{"pos":0,"d":3,"t":0},{"pos":8,"d":4,"t":0}]},{"notes":{"4":[[72,0,1,100],[74,1.5,0.5,90]]}}])");
        const auto before = juce::JSON::toString (cmd ("h.chords", { { "s", 1 } })["chords"]);
        const auto win = cmd ("h.node", { { "s", 1 }, { "bar", 3 }, { "draft", steps } });
        int mine = 0;
        const auto flat = win["notes"][1];
        for (int i = 0; i < flat.size(); i += 5) mine += (int) flat[i] == 4 && ((int) flat[i + 1] == 72 || (int) flat[i + 1] == 74) && ((int) flat[i + 4] == 100 || (int) flat[i + 4] == 90);
        CHECK (win["chords"].size() == 3 && win["chords"][1].size() == 2 && mine == 2, "Node-Fenster zeigt den Entwurf");
        CHECK (juce::JSON::toString (cmd ("h.chords", { { "s", 1 } })["chords"]) == before, "Entwurf ändert noch nichts");
        CHECK (cmd ("h.ideas", { { "s", 1 }, { "bar", 3 } }).size() > 12, "Beispiele für den Takt");
        // Vorhören: drei Takte, einmal
        CHECK ((bool) cmd ("h.nodePlay", { { "s", 1 }, { "bar", 3 }, { "draft", steps } }), "Vorhören beginnt");
        const auto heard = render (q, h, 11.5);
        CHECK ((double) q.positionVar()["au"] > 11.0 && heard.rms > 0.003, "Vorhören spielt drei Takte");
        render (q, h, 2);
        const auto after = render (q, h, 13);
        int ons = 0; for (const auto& m : after.midi) ons += m.isNoteOn();
        CHECK ((double) q.positionVar()["au"] < 0 && ons == 0, "Vorhören endet von selbst und wiederholt nicht");
        cmd ("h.nodePlay", { { "s", 1 }, { "bar", 3 } }); render (q, h, 2); cmd ("h.nodeStop");
        CHECK (balance (render (q, h, 1)) <= 0 && (double) q.positionVar()["au"] < 0, "Vorhören anhalten");
        cmd ("h.nodeTake", { { "s", 1 }, { "bar", 3 }, { "draft", steps } });
        const auto taken = notes (1, 12, 12, 16);
        CHECK (taken.size() == 2 && taken[0][0] == 72 && taken[1][1] == int (13.5 * 96) && (bool) state()["ask"], "Entwurf übernehmen");
        // Die Handnoten gehen mit einem neuen Akkord mit und bleiben bei einer neuen Variation
        cmd ("h.fix", { { "s", 1 }, { "bar", 3 }, { "pos", 0 }, { "d", 0 }, { "t", 0 } });
        CHECK (notes (1, 12, 12, 16).size() == 2, "Handnoten bleiben beim Akkordwechsel");
        const auto hand = notes (1, 12, 12, 16);
        cmd ("h.variation");
        CHECK (notes (1, 12, 12, 16) == hand, "Neue Variation lässt Handnoten stehen");
        // Markierte Noten verschieben und löschen
        juce::Array<var> picks { var (juce::Array<var> { 4, hand[0][0], hand[0][1] / 96.0 }) };
        cmd ("h.notesEdit", { { "s", 1 }, { "picks", picks }, { "op", "semi" }, { "v", 12 } });
        CHECK (notes (1, 12, 12, 16)[0][0] == hand[0][0] + 12, "Note eine Oktave höher");
        CHECK (! (bool) cmd ("h.notesEdit", { { "s", 1 }, { "picks", picks }, { "op", "delete" } }), "Was nicht da ist, wird nicht geändert");
        const auto bass = notes (2, 0, 0, 4);
        juce::Array<var> low;
        for (const auto& n : bass) low.add (juce::Array<var> { 0, n[0], n[1] / 96.0 });
        cmd ("h.notesEdit", { { "s", 2 }, { "picks", low }, { "op", "delete" } });
        CHECK (! bass.empty() && notes (2, 0, 0, 4).empty(), "Bass eines Takts löschen");
        for (int i = 0; i < 4; ++i) cmd ("h.undo");
        CHECK (notes (1, 12, 12, 16) == taken, "Vier Schritte zurück");
        for (int i = 0; i < 4; ++i) cmd ("h.redo");
        CHECK (notes (2, 0, 0, 4).empty() && notes (1, 12, 12, 16)[0][0] == hand[0][0] + 12, "Vier Schritte vor");
        // Alles steht im Projekt
        juce::MemoryBlock mb; q.getStateInformation (mb);
        const auto twin = std::make_unique<KeimlingProcessor>();
        twin->setStateInformation (mb.getData(), (int) mb.getSize());
        const auto a = q.trackNotes (512), b = twin->trackNotes (512);
        CHECK (a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), [] (auto& x, auto& y) { return x.part == y.part && x.pitch == y.pitch && std::abs (x.start - y.start) < 1e-6 && x.velocity == y.velocity; }), "Spuren, Kick und Handnoten stehen im Projekt");
        // Bass, Pad und Arpeggio lassen sich herausnehmen und einzeln würfeln, die Notenlänge ist einstellbar
        {
            const auto padWas = notes (2, 1), melWas = notes (2, 12);
            cmd ("h.part", { { "i", 0 }, { "v", false } });
            CHECK (notes (2, 0).empty() && ! (bool) state()["parts"][0] && notes (2, 1) == padWas, "Bass-Spur entfernen");
            cmd ("h.part", { { "i", 0 }, { "v", true } });
            CHECK (! notes (2, 0).empty(), "Bass-Spur wieder dazu");
            const auto arpWas = notes (2, 2);
            cmd ("h.partDice", { { "i", 2 } });
            CHECK (notes (2, 2) != arpWas && notes (2, 1) == padWas, "Arpeggio einzeln würfeln");
            auto total = [] (const std::vector<std::array<int, 3>>& n) { int t = 0; for (auto& x : n) t += x[2]; return t; };
            cmd ("h.voice", { { "i", 1 }, { "k", "gate" }, { "v", 0.1 } });
            const int brief = total (notes (2, 12));
            cmd ("h.voice", { { "i", 1 }, { "k", "gate" }, { "v", 1.0 } });
            CHECK (brief < total (melWas) && total (notes (2, 12)) > total (melWas), "Notenlänge der Melodie");
            CHECK (! (bool) cmd ("h.adapt", { { "i", 4 } }), "Anpassen ohne KI-Schlüssel sagt Nein");
        }
        // Zu einer Phase springen: auch nach Wuchern und Welken
        cmd ("h.set", { { "k", "autoAdvance" }, { "v", true } });
        cmd ("h.phaseOrder", { { "wild", false } });
        h.playing = false;
        q.params.getParameter ("play")->setValueNotifyingHost (1.0f);
        for (const int s : { 3, 4, 0, 2 })
        {
            cmd ("h.stageSet", { { "s", s }, { "k", "on" }, { "v", true } });
            CHECK ((bool) cmd ("h.goto", { { "s", s } }), "Sprung zu einer Phase");
            const auto r = render (q, h, 1);
            CHECK ((int) q.positionVar()["s"] == s && r.rms > 0.001, "Die Phase spielt nach dem Sprung und ist zu hören");
        }
        q.params.getParameter ("play")->setValueNotifyingHost (0.0f);
        render (q, h, 1);
        cmd ("h.unlockAll");
        CHECK ((int) state()["hand"] == 0, "Alle lösen gibt auch die Noten frei");
        q.command ("h.delete", args ({ { "uuid", uuid } })); q.command ("h.delete", args ({ { "uuid", copied["uuid"] } }));
        q.setPlayHead (nullptr);
    }

    // ---------- Vorschläge der KI ----------
    fails += aiTests();
    fails += songTests ({});

    // ---------- Rechenzeit ----------
    {
        p.command ("h.factory", args ({ { "i", 6 } }));
        head.playing = true; head.beat = 24 * 4.0;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        render (p, head, 64, {}, 128);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("   dichtester Keimling, 32 s Musik in Blöcken zu 128: %.0f ms (%.1f %% eines Kerns)\n", ms, ms / 320.0);
        head.playing = false; render (p, head, 60);
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        render (p, head, 64, {}, 128);
        std::printf ("   Stille: %.1f ms\n", juce::Time::getMillisecondCounterHiRes() - t1);
    }

    std::printf (fails ? "\n%d Fehler\n" : "\nAlle Tests bestanden\n", fails);
    return fails ? 1 : 0;
}
