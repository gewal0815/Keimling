// Misst den Audio-Weg ohne Audiogerät: Aussetzer beim Bedienen, Rechenzeit pro Block, Speicher.
//   AudioBench [Blockgröße] [Sekunden] [Spuren] [Helfer-Threads]
#include "studio/StudioProcessor.h"
#include "Presets.h"
#include "PluginProcessor.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

juce::AudioProcessorEditor* StudioProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return nullptr; }

using Clock = std::chrono::steady_clock;
static double usSince (Clock::time_point t) { return std::chrono::duration<double, std::micro> (Clock::now() - t).count(); }

static juce::var args (std::initializer_list<std::pair<const char*, juce::var>> kv)
{
    auto* o = new juce::DynamicObject();
    for (auto& x : kv) o->setProperty (x.first, x.second);
    return juce::var (o);
}

static double rssMB()
{
   #if JUCE_LINUX
    std::ifstream f ("/proc/self/statm"); long a = 0, b = 0; f >> a >> b; return (double) b * 4096 / 1e6;
   #else
    return 0;
   #endif
}

// Dauerakkord auf jeder Spur, damit ein stummer Block immer ein Aussetzer ist
static void build (StudioProcessor& p, int tracks)
{
    p.command ("new", {});
    for (int i = 0; i < tracks; ++i)
    {
        auto r = p.command ("addTrack", args ({ { "inst", "synth" } }));
        juce::Array<juce::var> notes;
        for (int n : { 36, 48, 55, 60, 64, 67, 71, 74 }) { juce::Array<juce::var> q { 0.0, 1000.0, n, 0.8 }; notes.add (q); }
        p.command ("addClip", args ({ { "track", r["id"] }, { "start", 0 }, { "len", 1000 }, { "notes", notes } }));
        p.command ("gene", args ({ { "id", r["id"] }, { "key", "o1u" }, { "v", 1.0 } }));
        p.command ("track", args ({ { "id", r["id"] }, { "vol", 0.4 } }));
    }
    p.command ("transport", args ({ { "loop", false } }));
}

struct Result { std::vector<double> us; int silent = 0, late = 0; };

static Result realtime (StudioProcessor& p, int block, double secs, bool edit)
{
    Result r;
    const int blocks = (int) (secs * 48000 / block);
    const double budget = block / 48000.0 * 1e6;
    r.us.reserve ((size_t) blocks);
    std::atomic<bool> done { false };
    std::thread audio ([&]
    {
        juce::AudioBuffer<float> buf (2, block); juce::MidiBuffer m;
        const auto t0 = Clock::now();
        for (int b = 0; b < blocks; ++b)
        {
            while (usSince (t0) < b * budget) {}
            const auto s = Clock::now();
            m.clear(); p.processBlock (buf, m);
            const double u = usSince (s);
            r.us.push_back (u);
            if (u > budget) ++r.late;
            if (b * budget > 3e5 && buf.getMagnitude (0, block) == 0.0f) ++r.silent;
        }
        done = true;
    });
    const auto id = juce::String (p.project().tracks[0].id);
    for (int k = 0; ! done; ++k)
    {
        if (edit)
        {
            p.command ("track", args ({ { "id", id }, { "vol", 0.4 + 0.1 * std::sin (k * 0.1) }, { "live", true } }));
            p.command ("gene", args ({ { "id", id }, { "key", "f1c" }, { "v", 0.5 + 0.2 * std::sin (k * 0.07) }, { "live", true } }));
        }
        p.pumpMessages();
        juce::Thread::sleep (8);
    }
    audio.join();
    std::sort (r.us.begin(), r.us.end());
    return r;
}

static void show (const char* what, const Result& r, double budget)
{
    double sum = 0; for (double u : r.us) sum += u;
    std::printf ("%-34s Mittel %6.0f us  99%% %6.0f us  max %6.0f us  (Budget %.0f us)  stumme Bloecke %d  zu spaet %d von %zu\n", what,
                 sum / (double) r.us.size(), r.us[r.us.size() * 99 / 100], r.us.back(), budget, r.silent, r.late, r.us.size());
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const int block = argc > 1 ? std::atoi (argv[1]) : 64;
    const double secs = argc > 2 ? std::atof (argv[2]) : 5;
    const int tracks = argc > 3 ? std::atoi (argv[3]) : 8;
    const double budget = block / 48000.0 * 1e6;
    StudioProcessor p;
    p.prepareToPlay (48000, block);
    p.engine().setThreads (argc > 4 ? std::atoi (argv[4]) : st::Engine::defaultThreads());
    std::printf ("Rechen-Threads: %d\n", p.engine().threads() + 1);
    std::printf ("%d Spuren, Block %d\n", tracks, block);
    build (p, tracks);
    p.command ("play", {});
    show ("Wiedergabe", realtime (p, block, secs, false), budget);
    show ("Wiedergabe + Regler bewegen", realtime (p, block, secs, true), budget);

    // Speicher: Projekt mit einem großen Plugin-Zustand (4 MB), 100 Bedienschritte
    {
        StudioProcessor q; q.prepareToPlay (48000, block);
        q.command ("addTrack", args ({ { "inst", "synth" } }));
        q.project().tracks.back().pluginState = std::string ((size_t) 4 << 20, 'A');
        const double m0 = rssMB(); const auto t0 = Clock::now();
        for (int i = 0; i < 100; ++i) q.command ("transport", args ({ { "bpm", 100 + i } }));
        const double ms = usSince (t0) / 1e5;
        const auto msg = juce::JSON::toString (q.command ("project", {}), true).getNumBytesAsUTF8();
        std::printf ("100 Schritte mit 4-MB-Plugin: +%.0f MB, %.1f ms pro Schritt, Nachricht an die Oberflaeche %.2f MB\n", rssMB() - m0, ms, (double) msg / 1e6);
    }
    return 0;
}
