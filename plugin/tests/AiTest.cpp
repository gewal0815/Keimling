// Proposals from a language model, with a made-up OpenRouter instead of the real one:
// good answers, broken ones, late ones, a wrong key, and what the user does meanwhile.
#include "Factory.h"
#include "PluginProcessor.h"

#include <cstdio>
#include <set>

static int bad = 0;
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FEHLER (AiTest, Zeile %d): %s\n", __LINE__, msg); ++bad; } else std::printf ("ok: %s\n", msg); } while (0)

using juce::String;
using juce::var;

static var args (std::initializer_list<std::pair<const char*, var>> kv)
{
    auto* o = new juce::DynamicObject();
    for (auto& x : kv) o->setProperty (x.first, x.second);
    return var (o);
}

// Any answer the schema allows.
static var sample (const var& schema, juce::Random& r, int items)
{
    if (const auto* e = schema["enum"].getArray()) return (*e)[r.nextInt (e->size())];
    if (schema["type"].toString() == "string") return "Ein Satz.";
    if (schema["type"].toString() == "array")
    {
        juce::Array<var> a;
        if (schema["items"]["type"].toString() == "object") items = 60;   // the changes inside the bars
        for (int i = 0; i < items; ++i) a.add (sample (schema["items"], r, 4));
        return a;
    }
    auto* o = new juce::DynamicObject();
    const var out (o);
    for (const auto& p : schema["properties"].getDynamicObject()->getProperties()) o->setProperty (p.name, sample (p.value, r, items));
    return out;
}

static String wrapped (const String& content)
{
    juce::Array<var> choices { args ({ { "message", args ({ { "content", content } }) } }) };
    return juce::JSON::toString (args ({ { "choices", choices } }));
}
static String jevSays (double good)
{
    const auto a = args ({ { "probabilities", args ({ { "good", good }, { "bad", 1.0 - good } }) } });
    return juce::JSON::toString (args ({ { "answers", args ({ { "harmony", a }, { "parts", a }, { "stages", a }, { "analysis", a }, { "plan", a } }) } }));
}

enum class World { Good, Broken, Prose, WrongKey, NoMoney, Offline, Slow, JevNo, JevDown };
static std::atomic<int> world { 0 }, chats { 0 }, jevs { 0 };
static std::atomic<int> lineAsks { 0 };
static std::atomic<int> ears { 0 }, earMood { 0 };      // 0 = content, 1 = first complaints then content, 2 = after the change it likes it less
static String lastAsk;      // read only while no request runs
static std::atomic<bool> leaked { false }, heardSound { false }, heardSong { false };

static ai::Reply fake (const String& url, const String& key, const String& body, int, const std::function<bool()>& cancelled)
{
    const auto w = World (world.load());
    if (key != "sk-test-1" || body.contains (key) || body.contains ("Geheimer Name")) leaked = true;
    if (w == World::Offline) return {};
    if (w == World::WrongKey) return { 401, "{}" };
    if (w == World::NoMoney) return { 402, "{}" };
    if (url.contains ("/key")) return { 200, R"({"data":{"limit":null}})" };
    if (url.contains ("decisions"))
    {
        ++jevs;
        if (w == World::JevDown) return { 500, "" };
        return { 200, jevSays (w == World::JevNo ? 0.1 : 0.7) };
    }
    const int n = ++chats;
    if (w == World::Slow)
        for (int i = 0; i < 400 && ! cancelled(); ++i) juce::Thread::sleep (10);
    if (cancelled()) return {};
    if (w == World::Prose) return { 200, wrapped ("Gerne! Hier ist eine neue Folge: Am F C G") };
    juce::Random r (n * 7919);
    const auto schema = juce::JSON::parse (body)["response_format"]["json_schema"]["schema"];
    const auto said = juce::JSON::parse (body)["messages"][1]["content"];
    const auto ask = said.toString();
    if (schema["properties"].hasProperty ("together"))   // the finished song is played
    {
        const int time = (++ears + ai::kListeners - 1) / ai::kListeners;     // which listening
        --chats;
        int clips = 0;
        for (const auto& c : *said.getArray()) clips += c["input_audio"].isObject();
        heardSong = clips >= 3;
        const bool bad = earMood == 1 ? time % 2 == 1 : earMood == 2;
        auto* tracks = new juce::DynamicObject();
        const var list (tracks);
        for (const auto& t : schema["properties"]["tracks"]["properties"].getDynamicObject()->getProperties())
            tracks->setProperty (t.name, args ({ { "heard", "Ein Ton." }, { "problem", ! bad ? "none" : t.name.toString() == "arpeggio" ? "too loud" : t.name.toString() == "bass" ? "sound does not fit" : "none" } }));
        const int mark = ! bad ? 9 : time % 2 == 1 ? 7 : 4;
        return { 200, wrapped (juce::JSON::toString (args ({ { "tracks", list }, { "harmony", mark }, { "timing", 9 }, { "together", mark }, { "summary_german", "Klingt." } }))) };
    }
    if (said.isArray())   // the model that listens
    {
        int clips = 0;
        for (const auto& c : *said.getArray())
            if (const auto a = c["input_audio"]; a.isObject())
            {
                juce::MemoryOutputStream wav;
                const bool ok = juce::Base64::convertFromBase64 (wav, a["data"].toString());
                clips += ok && wav.getDataSize() > 100000 && std::memcmp (wav.getData(), "RIFF", 4) == 0;
            }
        heardSound = clips == 4;
        if (w == World::Broken) return { 200, n % 2 ? R"({"error":{"message":"busy"}})" : wrapped (R"([{"bass":3}])") };
        const auto v = sample (schema, r, 1);
        return { 200, wrapped (juce::JSON::toString (n % 2 ? v : var (juce::Array<var> { v }))) };
    }
    if (const auto idea = schema["properties"]["ideas"]["items"]["properties"]; idea.isObject())   // a single bar
    {
        juce::Array<var> list;
        for (int k = 0; k < 3; ++k)
        {
            juce::Array<var> x;
            if (idea.hasProperty ("pitches")) for (int i = 0; i < 3; ++i) x.add (w == World::Broken ? var ("hoch") : var (55 + r.nextInt (14)));
            else
                for (const char* beat : { "1", "2.5", "4" })
                    x.add (args ({ { "beat", w == World::Broken ? "9" : beat }, { "chord", sample (idea["chords"]["items"]["properties"]["chord"], r, 1) } }));
            list.add (args ({ { "name", "Idee" }, { idea.hasProperty ("pitches") ? "pitches" : "chords", x } }));
        }
        return { 200, wrapped (juce::JSON::toString (args ({ { "ideas", list } }))) };
    }
    if (ask.contains ("\nWrite "))   // whole lines for new parts
    {
        ++lineAsks;
        lastAsk = ask;
        if (w == World::Broken) return { 200, wrapped (n % 2 ? R"({"melody":[[[0,4]]]})" : R"({"melody":"la la"})") };
        const int bars = ask.fromLastOccurrenceOf ("\nWrite ", false, false).getIntValue();
        auto* o = new juce::DynamicObject();
        const var out (o);
        for (const auto& p : schema["properties"].getDynamicObject()->getProperties())
        {
            juce::Array<var> list;
            for (int b = 0; b < bars; ++b)
            {
                juce::Array<var> bar;
                for (int k = 0; k < 4; ++k) bar.add (juce::Array<var> { k * 4, 3, 40 + r.nextInt (50) });
                list.add (bar);
            }
            o->setProperty (p.name, list);
        }
        return { 200, wrapped (juce::JSON::toString (out)) };
    }
    auto v = sample (schema, r, ask.fromFirstOccurrenceOf ("Exactly ", false, false).getIntValue());
    if (w == World::Broken)
    {
        auto* o = v.getDynamicObject();
        if (o->hasProperty ("inside")) o->setProperty ("inside", 7);
        if (n % 4 == 0) o->setProperty ("phrases", juce::Array<var> { var (juce::Array<var> { "Xq7", "Am" }) });
        else if (n % 4 == 1) o->removeProperty ("bass_style");
        else if (n % 4 == 2) o->setProperty ("wachsen", 12);
        else o->setProperty ("tension", "viel");
    }
    return { 200, wrapped (juce::JSON::toString (v)) };
}

static String line (KeimlingProcessor& p)
{
    String s;
    const auto chords = p.command ("h.chords", args ({ { "s", 0 } }));
    if (const auto* a = chords["chords"].getArray())
        for (const auto& c : *a) s << c[2].toString() << (int) c[3] << " ";
    return s;
}
static bool settle (KeimlingProcessor& p, int ms = 6000)
{
    for (int i = 0; i < ms / 5; ++i)
    {
        p.syncNow();
        if (! (bool) p.harmonyVar()["ai"]["busy"]) return true;
        juce::Thread::sleep (5);
    }
    return false;
}

int aiTests()
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("keimling-ki", {});
    ai::setFolder (dir);
    ai::setTransport (fake);
    const auto pPtr = std::make_unique<KeimlingProcessor>(); auto& p = *pPtr;
    p.command ("h.set", args ({ { "k", "name" }, { "v", "Geheimer Name" } }));
    p.command ("h.set", args ({ { "k", "loopBars" }, { "v", 16 } }));
    const auto ask = args ({ { "ai", true } });
    auto go = [&] (World w, const char* cmd = "h.variation") { world = int (w); p.command (cmd, ask); return settle (p); };
    auto note = [&] { return p.harmonyVar()["ai"]["note"].toString(); };
    auto written = [&] { return (bool) p.harmonyVar()["written"]; };

    // No key: at once and without any request
   #if ! JUCE_MAC   // the keychain of the build computer is left alone
    auto before = line (p);
    p.command ("h.variation", ask);
    CHECK (! (bool) p.harmonyVar()["ai"]["busy"] && line (p) != before && chats == 0, "Ohne Schlüssel: sofort eine eigene Variation");

    auto k = p.command ("h.ki", args ({ { "key", " sk-test-1 " } }));
    CHECK ((bool) k["has"] && (bool) k["saved"] && ! juce::JSON::toString (k).contains ("sk-test"), "Schlüssel gespeichert, geht nie zurück an die Seite");
    for (int i = 0; i < 400 && note().isEmpty(); ++i) { p.syncNow(); juce::Thread::sleep (5); }
    CHECK (note().contains ("ohne Ausgabelimit"), "Schlüssel wird geprüft, fehlendes Limit gemeldet");
    CHECK (ai::key::load() == "sk-test-1" && ! (bool) p.command ("h.ki", args ({ { "key", "a b" } }))["saved"], "Schlüssel lesbar, Unsinn wird abgelehnt");
   #if JUCE_WINDOWS
    CHECK (! dir.getChildFile ("ki.key").loadFileAsString().contains ("sk-test"), "Schlüssel liegt verschlüsselt auf der Platte");
   #endif

    // Good answers: 16 bars, one undo step, only what was asked for changes
    before = line (p);
    const auto h0 = p.harmonyVar();
    CHECK (go (World::Good) && written() && line (p) != before, "Vorschlag der KI wird übernommen");
    CHECK (chats == 5 && lineAsks == 2 && jevs >= 4 && jevs <= 7 && note().contains ("Jev"), "Drei Vorschläge, dann die Linien, Jev prüft beides");
    const auto h1 = p.harmonyVar();
    {   // A whole song: something new plays, it rises, and the bloom has everything
        auto who = [&] (int s) { int n = 0; for (int l = 0; l < 7; ++l) n += (int) h1["stages"][s]["lanes"] >> l & 1; return n; };
        CHECK (h1["lines"].size() >= 2 && who (2) >= who (0) && note().startsWith ("Ein Satz."), "Der ganze Song: Linien, Verlauf und was gefehlt hat");
        const auto s = p.harmonySeed();
        CHECK (keimling::elementsOf (s, keimling::Stage::Bluehen) == keimling::elementsOf (s) && (keimling::elementsOf (s, keimling::Stage::Keimen) & 63) != 0, "Zum Blühen spielen alle, zum Keimen klingt die Harmonie");
        for (const auto& l : s.lines)
            CHECK (std::any_of (l.notes.begin(), l.notes.end(), [] (const auto& n) { return n.bar == 0 && n.at < 0.01; }), "Jede Linie beginnt auf der Eins");
    }
    CHECK ((int) h1["undo"] == juce::jmin (100, (int) h0["undo"] + 1), "Ein Schritt für Rückgängig");
    CHECK (h1["name"] == h0["name"] && h1["key"] == h0["key"] && h1["scale"] == h0["scale"] && h1["loopBars"] == h0["loopBars"], "Name, Tonart und Länge bleiben");
    CHECK (h1["stages"][0]["density"] == h0["stages"][0]["density"] && h1["layers"][0] == h0["layers"][0], "Neue Variation lässt Dichte und Klänge stehen");
    const auto made = line (p);
    p.command ("h.undo", {});
    CHECK (line (p) == before && ! written(), "Rückgängig bringt die alten Akkorde");
    p.command ("h.redo", {});
    CHECK (line (p) == made && written(), "Wiederholen bringt den Vorschlag zurück");
    juce::MemoryBlock mb; p.getStateInformation (mb);
    CHECK (! mb.toString().contains ("sk-test"), "Kein Schlüssel im Projekt");
    const auto cPtr = std::make_unique<KeimlingProcessor>(); cPtr->setStateInformation (mb.getData(), (int) mb.getSize()); cPtr->syncNow();
    CHECK (line (*cPtr) == made, "Der Vorschlag steht im Projekt");

    CHECK (go (World::Good, "h.randomGenes") && p.harmonyVar()["layers"][0].toString().isNotEmpty() && p.harmonyVar()["layers"][2].toString().isNotEmpty(),
           "Gene würfeln: die KI wählt auch die Klänge");
    CHECK (p.harmonyVar()["key"] == h0["key"], "Gene würfeln lässt die Tonart stehen");

    CHECK (p.harmonyVar()["layers"][1].toString().startsWith ("dna:"), "Die neuen Klänge sind aus der DNA gewachsen");

    // The finished song is played to the AI: content = nothing changes, a complaint is mended and heard again
    {
        CHECK (ears >= 2 * ai::kListeners && heardSong, "Nach Jev hört die KI das fertige Stück");
        ears = 0;
        CHECK (go (World::Good) && ears == ai::kListeners && note().contains ("passt zusammen"), "Gefällt es, bleibt alles");
        auto was = p.harmonySeed();
        {
            ai::Verdict good, one, two;
            good.harmony = good.timing = good.together = 9;
            one = two = good; one.together = 4; one.fault[2] = two.fault[2] = ai::Fault::tooLoud; one.fault[0] = ai::Fault::wrongSound;
            one.fault[1] = two.fault[1] = good.fault[1] = ai::Fault::wrongNotes;
            const auto v = ai::agreed ({ one, good, two });
            CHECK (v.together == 9 && v.fault[2] == ai::Fault::tooLoud && v.fault[0] == ai::Fault::none && v.fault[1] == ai::Fault::none, "Ein Fehler zählt, wenn ihn die Mehrheit hört");
        }
        earMood = 1; ears = 0;
        CHECK (go (World::Good) && ears == 2 * ai::kListeners && note().contains (String::fromUTF8 ("Arpeggio: leiser")) && note().contains ("Bass: anderer Klang"), "Kritik: geändert und noch einmal angehört");
        auto now = p.harmonySeed();
        CHECK (now.trim[2] < was.trim[2] * 0.8f && now.layerSounds[0] != was.layerSounds[0] && km::balancedSound (now.layerSounds[0], 0) != nullptr, "Leiseres Arpeggio, Bass aus den geprüften Instrumenten");
        p.command ("h.undo", {});
        CHECK (p.harmonySeed().trim == was.trim && p.harmonySeed().layerSounds == was.layerSounds, "Rückgängig nimmt auch das zurück");
        earMood = 2; ears = 0;
        was = p.harmonySeed();
        CHECK (go (World::Good) && ears == 2 * ai::kListeners && p.harmonySeed().trim == was.trim && note().contains ("nicht besser"), "Klingt die Änderung schlechter, bleibt die erste Fassung");
        earMood = 0;
        for (int st = 0; st < keimling::kNumStages; ++st)
        {
            const auto a = keimling::buildSnapshot (p.harmonySeed(), keimling::Stage (st));
            for (int bar = 0; bar < a.arrangement.bars; ++bar)
            {
                const auto r = keimling::accord::measure (a.notes, a.arrangement, bar * 4.0, bar * 4.0 + 4.0);
                CHECK (r.foreign < 1e-9 && r.rub < 1e-9, "Jeder Takt des KI-Stücks passt zum Akkord");
            }
        }
    }

    // The AI listens: rendered sound goes out, new sounds come back, the notes stay
    {
        auto layers = [&] { return juce::JSON::toString (p.harmonyVar()["layers"], true); };
        before = line (p);
        auto was = layers();
        const int undo = (int) p.harmonyVar()["undo"];
        CHECK (go (World::Good, "h.grow") && heardSound && layers() != was && line (p) == before, "KI hört zu: neue Klänge, gleiche Noten");
        const auto rep = p.harmonyVar()["ai"]["report"];
        CHECK (rep["layers"].size() == 3 && rep["layers"][2]["heard"].toString().isNotEmpty() && (double) rep["jev"] > 0.5, "Die Analyse ist lesbar, mit Jevs Urteil");
        CHECK ((int) p.harmonyVar()["undo"] == juce::jmin (100, undo + 1), "Neue Klänge sind ein Schritt für Rückgängig");
        p.command ("h.undo", {});
        CHECK (layers() == was, "Rückgängig bringt die alten Klänge");
        const auto h = p.harmonyVar()["layers"];
        world = int (World::Good);
        p.command ("h.grow", args ({ { "i", 2 }, { "ai", true } }));
        settle (p);
        const auto g = p.harmonyVar()["layers"];
        CHECK (g[0] == h[0] && g[1] == h[1] && g[2] != h[2], "Nur das Arpeggio neu");
        struct Case { World w; const char* says; const char* name; };
        for (const Case c : { Case { World::Broken, "brauchbar", "KI hört zu: Antwort ohne Inhalt" }, Case { World::Offline, "Keine Antwort", "KI hört zu: kein Internet" },
                              Case { World::NoMoney, "Guthaben", "KI hört zu: Limit erreicht" }, Case { World::JevNo, "abgelehnt", "KI hört zu: Jev lehnt ab" } })
        {
            was = layers();
            CHECK (go (c.w, "h.grow") && layers() != was && note().contains (String::fromUTF8 (c.says)) && note().contains ("Keimling selbst"), c.name);
        }
        was = layers();
        world = int (World::Slow);
        p.command ("h.grow", ask);
        p.command ("h.kiStop", {});
        CHECK (layers() == was && ! (bool) p.harmonyVar()["ai"]["busy"], "KI hört zu: Abbrechen lässt den Klang stehen");
    }

    // Chord changes inside the bar: our own at once, then those of the model. The chords on the one stay.
    {
        auto ones = [&]
        {
            String s;
            const auto chords = p.command ("h.chords", args ({ { "s", (int) p.harmonyVar()["stage"] } }));
            for (const auto& c : *chords["chords"].getArray()) if ((int) c[4] == 0) s << c[2].toString() << " ";
            return s;
        };
        auto count = [&] { return p.command ("h.chords", args ({ { "s", 0 } }))["chords"].size(); };
        p.command ("h.gene", args ({ { "i", 5 }, { "v", 0.5 } }));
        for (int i = 0; i < 3; ++i) p.command ("h.voice", args ({ { "i", i }, { "k", "on" }, { "v", false } }));     // else they would be adapted right after
        for (const int l : { 0, 2, 3, 4, 5 }) p.command ("h.lineClear", args ({ { "i", l } }));
        const auto home = ones();
        for (const int v : { 2, 4, 8, 16 })
        {
            world = int (World::Good);
            before = line (p);
            p.command ("h.turns", args ({ { "v", v }, { "ai", true } }));
            const auto own = line (p);
            CHECK (own != before && count() > 16 && (bool) p.harmonyVar()["ai"]["busy"], "Akkordwechsel klingen sofort, die KI schreibt noch");
            CHECK (settle (p) && line (p) != own && note().contains ("Akkordwechsel von der KI") && ones() == home, "Wechsel der KI, Grundakkorde bleiben");
        }
        before = line (p);
        p.command ("h.undo", {});
        CHECK (line (p) != before && ones() == home, "Rückgängig bringt Keimlings eigene Wechsel");
        for (const World w : { World::Broken, World::Prose, World::Offline, World::JevNo })
        {
            world = int (w);
            p.command ("h.turns", args ({ { "amount", 0.8 }, { "ai", true } }));
            const auto own = line (p);
            CHECK (settle (p) && line (p) == own && note().contains ("Es bleibt bei"), "Ohne guten Vorschlag bleiben Keimlings Wechsel");
        }
        CHECK (go (World::Good) && written() && count() > 16, "Neue Variation der KI bringt Wechsel im Takt mit");
        p.command ("h.turns", args ({ { "v", 0 }, { "ai", true } }));
        CHECK (count() == 16 && ! (bool) p.harmonyVar()["ai"]["busy"], "Ganzer Takt: ein Akkord je Takt, keine Anfrage");
    }

    // Many different answers: always playable
    int fine = 0;
    for (int i = 0; i < 25; ++i)
    {
        p.command ("h.set", args ({ { "k", "scale" }, { "v", i % 7 } }));
        p.command ("h.set", args ({ { "k", "loopBars" }, { "v", std::array { 1, 4, 8, 16, 32, 64, 3 }[(size_t) i % 7] } }));
        p.command ("h.turns", args ({ { "v", std::array { 0, 2, 4, 8, 16 }[(size_t) i % 5] } }));
        go (World::Good, i % 2 ? "h.randomGenes" : "h.variation");
        fine += line (p).isNotEmpty() && note().isNotEmpty();
    }
    CHECK (fine == 25, "25 Anfragen in allen Skalen und Längen");
    p.command ("h.set", args ({ { "k", "loopBars" }, { "v", 16 } }));
    p.command ("h.turns", args ({ { "v", 0 } }));

    // Everything that can go wrong ends in a variation of our own
    struct Case { World w; const char* says; const char* name; };
    for (const Case c : { Case { World::Broken, "brauchbar", "Fehlerhafte Antworten" }, Case { World::Prose, "brauchbar", "Text statt Daten" },
                          Case { World::WrongKey, "ungültig", "Falscher Schlüssel" }, Case { World::NoMoney, "Guthaben", "Limit erreicht" },
                          Case { World::Offline, "Keine Antwort", "Kein Internet" }, Case { World::JevNo, "Prüfung", "Jev lehnt alles ab" } })
    {
        before = line (p);
        const bool done = go (c.w);
        CHECK (done && ! written() && line (p) != before && note().contains (String::fromUTF8 (c.says)) && note().contains ("Keimling selbst"), c.name);
    }
    CHECK (go (World::JevDown) && written() && note().contains ("festen Regeln"), "Jev nicht erreichbar: feste Regeln entscheiden");

    // The user goes on working
    world = int (World::Slow);
    p.command ("h.variation", ask);
    CHECK ((bool) p.harmonyVar()["ai"]["busy"], "Während die KI denkt, geht alles weiter");
    p.command ("h.set", args ({ { "k", "progression" }, { "v", 3 } }));
    world = int (World::Good);
    before = line (p);
    CHECK (settle (p, 12000) && line (p) == before && note().contains ("verworfen"), "Eigene Änderung gewinnt gegen die späte Antwort");
    CHECK (! written(), "Eine gewählte Folge ersetzt den Vorschlag");
    world = int (World::Slow);
    p.command ("h.variation", ask);
    auto t = juce::Time::getMillisecondCounter();
    p.command ("h.kiStop", {});
    CHECK (juce::Time::getMillisecondCounter() - t < 50 && ! (bool) p.harmonyVar()["ai"]["busy"] && line (p) == before, "Abbrechen wirkt sofort");
    {
        const auto qPtr = std::make_unique<KeimlingProcessor>();
        qPtr->command ("h.variation", ask);
        t = juce::Time::getMillisecondCounter();
    }
    CHECK (juce::Time::getMillisecondCounter() - t < 500, "Schließen wartet nicht auf die KI");

    // One bar: chords and pitches, only shown until the user takes one
    {
        world = int (World::Good);
        const auto was = line (p);
        const auto steps = juce::JSON::parse ("[{\"chords\":[{\"pos\":0,\"d\":0,\"t\":1}]}]");
        CHECK ((bool) p.command ("h.nodeAi", args ({ { "s", 0 }, { "bar", 1 }, { "style", "Trance" }, { "draft", steps } })) && settle (p), "KI für einen Takt");
        auto list = p.harmonyVar()["ai"]["ideas"];
        bool fine = list.size() > 0;
        for (int i = 0; i < list.size(); ++i) fine = fine && list[i]["chords"].size() > 0 && (int) list[i]["chords"][0]["pos"] == 0 && (double) list[i]["jev"] > 0.5;
        CHECK (fine && line (p) == was, "Akkordvorschläge, noch nichts geändert");
        juce::Array<var> notes;
        for (int i = 0; i < 3; ++i) notes.add (juce::Array<var> { 4, 60 + 2 * i, double (i), 0.5 });
        p.command ("h.nodeAi", args ({ { "s", 0 }, { "bar", 1 }, { "style", "EDM" }, { "notes", notes } }));
        CHECK (settle (p), "KI für Tonhöhen");
        list = p.harmonyVar()["ai"]["ideas"];
        fine = list.size() > 0;
        for (int i = 0; i < list.size(); ++i) fine = fine && list[i]["pitches"].size() == 3 && std::abs ((int) list[i]["pitches"][0] - 60) < 24;
        CHECK (fine, "Tonhöhen für genau diese Noten");
        for (const auto w : { World::Offline, World::Prose, World::JevNo, World::Broken })
        {
            world = int (w);
            p.command ("h.nodeAi", args ({ { "s", 0 }, { "bar", 1 } }));
            settle (p);
            CHECK (w == World::Broken || p.harmonyVar()["ai"]["ideas"].size() == 0, "Kein Vorschlag, keine Änderung");
            CHECK (line (p) == was, "Akkorde bleiben");
        }
        world = int (World::Good);
    }

    // A new track hears the whole song: chords, the other parts, the other tracks
    {
        world = int (World::Good);
        const auto qPtr = std::make_unique<KeimlingProcessor>(); auto& q = *qPtr;
        q.onAround = [] { return String ("instrument: | E4@1"); };
        auto mel = [&]
        {
            std::vector<int> out;
            const auto v = q.command ("h.notes", args ({ { "s", 2 }, { "from", 0 }, { "to", 64 } }));
            for (int i = 0; i < v.size(); i += 5) if ((int) v[i] == 12) { out.push_back (v[i + 1]); out.push_back (v[i + 2]); }
            return out;
        };
        auto pcs = [&] (int beat)
        {
            std::set<int> out;
            const auto c = q.command ("h.chords", args ({ { "s", 2 } }));
            const auto d = q.command ("h.choices", args ({ { "s", 2 }, { "bar", beat / 4 }, { "pos", 0 } }));
            for (const auto& x : *d.getArray()) if ((bool) x["cur"]) for (const auto& n : *x["notes"].getArray()) out.insert ((int) n % 12);
            return out;
        };
        auto fits = [&] { const auto m = mel(); int good = 0, all = 0; for (size_t i = 0; i < m.size(); i += 2) if (m[i + 1] % 384 == 0) { ++all; good += (int) pcs (m[i + 1] / 96).count (m[i] % 12); } return all > 0 && good == all; };
        q.command ("h.voice", args ({ { "i", 1 }, { "k", "on" }, { "v", true }, { "ai", true } }));
        const auto own = mel();
        CHECK (! own.empty() && (bool) q.harmonyVar()["ai"]["busy"] && (int) q.harmonyVar()["ai"]["parts"][0] == 4, "Neue Melodie spielt sofort, die KI schreibt noch");
        CHECK (settle (q) && mel() != own && q.harmonyVar()["lines"].size() == 1 && q.harmonyVar()["ai"]["note"].toString().contains ("Jev"), "Die Linie der KI ersetzt sie, von Jev geprüft");
        CHECK (lastAsk.contains ("bass:") && lastAsk.contains ("pad chords:") && lastAsk.contains ("arpeggio:") && lastAsk.contains ("E4@1"), "Die Anfrage kennt alle Akkorde, alle Stimmen und die anderen Spuren");
        CHECK (fits(), "Auf der Eins stehen Akkordtöne");
        const auto made = mel();
        q.command ("h.set", args ({ { "k", "key" }, { "v", ((int) q.harmonyVar()["key"] + 5) % 12 } }));
        CHECK (mel() != made && fits(), "Neue Tonart: die Linie geht mit");
        q.command ("h.set", args ({ { "k", "progression" }, { "v", 7 } }));
        CHECK (fits(), "Andere Akkorde: die Linie passt weiter");
        const int before2 = lineAsks;
        q.command ("h.variation", ask);
        CHECK (settle (q, 12000) && lineAsks > before2 && fits(), "Neue Variation der KI: die Melodie wird danach angepasst");
        for (const int i : { 0, 2 }) q.command ("h.voice", args ({ { "i", i }, { "k", "on" }, { "v", false } }));
        for (const int l : { 0, 2, 3, 5 }) q.command ("h.lineClear", args ({ { "i", l } }));
        q.command ("h.voice", args ({ { "i", 0 }, { "k", "on" }, { "v", true }, { "ai", true } }));
        q.command ("h.voice", args ({ { "i", 2 }, { "k", "on" }, { "v", true }, { "ai", true } }));
        CHECK (settle (q) && q.harmonyVar()["lines"].size() == 3, "Zwei Spuren kurz nacheinander: beide bekommen ihre Linie");
        q.command ("h.lineClear", args ({ { "i", 4 } }));
        CHECK (q.harmonyVar()["lines"].size() == 2, "Wieder automatisch");
        for (const auto w : { World::Offline, World::Prose, World::Broken, World::JevNo, World::NoMoney })
        {
            const auto was = mel();
            world = int (w);
            CHECK ((bool) q.command ("h.adapt", args ({ { "i", 4 } }))["ai"]["busy"] && settle (q) && mel() == was && q.harmonyVar()["ai"]["note"].toString().isNotEmpty(), "Ohne gute Antwort bleibt die eigene Linie, mit Hinweis");
        }
        juce::MemoryBlock saved; q.getStateInformation (saved);
        const auto twin = std::make_unique<KeimlingProcessor>(); twin->setStateInformation (saved.getData(), (int) saved.getSize());
        CHECK (twin->harmonyVar()["lines"].size() == 2, "Die Linien stehen im Projekt");
        world = int (World::Good);
        // Drums: four pieces at once, everybody finds the beat
        for (int i = 0; i < 3; ++i) q.command ("h.drum", args ({ { "i", i }, { "k", "on" }, { "v", false } }));
        q.command ("h.kick", args ({ { "k", "on" }, { "v", false } }));
        q.command ("h.kick", args ({ { "k", "on" }, { "v", true }, { "ai", true } }));
        CHECK ((bool) q.harmonyVar()["ai"]["busy"] && q.harmonyVar()["ai"]["parts"].size() == 5, "Schlagzeug eingefügt: alle anderen Spuren passen sich an");
        CHECK (settle (q) && q.harmonyVar()["lines"].size() == 5 && lastAsk.contains ("kick: on every beat") && lastAsk.contains ("shaker on beats") && lastAsk.contains ("clap on beats"), "Die KI kennt dabei den Rhythmus");
        q.command ("h.sequence", args ({ { "i", 4 }, { "id", "grow" } }));
        const auto seq = q.harmonyVar()["sequences"][4].toString();
        CHECK (seq.startsWith ("grown:") && q.harmonyVar()["lines"].size() == 4, "Eine Sequenz ersetzt die Linie");
        q.command ("h.voice", args ({ { "i", 1 }, { "k", "dice" } }));
        CHECK (q.harmonyVar()["sequences"][4].toString() != seq && q.harmonyVar()["sequences"][4].toString().isNotEmpty(), "Neu würfeln züchtet eine andere");
        q.command ("h.variation", ask);
        CHECK (settle (q, 12000) && q.harmonyVar()["sequences"][4].toString().isNotEmpty() && q.harmonyVar()["lines"].size() == 4, "Neue Variation lässt die gewählte Sequenz stehen");
        q.command ("h.adapt", args ({ { "i", 4 } }));
        CHECK (settle (q) && q.harmonyVar()["sequences"][4].toString().isEmpty() && q.harmonyVar()["lines"].size() == 5, "KI anpassen ersetzt die Sequenz");
        // What another track plays already is not offered
        q.onTaken = [] { return 1 << 0 | 1 << 1 | 1 << 2 | 1 << 6; };
        const auto r2 = std::make_unique<KeimlingProcessor>();
        ai::Request ask2; ask2.seed = r2->harmonySeed(); ask2.song = true; ask2.model = "x"; ask2.mayPlay = 0x3ff & ~64;
        CHECK (! ai::requestBody (ask2, 0).contains ("\"kick\"") && ai::requestBody (ask2, 0).contains ("\"clap\""), "Nur freie Spuren stehen zur Wahl");
    }

    // Switched off, then without key again
    const int asked = chats;
    p.command ("h.ki", args ({ { "on", false } }));
    before = line (p);
    p.command ("h.variation", ask);
    CHECK (line (p) != before && chats == asked, "Ausgeschaltet: keine Anfrage");
    p.command ("h.ki", args ({ { "on", true } }));
    p.command ("h.variation", {});
    CHECK (chats == asked, "Ohne Wunsch nach KI keine Anfrage");
    k = p.command ("h.ki", args ({ { "key", "" } }));
    CHECK (! (bool) k["has"] && ! dir.getChildFile ("ki.key").exists(), "Schlüssel löschen");
    CHECK (! leaked, "Anfragen ohne Namen, Schlüssel nur im Kopf");
   #endif
    ai::setTransport ({});
    dir.deleteRecursively();
    return bad;
}
