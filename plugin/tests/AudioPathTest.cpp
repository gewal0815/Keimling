// Test des Audio-Wegs: keine Aussetzer beim Bedienen, mehrere Kerne = gleiches Ergebnis,
// kein Speicher im Audio-Thread, Metronom bei kleinem Puffer, Audio-Eingang, Undo mit großen
// Plugin-Zuständen, Geräteauswahl (mit nachgebautem ASIO-Gerät).
#include "studio/AudioApp.h"
#include "studio/RtPool.h"
#include "PluginProcessor.h"
#include <cstdio>
#include <cstdlib>
#include <new>
#include <thread>

juce::AudioProcessorEditor* StudioProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return nullptr; }

// Speicheranforderungen zählen, solange ein Thread sich als Audio-Thread markiert
static thread_local bool inAudio = false;
static std::atomic<int> audioAllocs { 0 };
void* operator new (std::size_t n) { if (inAudio) ++audioAllocs; if (auto* p = std::malloc (n ? n : 1)) return p; throw std::bad_alloc(); }
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

static int fails = 0;
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FEHLER: %s\n", msg); ++fails; } else std::printf ("ok: %s\n", msg); } while (0)

static juce::var args (std::initializer_list<std::pair<const char*, juce::var>> kv)
{
    auto* o = new juce::DynamicObject();
    for (auto& x : kv) o->setProperty (x.first, x.second);
    return juce::var (o);
}

static juce::String addChordTrack (StudioProcessor& p, int transpose = 0)
{
    auto id = p.command ("addTrack", args ({ { "inst", "synth" } }))["id"].toString();
    juce::Array<juce::var> notes;
    for (int n : { 48, 55, 60, 64 }) { juce::Array<juce::var> q { 0.0, 1000.0, n + transpose, 0.8 }; notes.add (q); }
    p.command ("addClip", args ({ { "track", id }, { "start", 0 }, { "len", 1000 }, { "notes", notes } }));
    return id;
}

static void block (StudioProcessor& p, juce::AudioBuffer<float>& buf)
{
    static thread_local juce::MidiBuffer m;
    m.clear();
    p.processBlock (buf, m);
}

static juce::AudioBuffer<float> renderAll (StudioProcessor& p, int bs, int total)
{
    juce::AudioBuffer<float> all (2, total), buf (2, bs);
    for (int pos = 0; pos + bs <= total; pos += bs)
    {
        block (p, buf);
        for (int c = 0; c < 2; ++c) all.copyFrom (c, pos, buf, c, 0, bs);
    }
    return all;
}

static float difference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    float d = 0;
    for (int c = 0; c < 2; ++c) for (int i = 0; i < a.getNumSamples(); ++i) d = std::max (d, std::abs (a.getSample (c, i) - b.getSample (c, i)));
    return d;
}

// ---------------- nachgebautes Audiogerät ----------------
struct Driver { juce::Array<int> sizes { 32, 64, 128, 256, 512 }; int preferred = 512, reserve = 35; bool insist = false, panel = false; int panelSets = 0; };
static Driver driver;                 // Verhalten des Treibers, je Test umstellbar
struct FakeDevice : juce::AudioIODevice
{
    explicit FakeDevice (const juce::String& n) : AudioIODevice (n, "ASIO") {}
    juce::StringArray getOutputChannelNames() override { return { "Out 1", "Out 2" }; }
    juce::StringArray getInputChannelNames() override { return { "In 1", "In 2", "In 3", "In 4" }; }
    juce::Array<double> getAvailableSampleRates() override { return { 44100.0, 48000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return driver.sizes; }
    int getDefaultBufferSize() override { return driver.preferred; }
    bool hasControlPanel() const override { return driver.panel; }
    bool showControlPanel() override { driver.sizes = { driver.panelSets }; driver.preferred = driver.panelSets; return true; }
    int getXRunCount() const noexcept override { return xruns; }
    juce::String open (const juce::BigInteger& in, const juce::BigInteger& out, double r, int b) override
    {
        if (getName() == "Defekt ASIO") return "kein Geraet angeschlossen";
        ins = in; ins.setRange (4, 200, false); outs = out; outs.setRange (2, 200, false);
        rate = r > 0 ? r : 48000; size = b > 0 && ! std::exchange (driver.insist, false) ? b : driver.preferred; opened = true; return {};
    }
    void close() override { stop(); opened = false; }
    bool isOpen() override { return opened; }
    void start (juce::AudioIODeviceCallback* c) override { cb = c; if (c) c->audioDeviceAboutToStart (this); }
    void stop() override { if (auto* c = std::exchange (cb, nullptr)) c->audioDeviceStopped(); }
    bool isPlaying() override { return cb != nullptr; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return size; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { return outs; }
    juce::BigInteger getActiveInputChannels() const override { return ins; }
    int getOutputLatencyInSamples() override { return size + driver.reserve + 5; }
    int getInputLatencyInSamples() override { return size + driver.reserve - 5; }
    juce::BigInteger ins, outs; double rate = 48000; int size = 512, xruns = 0; bool opened = false; juce::AudioIODeviceCallback* cb = nullptr;
};
struct FakeType : juce::AudioIODeviceType
{
    FakeType() : AudioIODeviceType ("ASIO") {}
    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override { return { "ASIO4ALL v2", "Defekt ASIO", "Studio USB ASIO" }; }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d ? getDeviceNames (false).indexOf (d->getName()) : -1; }
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String& o, const juce::String& i) override { return new FakeDevice (o.isNotEmpty() ? o : i); }
};

// Die Engine allein, ohne Projekt: Spuren mit fertigen Ereignissen
struct Bare
{
    st::Engine e; std::vector<std::unique_ptr<st::TrackRT>> t;
    Bare (int block, int n, const st::Track& src)
    {
        e.prepare (48000, block);
        auto g = std::make_unique<st::Graph>();
        const auto ev = st::buildEvents (src);
        for (int i = 0; i < n; ++i)
        {
            t.push_back (std::make_unique<st::TrackRT>()); t.back()->prepare (48000, block);
            st::Graph::Node nd; nd.t = t.back().get(); nd.events = ev; g->nodes.push_back (nd);
        }
        g->finish(); e.publish (std::move (g));
    }
    ~Bare() { e.publish (std::make_unique<st::Graph>()); }
    int count (int status) const { int c = 0; for (auto& b : t[0]->bev) c += (b.st & 0xF0) == status && (status != 0x90 || b.d2 > 0); return c; }
};

// Tempofahrt der DAW: keine Note setzt neu an, keine geht verloren, keine hängt
static void tempoRampTest()
{
    struct Head : juce::AudioPlayHead { double beat = 0, bpm = 120; juce::Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setIsPlaying (true); i.setPpqPosition (beat); i.setBpm (bpm); return i; } } head;
    st::Track tr; st::Clip c; c.start = 0; c.len = 64;
    c.notes.push_back ({ 0, 60, 60, 0.8f });
    int shorts = 0;
    for (double b = 1; b < 30; b += 0.37) { c.notes.push_back ({ b, 0.2, 72, 0.8f }); ++shorts; }
    tr.clips.push_back (c);
    Bare b (2048, 1, tr);
    juce::AudioBuffer<float> buf (2, 2048); juce::MidiBuffer m;
    int ons = 0, longOns = 0, longOffs = 0;
    for (int i = 0; head.beat < 31; ++i)
    {
        head.bpm = i % 7 < 3 ? 120 : 180;                    // Sprünge im Tempo, die mitten im Block liegen
        const double next = i % 7 == 2 || i % 7 == 6 ? 150 : head.bpm;
        b.e.process (buf, m, &head);
        for (auto& x : b.t[0]->bev)
        {
            if ((x.st & 0xF0) == 0x90 && x.d2 > 0) { ++ons; longOns += x.d1 == 60; }
            if ((x.st & 0xF0) == 0x80) longOffs += x.d1 == 60;
        }
        head.beat += 2048 / 48000.0 * next / 60;
    }
    std::printf ("   Tempofahrt: %d Einsaetze fuer %d Noten\n", ons - longOns, shorts);
    CHECK (longOns == 1 && longOffs == 0, "Tempofahrt: gehaltene Note setzt genau einmal ein");
    CHECK (ons - longOns >= shorts, "Tempofahrt: keine Note geht verloren");
    CHECK (b.t[0]->sounding.count() == 1, "Tempofahrt: keine Note haengt");
    head.beat = 5; b.e.process (buf, m, &head);
    CHECK (b.count (0x80) >= 1 && b.count (0x90) >= 1, "echter Sprung setzt neu an");
}

// Sprung ans Ende: 20 Spuren mit je 20000 Ereignissen, Puffer 64
static void jumpCostTest()
{
    st::Track tr; st::Clip c; c.start = 0; c.len = 4000;
    for (int i = 0; i < 20000; ++i) c.ctl.push_back ({ i * 0.1, 1 + i % 4, (float) (i % 128) / 127 });
    c.notes.push_back ({ 1, 3900, 60, 0.8f });
    tr.clips.push_back (c);
    Bare b (64, 20, tr); b.e.setThreads (1);
    juce::AudioBuffer<float> buf (2, 64); juce::MidiBuffer m;
    b.e.loopOn.store (false); b.e.playing.store (true);
    std::vector<double> plain, jump;
    auto run = [&] { const auto t0 = juce::Time::getHighResolutionTicks(); inAudio = true; b.e.process (buf, m, nullptr); inAudio = false; return juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1e6; };
    audioAllocs = 0;
    bool right = true;
    for (int i = 0; i < 300; ++i)
    {
        b.e.seekTo.store (1999.93); jump.push_back (run());
        int mod = -1; for (auto& x : b.t[0]->bev) if ((x.st & 0xF0) == 0xB0 && x.d1 == 4) mod = x.d2;
        right = right && b.count (0x90) == 1 && mod == 19999 % 128;
        for (int k = 0; k < 4; ++k) plain.push_back (run());
    }
    auto median = [] (std::vector<double>& v) { std::sort (v.begin(), v.end()); return v[v.size() / 2]; };
    const double cost = median (jump) - median (plain);
    std::printf ("   Sprung ans Ende, 20 x 20000 Ereignisse: +%.0f us (Block sonst %.0f us, schlechtester Sprung %.0f us)\n", cost, median (plain), jump.back());
    CHECK (right, "Sprung stellt Note und Controller richtig her");
    CHECK (audioAllocs == 0, "Sprung fordert keinen Speicher an");
    CHECK (cost < 1000, "Sprung in langen Aufnahmen bleibt billig");
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const bool quick = argc > 1 && juce::String (argv[1]) == "--quick";
    tempoRampTest();
    jumpCostTest();

    // ---------- Bedienen während der Wiedergabe: kein stummer Block, kein Speicher im Audio-Thread ----------
    {
        StudioProcessor p; p.prepareToPlay (48000, 64);
        p.engine().setThreads (2);
        p.command ("new", {});
        const auto a = addChordTrack (p); addChordTrack (p, 7); addChordTrack (p, 12);
        const auto keim = p.command ("addTrack", args ({ { "inst", "keimling" } }))["id"].toString();
        {
            juce::Array<juce::var> notes;
            for (int n = 0; n < 1000; ++n) { juce::Array<juce::var> q { n * 0.25, 0.2, 48 + n % 24, 0.8 }; notes.add (q); }
            p.command ("addClip", args ({ { "track", keim }, { "start", 0 }, { "len", 1000 }, { "notes", notes } }));
        }
        p.command ("transport", args ({ { "loop", false } }));
        // dazu ein Audio-Clip, der waehrenddessen verschoben, geteilt und angesprungen wird
        const auto wav = juce::File::createTempFile (".wav");
        {
            std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (wav);
            auto w = juce::WavAudioFormat().createWriterFor (os, juce::AudioFormatWriterOptions {}.withSampleRate (44100).withNumChannels (2).withBitsPerSample (16));
            juce::AudioBuffer<float> b (2, 44100 * 20);
            for (int i = 0; i < b.getNumSamples(); ++i) for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.1f * (float) std::sin (i * 0.05));
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        p.command ("importAudio", args ({ { "path", wav.getFullPathName() }, { "start", 0 } }));
        for (int i = 0; i < 5000 && p.audioPool().pendingImports() > 0; ++i) { juce::Thread::sleep (2); p.pumpMessages(); }
        wav.deleteFile();
        const juce::String au (p.project().tracks.back().id);
        const auto auFile = p.project().tracks.back().clips.empty() ? std::string() : p.project().tracks.back().clips[0].file;
        CHECK (! auFile.empty(), "Audiodatei importiert");
        auto clipOp = [&] (const char* op, const char* key, double v)
        {
            for (auto& t : p.project().tracks)
                if (juce::String (t.id) == au && ! t.clips.empty())
                {
                    juce::Array<juce::var> l { args ({ { "op", op }, { "track", au }, { "clip", juce::String (t.clips.back().id) }, { key, v } }) };
                    p.command ("clipOps", args ({ { "ops", l } }));
                    return;
                }
        };
        p.command ("play", {});
        std::atomic<bool> stop { false };
        std::atomic<int> silent { 0 }, blocks { 0 };
        std::thread audio ([&]
        {
            juce::AudioBuffer<float> buf (2, 64);
            while (! stop)
            {
                inAudio = true; block (p, buf); inAudio = false;
                if (++blocks > 200 && buf.getMagnitude (0, 64) == 0.0f) ++silent;
                std::this_thread::sleep_for (std::chrono::microseconds (300));
            }
        });
        while (blocks < 200) juce::Thread::sleep (1);
        const int first = audioAllocs.load();
        for (int k = 0; k < (quick ? 60 : 300); ++k)
        {
            p.command ("track", args ({ { "id", a }, { "vol", 0.6 + 0.2 * std::sin (k * 0.2) }, { "live", true } }));
            p.command ("gene", args ({ { "id", a }, { "key", "f1c" }, { "v", 0.5 + 0.2 * std::sin (k * 0.1) }, { "live", true } }));
            if (k % 10 == 0) p.command ("addFx", args ({ { "target", "t:" + a }, { "kind", "chorus" } }));
            if (k % 10 == 5) p.command ("delFx", args ({ { "target", "t:" + a }, { "slot", 0 } }));
            if (k % 20 == 3) p.command ("addTrack", args ({ { "inst", "synth" } }));
            if (k % 20 == 13) p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks.back().id) } }));
            if (k % 50 == 30) p.command ("undo", {});
            // Gruppen, FX-Kanäle, Sends und Sidechain im laufenden Betrieb anlegen und lösen
            if (k % 20 == 6 || k % 20 == 9) p.command ("addTrack", args ({ { "inst", k % 20 == 6 ? "group" : "fx" }, { "fx", "chorus" }, { "route", juce::Array<juce::var> { a } } }));
            if (k == 0) p.command ("addFx", args ({ { "target", "m" }, { "kind", "comp" }, { "at", 0 } }));
            if (k % 20 == 10) p.command ("fxKey", args ({ { "target", "m" }, { "slot", 0 }, { "key", a } }));
            if (k % 20 == 16 || k % 20 == 18) p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks.back().id) } }));
            if (k % 8 == 1) clipOp ("set", "gain", 0.3 + 0.01 * k);
            if (k % 16 == 2) clipOp ("split", "at", p.engine().position.load() + 0.1);
            if (k % 40 == 7) p.command ("seek", args ({ { "beat", k % 3 * 9 } }));
            p.pumpMessages();
            juce::Thread::sleep (1);
        }
        stop = true; audio.join();
        std::printf ("   %d Bloecke, %d stumm, %d Speicheranforderungen\n", blocks.load(), silent.load(), audioAllocs.load() - first);
        st::audioFile (auFile).deleteFile(); st::audioFile (auFile).withFileExtension ("peaks").deleteFile();
        CHECK (silent == 0, "Regler, Effekte und Spuren aendern ohne Aussetzer");
        CHECK (audioAllocs.load() == first, "Audio-Thread fordert keinen Speicher an");
    }

    // ---------- Rechnen und Unterbrochenwerden sind zu unterscheiden (Ursache von Aussetzern) ----------
    {
        auto rate = [] (bool sleep)
        {
            double best = sleep ? 1e30 : 0;                 // der beste von fünf Versuchen: Testrechner werden selbst unterbrochen
            for (int k = 0; k < 5; ++k)
            {
                const double w = st::threadWork(), t = juce::Time::getMillisecondCounterHiRes();
                if (sleep) juce::Thread::sleep (10); else while (juce::Time::getMillisecondCounterHiRes() - t < 10) {}
                const double r = (st::threadWork() - w) / (juce::Time::getMillisecondCounterHiRes() - t);
                best = sleep ? std::min (best, r) : std::max (best, r);
            }
            return best;
        };
        const double busy = rate (false), idle = rate (true);
        std::printf ("   Rechenzeit je ms: beschaeftigt %.0f, wartend %.0f\n", busy, idle);
        CHECK (busy > 0 && idle < busy * 0.3, "Unterbrechungen sind an der Rechenzeit zu erkennen");
    }

    // ---------- mehrere Kerne: exakt gleiches Ergebnis ----------
    {
        int spread = 0;
        auto make = [&spread] (int threads)
        {
            StudioProcessor p; p.prepareToPlay (48000, 64);
            p.engine().setThreads (threads);
            p.engine().spreadFrom = 0;          // unabhängig davon, wie schnell dieser Rechner ist
            p.command ("new", {});
            for (int i = 0; i < 32; ++i) p.command ("gene", args ({ { "id", addChordTrack (p, i) }, { "key", "o1u" }, { "v", 1.0 } }));
            // Gruppe, FX-Kanal und Sidechain: mehrere Rechenstufen
            juce::Array<juce::var> half; for (size_t i = 0; i < 16; ++i) half.add (juce::String (p.project().tracks[i].id));
            const auto g = p.command ("addTrack", args ({ { "inst", "group" }, { "route", half } }))["id"].toString();
            p.command ("addTrack", args ({ { "inst", "fx" }, { "fx", "chorus" }, { "route", half } }));
            p.command ("addFx", args ({ { "target", "t:" + g }, { "kind", "comp" } }));
            p.command ("fxKey", args ({ { "target", "t:" + g }, { "slot", 0 }, { "key", juce::String (p.project().tracks[20].id) } }));
            p.command ("play", {});
            auto out = renderAll (p, 64, 64 * 600);
            spread = p.engine().parallelRuns.load();
            return out;
        };
        const auto one = make (0), many = make (3);
        std::printf ("   %d Bloecke auf mehrere Kerne verteilt\n", spread);
        CHECK (spread > 0, "Last wird auf mehrere Kerne verteilt");
        CHECK (one.getMagnitude (0, one.getNumSamples()) > 0.05f && difference (one, many) == 0.0f, "1 Kern und 4 Kerne liefern dasselbe Signal");
    }

    // ---------- Metronom: Klick laeuft ueber Blockgrenzen ----------
    {
        auto make = [] (int bs)
        {
            StudioProcessor p; p.prepareToPlay (48000, bs);
            p.command ("new", {}); p.command ("transport", args ({ { "metronome", true } })); p.command ("play", {});
            return renderAll (p, bs, 1024 * 60);
        };
        const auto small = make (64), big = make (1024);
        CHECK (big.getMagnitude (0, big.getNumSamples()) > 0.05f && difference (small, big) < 1e-4f, "Metronom klingt bei 64 und 1024 Samples gleich");
    }

    // ---------- ausgeklungene Spuren schlafen und wachen auf ----------
    {
        StudioProcessor p; p.prepareToPlay (48000, 64);
        p.command ("new", {});
        const auto id = p.command ("addTrack", args ({ { "inst", "synth" } }))["id"].toString();
        renderAll (p, 64, 48000 * 4);
        CHECK (p.engine().graph()->nodes[0].t->asleep, "stille Spur schlaeft");
        p.command ("noteOn", args ({ { "n", 60 }, { "v", 0.9 } }));
        CHECK (renderAll (p, 64, 9600).getMagnitude (0, 9600) > 0.01f, "Spur wacht mit der ersten Note auf");
    }

    // ---------- Undo mit grossem Plugin-Zustand ----------
    {
        StudioProcessor p; p.prepareToPlay (48000, 64);
        p.command ("new", {}); p.command ("addTrack", args ({ { "inst", "synth" } }));
        p.project().tracks[0].pluginState = std::string ((size_t) 1 << 20, 'A');
        const auto* mem = p.project().tracks[0].pluginState.str().data();
        p.command ("transport", args ({ { "bpm", 90 } })); p.command ("transport", args ({ { "bpm", 91 } }));
        p.command ("undo", {});
        CHECK (p.project().bpm == 90 && p.project().tracks[0].pluginState.str().data() == mem, "Undo teilt sich den Plugin-Zustand, statt ihn zu kopieren");
        CHECK (juce::JSON::toString (p.command ("project", {}), true).length() < 200000, "Oberflaeche bekommt keine Plugin-Zustaende");
        CHECK (p.projectVar()["tracks"][0]["pluginState"].toString().length() == 1 << 20, "gespeichertes Projekt enthaelt den Plugin-Zustand");
    }

    // ---------- Geraeteauswahl und Audio-Eingang ----------
    {
        CHECK (AudioApp::bestBuffer ({ 16, 32, 64, 128 }, 512) == 64 && AudioApp::bestBuffer ({ 512 }, 512) == 512
               && AudioApp::bestBuffer ({ 96, 192, 480 }, 480) == 96, "Puffer: 64 oder der naechste erlaubte");
        juce::TemporaryFile tmp (".settings");
        juce::PropertiesFile props (tmp.getFile(), {});
        AudioApp app (props);
        app.devices().closeAudioDevice();
        app.devices().addAudioDeviceType (std::make_unique<FakeType>());
        const auto err = app.chooseLowLatency();
        auto i = app.info();
        std::printf ("   %s / %s, %d Samples, ein+aus %.2f ms %s\n", i.type.toRawUTF8(), i.device.toRawUTF8(), i.buffer, i.ms (i.latencyIn + i.latencyOut), err.toRawUTF8());
        if (i.type == "ASIO")      // auf Rechnern mit echtem Audiogeraet gewinnt unter Linux/macOS das echte
        {
            CHECK (i.device == "Studio USB ASIO" && i.buffer == 64 && i.sampleRate == 48000, "echtes ASIO vor Aufsaetzen, defektes uebersprungen, 64 Samples");
            CHECK (i.inputs.size() == 4 && app.processor().getBlockSize() == 64, "alle Eingaenge offen, Engine laeuft mit 64 Samples");

            auto& p = app.processor();
            p.command ("new", {});
            const auto id = p.command ("addTrack", args ({ { "inst", "audio" } }))["id"].toString();
            p.command ("track", args ({ { "id", id }, { "input", 2 }, { "inStereo", false } }));
            std::vector<float> on (64, 0.25f), off (64, 0.0f), l (64), r (64);
            const float* in[4] = { off.data(), off.data(), on.data(), off.data() }; float* out[2] = { l.data(), r.data() };
            auto* dev = static_cast<FakeDevice*> (app.devices().getCurrentAudioDevice());
            auto run = [&] { for (int k = 0; k < 100; ++k) dev->cb->audioDeviceIOCallbackWithContext (in, 4, out, 2, 64, {}); return l[63]; };
            CHECK (run() == 0.0f, "Eingang ohne Mithoeren bleibt still");
            p.command ("track", args ({ { "id", id }, { "monitor", true } }));
            const float v = run();
            std::printf ("   Eingang 3 -> Ausgang: %.3f\n", v);
            CHECK (std::abs (v - 0.25f) < 0.01f && std::abs (r[63] - v) < 1e-3f, "Eingang 3 laeuft durch Spur und Master");
            p.command ("track", args ({ { "id", id }, { "input", 0 } }));
            CHECK (std::abs (run()) < 1e-3f, "Eingang umschalten");

            // Aufnahme: der Spieler hoert Takt und Klick um die Ausgangslatenz spaeter, sein Ton kommt um die
            // Eingangslatenz spaeter an. Der Clip muss trotzdem genau auf dem Takt liegen.
            p.command ("track", args ({ { "id", id }, { "monitor", false }, { "input", 1 }, { "arm", true } }));
            p.command ("transport", args ({ { "bpm", 120 }, { "loop", false } }));
            const int late = i.latencyIn + i.latencyOut;
            long now = 0; std::vector<float> sig (64);
            auto play = [&] (int blocks, int period, bool rt)
            {
                for (int k = 0; k < blocks; ++k)
                {
                    for (int q = 0; q < 64; ++q) { const long at = now + q - late; sig[(size_t) q] = at >= 0 && at % period == 0 ? 0.9f : 0.0f; }    // Impuls auf jedem Viertel
                    const float* chans[4] = { off.data(), sig.data(), off.data(), off.data() };
                    inAudio = rt; dev->cb->audioDeviceIOCallbackWithContext (chans, 4, out, 2, 64, {}); inAudio = false;
                    now += 64;
                    if (k % 16 == 0) { juce::Thread::sleep (1); p.pumpMessages(); }
                }
            };
            p.command ("seek", args ({ { "beat", 0 } })); run();
            const int allocs = audioAllocs.load();
            p.command ("rec", {}); now = 0;
            play (48000 * 3 / 64, 24000, true);
            p.command ("stop", {}); play (2, 24000, false); p.pumpMessages(); p.pumpMessages();
            CHECK (audioAllocs.load() == allocs, "Aufnahme fordert im Audio-Thread keinen Speicher an");
            auto& clips = p.project().tracks[0].clips;
            CHECK (clips.size() == 1 && ! p.engine().recording.load(), "Aufnahme ergibt einen Clip, Stopp beendet sie");
            if (clips.size() == 1)
            {
                const auto c = clips[0];
                std::unique_ptr<juce::AudioFormatReader> rd (juce::WavAudioFormat().createReaderFor (st::audioFile (c.file).createInputStream().release(), true));
                juce::AudioBuffer<float> b (1, 48000); rd->read (b.getArrayOfWritePointers(), 1, (juce::int64) std::llround (c.offset * 48000), 48000);
                int first = -1; for (int q = 100; q < 48000 && first < 0; ++q) if (b.getSample (0, q) > 0.5f) first = q;
                std::printf ("   Clip ab %.3f, %.2f Viertel lang, zweiter Schlag bei Sample %d (Soll 24000)\n", c.start, c.len, first);
                CHECK (c.start == 0 && first == 24000 && b.getSample (0, 0) > 0.5f, "Aufnahme liegt samplegenau auf dem Takt");
                rd.reset(); st::audioFile (c.file).deleteFile(); st::audioFile (c.file).withFileExtension ("peaks").deleteFile();
            }
            // Cycle-Aufnahme: ein Take pro Durchgang, der letzte vollstaendige ist hoerbar
            p.command ("undo", {});
            p.command ("track", args ({ { "id", id }, { "arm", true } }));
            p.command ("transport", args ({ { "loop", true }, { "loopStart", 0 }, { "loopEnd", 2 } }));
            p.command ("seek", args ({ { "beat", 0 } })); run();
            p.command ("rec", {}); now = 0;
            play (48000 * 7 / 2 / 64, 24000, true);
            p.command ("stop", {}); play (2, 24000, false); p.pumpMessages(); p.pumpMessages();
            auto& takes = p.project().tracks[0].clips;
            int loud = 0; for (auto& c : takes) loud += ! c.mute;
            std::printf ("   %d Takes\n", (int) takes.size());
            CHECK (takes.size() == 4 && loud == 1 && ! takes.back().mute && takes.back().name == "Take 3" && std::abs (takes.back().len - 2) < 1e-6, "Cycle-Aufnahme legt Takes an");
            if (! takes.empty()) { const auto f = takes[0].file; st::audioFile (f).deleteFile(); st::audioFile (f).withFileExtension ("peaks").deleteFile(); }
            // Aussetzer: Anlauf zaehlt nicht, Laden getrennt, sonst normal
            {
                app.chooseLowLatency();
                app.devices().closeAudioDevice(); app.chooseLowLatency();
                dev = static_cast<FakeDevice*> (app.devices().getCurrentAudioDevice());
                app.resetDropouts();
                auto blocks = [&] (int n) { for (int k = 0; k < n; ++k) dev->cb->audioDeviceIOCallbackWithContext (in, 4, out, 2, 64, {}); };
                dev->xruns += 5; blocks (48000 / 64 + 1);
                const int startUp = app.dropouts();
                dev->xruns += 2; blocks (1);
                CHECK (app.causes().driver >= 1 && app.causes().longestMs > 0, "Ursache: nur vom Treiber gemeldet");
                const int steady = app.dropouts() - app.dropoutsWhileLoading();
                ++p.pluginHost().busy; dev->xruns += 7; blocks (1); --p.pluginHost().busy;
                CHECK (startUp == 0 && steady >= 2 && app.dropoutsWhileLoading() >= 7, "Aussetzer: Anlauf nicht, Laden getrennt gezaehlt");
                CHECK (app.recent().all >= 9 && app.recent().loading >= 7 && p.tickVar()["au"]["why"].toString() == "beim Laden", "letzte Minute nennt die Ursache");
                app.resetDropouts(); CHECK (app.dropouts() == 0 && app.recent().all == 0 && app.recent().name().isEmpty(), "Aussetzer zuruecksetzen");
                blocks (48000 / 64); dev->xruns += 6; blocks (1);          // die Haltezeit nach dem Laden ist vorbei
                CHECK (app.recent().name() == "Treiber/USB" && app.advice().contains ("USB"), "Hinweis folgt der letzten Minute");
                app.resetDropouts();
            }
            // Treiber verschiedener Art: jeder muss auf den kleinsten sinnvollen Puffer kommen oder den Weg dorthin zeigen
            auto with = [&] (Driver d) { app.devices().closeAudioDevice(); driver = d; app.chooseLowLatency(); return app.info(); };
            {
                Driver d; d.insist = true;
                CHECK (with (d).buffer == 64, "Treiber nimmt erst im zweiten Anlauf 64 Samples");
                d = {}; d.reserve = 70;
                CHECK (with (d).buffer == 32 && ! AudioApp::tooSlow (app.info()), "viel Reserve im Treiber: 32 Samples");
                d.reserve = 400;
                CHECK (with (d).buffer == 64 && AudioApp::tooSlow (app.info()), "32 Samples bringen nichts: 64 bleiben");
                d = {}; d.sizes = { 448 }; d.preferred = 448; d.panel = true; d.panelSets = 64;
                const auto fixed = with (d);
                CHECK (fixed.buffer == 448 && ! fixed.smaller && app.advice().contains ("448 Samples"), "Treiber gibt den Puffer vor: Hinweis nennt ihn");
                CHECK (p.tickVar()["au"]["slow"] && p.tickVar()["au"]["tip"].toString().isNotEmpty(), "Hinweis steht auch in der Oberflaeche");
                app.openDriverPanel();
                CHECK (app.info().buffer == 64 && app.advice().isEmpty() && p.getBlockSize() == 64, "Aenderung im Treiberfenster gilt sofort");
                // im Treiberfenster kleiner gestellt, obwohl der alte Puffer weiter erlaubt waere
                driver.panelSets = 32; app.openDriverPanel();
                CHECK (app.info().buffer == 32, "Treiberfenster gewinnt gegen den alten Puffer");
                with ({});
            }
            auto status = p.tickVar()["au"];
            CHECK (status["buf"].toString() == "64" && status["in"].size() == 4, "Status fuer die Oberflaeche");
        }
        else std::printf ("(Geraetetest uebersprungen: echtes Geraet %s)\n", i.type.toRawUTF8());
    }

    std::printf (fails ? "\n%d Fehler\n" : "\nAlle Tests bestanden\n", fails);
    return fails ? 1 : 0;
}
