// Test des Audio-Wegs: keine Aussetzer beim Bedienen, mehrere Kerne = gleiches Ergebnis,
// kein Speicher im Audio-Thread, Metronom bei kleinem Puffer, Audio-Eingang, Undo mit großen
// Plugin-Zuständen, Geräteauswahl (mit nachgebautem ASIO-Gerät).
#include "studio/AudioApp.h"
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
struct FakeDevice : juce::AudioIODevice
{
    explicit FakeDevice (const juce::String& n) : AudioIODevice (n, "ASIO") {}
    juce::StringArray getOutputChannelNames() override { return { "Out 1", "Out 2" }; }
    juce::StringArray getInputChannelNames() override { return { "In 1", "In 2", "In 3", "In 4" }; }
    juce::Array<double> getAvailableSampleRates() override { return { 44100.0, 48000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 32, 64, 128, 256, 512 }; }
    int getDefaultBufferSize() override { return 512; }
    juce::String open (const juce::BigInteger& in, const juce::BigInteger& out, double r, int b) override
    {
        if (getName() == "Defekt ASIO") return "kein Geraet angeschlossen";
        ins = in; ins.setRange (4, 200, false); outs = out; outs.setRange (2, 200, false);
        rate = r > 0 ? r : 48000; size = b > 0 ? b : 512; opened = true; return {};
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
    int getOutputLatencyInSamples() override { return size + 40; }
    int getInputLatencyInSamples() override { return size + 30; }
    juce::BigInteger ins, outs; double rate = 48000; int size = 512; bool opened = false; juce::AudioIODeviceCallback* cb = nullptr;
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

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const bool quick = argc > 1 && juce::String (argv[1]) == "--quick";

    // ---------- Bedienen während der Wiedergabe: kein stummer Block, kein Speicher im Audio-Thread ----------
    {
        StudioProcessor p; p.prepareToPlay (48000, 64);
        p.engine().setThreads (2);
        p.command ("new", {});
        const auto a = addChordTrack (p); addChordTrack (p, 7); addChordTrack (p, 12);
        p.command ("transport", args ({ { "loop", false } }));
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
            p.pumpMessages();
            juce::Thread::sleep (1);
        }
        stop = true; audio.join();
        std::printf ("   %d Bloecke, %d stumm, %d Speicheranforderungen\n", blocks.load(), silent.load(), audioAllocs.load() - first);
        CHECK (silent == 0, "Regler, Effekte und Spuren aendern ohne Aussetzer");
        CHECK (audioAllocs.load() == first, "Audio-Thread fordert keinen Speicher an");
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
            auto st = p.tickVar()["au"];
            CHECK (st["buf"].toString() == "64" && st["in"].size() == 4, "Status fuer die Oberflaeche");
        }
        else std::printf ("(Geraetetest uebersprungen: echtes Geraet %s)\n", i.type.toRawUTF8());
    }

    std::printf (fails ? "\n%d Fehler\n" : "\nAlle Tests bestanden\n", fails);
    return fails ? 1 : 0;
}
