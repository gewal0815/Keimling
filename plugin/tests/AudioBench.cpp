// Misst den Audio-Weg ohne Audiogerät: Aussetzer beim Bedienen, Rechenzeit pro Block, Speicher.
//   AudioBench [Blockgröße] [Sekunden] [Spuren] [Helfer-Threads]
//   AudioBench bedienen [Blockgröße] [Sekunden] [Spuren]   Keimling-Spuren spielen, während alles bedient wird: wartet der Audio-Thread?
//   AudioBench keimlinge [Blockgröße] [Sekunden]      jeder Werks-Keimling allein: Rechenzeit je Block
//   AudioBench trennung Lied.wav [Blockgröße] [Spuren] [hier]   Keimling-Spuren spielen, während ein Lied getrennt wird; „hier“: im selben Prozess
#include "studio/StudioProcessor.h"
#include "studio/RtPool.h"
#include "song/Gentle.h"
#include "Presets.h"
#include "PluginProcessor.h"
#include "Factory.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif
#if JUCE_LINUX
 #include <pthread.h>
 #include <sys/resource.h>
#endif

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

// Jeder Werks-Keimling spielt seine eigenen Akkorde. Zweimal gerechnet und je Block der kleinere Wert genommen:
// so bleiben nur Spitzen übrig, die der Klang selbst verursacht, keine Unterbrechungen durch das System.
static void keimlinge (int block, double secs)
{
    const auto& all = km::factorySeeds();
    const int blocks = (int) (secs * 48000 / block);
    const double budget = block / 48000.0 * 1e6;
    std::vector<std::pair<double, std::string>> list;
    double sumMean = 0, worst = 0;
    for (size_t k = 0; k < all.size(); ++k)
    {
        std::vector<double> us ((size_t) blocks, 1e9);
        for (int pass = 0; pass < 2; ++pass)
        {
            KeimlingProcessor p;
            p.setPlayConfigDetails (0, 2, 48000, block); p.prepareToPlay (48000, block);
            p.command ("h.factory", args ({ { "i", (int) k }, { "k", (int) k }, { "v", (int) k } }));
            p.command ("h.transport", args ({ { "on", true }, { "play", true }, { "v", 1 } }));
            if (auto* x = p.params.getParameter ("play")) x->setValueNotifyingHost (1.0f);
            juce::AudioBuffer<float> buf (2, block); juce::MidiBuffer m;
            for (int b = 0; b < blocks; ++b)
            {
                m.clear();
                const auto t = Clock::now(); p.processBlock (buf, m); us[(size_t) b] = std::min (us[(size_t) b], usSince (t));
            }
        }
        double sum = 0; for (double u : us) sum += u;
        std::sort (us.begin(), us.end());
        sumMean += sum / blocks; worst = std::max (worst, us.back());
        char line[200];
        std::snprintf (line, sizeof line, "%-24s Mittel %5.0f us  99%% %5.0f us  max %5.0f us  (%3.0f %% des Blocks)", all[k].name, sum / blocks, us[us.size() * 99 / 100], us.back(), 100 * us.back() / budget);
        list.push_back ({ us[us.size() * 99 / 100], line });
    }
    std::sort (list.rbegin(), list.rend());
    for (auto& l : list) std::puts (l.second.c_str());
    std::printf ("%d Keimlinge, Mittel %.0f us, hoechster Block %.0f us von %.0f us\n", (int) all.size(), sumMean / (double) all.size(), worst, budget);
}

// Was der Audio-Thread in einem Block erlebt: Uhrzeit, eigene Rechenzeit, Warten auf Locks, neue Speicherseiten
struct Usage { double cpu = 0; long waits = 0, faults = 0; };
static Usage usage()
{
   #if JUCE_LINUX
    rusage u {}; getrusage (RUSAGE_THREAD, &u);
    timespec t {}; clock_gettime (CLOCK_THREAD_CPUTIME_ID, &t);
    return { (double) t.tv_sec * 1e6 + (double) t.tv_nsec / 1e3, u.ru_nvcsw, u.ru_minflt };
   #else
    return {};
   #endif
}

static void operate (int block, double secs, int tracks)
{
    StudioProcessor p; p.prepareToPlay (48000, block); p.engine().setThreads (st::Engine::defaultThreads());
    p.command ("new", {});
    juce::StringArray ids;
    for (int i = 0; i < tracks; ++i) ids.add (p.command ("addTrack", args ({ { "inst", "keimling" } }))["id"].toString());
    p.command ("play", {});
    const char* const names[] = { "nur spielen", "tick + project", "Regler", "Keimling: neue Akkorde", "Keimling: Werks-Keimling", "Spur anlegen/loeschen", "Undo/Redo", "Keimling: Zustand lesen" };
    for (int what = 0; what < 8; ++what)
    {
        std::atomic<bool> done { false };
        int late = 0; long waits = 0, faults = 0; double wall = 0, cpu = 0;
        std::thread audio ([&]
        {
            juce::AudioBuffer<float> buf (2, block); juce::MidiBuffer m; m.ensureSize (4096);
            const double budget = block / 48000.0 * 1e6;
            p.processBlock (buf, m);
            const auto t0 = Clock::now();
            for (int b = 0; b * budget < secs * 1e6; ++b)
            {
                while (usSince (t0) < b * budget) {}
                m.clear();
                const auto a0 = usage(); const auto t = Clock::now();
                p.processBlock (buf, m);
                const double w = usSince (t); const auto a1 = usage();
                wall = std::max (wall, w); cpu = std::max (cpu, a1.cpu - a0.cpu); waits += a1.waits - a0.waits; faults += a1.faults - a0.faults;
                late += w > budget;
            }
            done = true;
        });
        for (int k = 0; ! done; ++k)
        {
            auto* key = dynamic_cast<KeimlingProcessor*> (p.instrumentOf (ids[k % tracks]));
            if (what == 1) { p.command ("tick", {}); if (k % 4 == 0) p.command ("project", {}); }
            if (what == 2 && key) if (auto* x = key->params.getParameter (k % 2 ? "macro1" : "density")) x->setValueNotifyingHost ((float) (k % 50) / 50.0f);
            if (what == 3 && key && k % 10 == 0) key->command ("h.variation", {});
            if (what == 4 && key && k % 10 == 0) key->command ("h.factory", args ({ { "i", (k / 10) % 40 } }));
            if (what == 5 && k % 10 == 0) p.command ("addTrack", args ({ { "inst", "keimling" } }));
            if (what == 5 && k % 10 == 5) p.command ("delTrack", args ({ { "id", juce::String (p.project().tracks.back().id) } }));
            if (what == 6 && k % 10 == 0) p.command (k % 20 ? "redo" : "undo", {});
            if (what == 7 && key) { juce::MemoryBlock mb; key->getStateInformation (mb); key->command ("h.state", {}); }
            juce::MessageManager::getInstance()->runDispatchLoopUntil (5);      // Timer von Studio und Keimling laufen wie in der App
        }
        audio.join();
        std::printf ("%-26s laengster Block %6.0f us, davon eigene Rechenzeit hoechstens %5.0f us  zu spaet %d  gewartet %ld  Speicherseiten %ld\n", names[what], wall, cpu, late, waits, faults);
    }
}

// Der Audio-Thread im Takt eines Geräts, mit dessen Vorrang.
struct Pace { std::vector<double> us; int blocks = 0, drops = 0, slow = 0; double lateWake = 0; };
static void paced (StudioProcessor& p, int block, const std::atomic<bool>& stop, Pace& r)
{
    st::boostAudioThread();
   #if JUCE_LINUX
    sched_param prio {}; prio.sched_priority = 70;                     // wie ein ASIO- oder CoreAudio-Thread, geht nur mit den Rechten dazu
    if (pthread_setschedparam (pthread_self(), SCHED_FIFO, &prio) != 0) std::puts ("(ohne Echtzeit-Vorrang)");
   #endif
    juce::AudioBuffer<float> buf (2, block); juce::MidiBuffer m; m.ensureSize (4096);
    const double budget = block / 48000.0 * 1e6;
    r.us.reserve (1 << 22);
   #if JUCE_WINDOWS
    const HANDLE timer = CreateWaitableTimerExW (nullptr, nullptr, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
   #endif
    const auto t0 = Clock::now();
    double due = 0;
    while (! stop)
    {
        due += budget;
       #if JUCE_WINDOWS
        // Wartend, nicht drehend: einem Thread, der einen Kern ganz belegt, nimmt Windows den Audio-Vorrang wieder weg
        if (const double wait = due - usSince (t0); wait > 0 && timer != nullptr)
        {
            LARGE_INTEGER at; at.QuadPart = -(LONGLONG) (wait * 10);
            if (SetWaitableTimer (timer, &at, 0, nullptr, nullptr, FALSE)) WaitForSingleObject (timer, 1000);
        }
       #else
        std::this_thread::sleep_until (t0 + std::chrono::nanoseconds ((juce::int64) (due * 1000)));
       #endif
        const double start = usSince (t0);
        m.clear(); p.processBlock (buf, m);
        const double end = usSince (t0);
        r.us.push_back (end - start); r.lateWake = std::max (r.lateWake, start - due); ++r.blocks;
        r.slow += end - start > budget;
        if (end - due > 2 * budget) { ++r.drops; due = end; }            // zwei Blöcke Luft: so genau wecken nur Audiotreiber
    }
   #if JUCE_WINDOWS
    if (timer != nullptr) CloseHandle (timer);
   #endif
}

static int whileSeparating (const juce::File& song, int block, int tracks, bool here)
{
    StudioProcessor p; p.prepareToPlay (48000, block); p.engine().setThreads (st::Engine::defaultThreads());
    p.command ("new", {});
    for (int i = 0; i < tracks; ++i) p.command ("addTrack", args ({ { "inst", "keimling" } }));
    p.command ("play", {});
    if (! here) song::setHelper (juce::File::getSpecialLocation (juce::File::currentExecutableFile));
    song::Import import;
    int bad = 0;
    for (const bool split : { false, true })
    {
        std::atomic<bool> stop { false };
        Pace r;
        if (split) import.start ({ song });
        std::thread audio ([&] { paced (p, block, stop, r); });
        const auto t0 = Clock::now();
        while (split ? import.state().busy : usSince (t0) < 15e6) { p.command ("tick", {}); juce::MessageManager::getInstance()->runDispatchLoopUntil (15); }
        stop = true; audio.join();
        std::sort (r.us.begin(), r.us.end());
        double sum = 0; for (double u : r.us) sum += u;
        const auto at = [&r] (double q) { return r.us[(size_t) ((double) (r.us.size() - 1) * q)]; };
        std::printf ("%-18s %6.1f s  Auslastung %4.1f %%  Block Mittel %4.0f us  99,9%% %5.0f us  max %6.0f us  spaet geweckt max %6.0f us  zu lang gerechnet %d  zu spaet fertig %d von %d\n",
                     split ? "Lied wird getrennt" : "nur spielen", usSince (t0) / 1e6, sum / r.blocks / (block / 48000.0 * 1e6) * 100, sum / r.blocks, at (0.999), r.us.back(), r.lateWake, r.slow, r.drops, r.blocks);
        std::fflush (stdout);
        if (split) bad = r.drops;
    }
    const auto s = import.state();
    std::printf ("Import: %s%s\n", s.error.isEmpty() ? "fertig " : "Fehler: ", s.error.isEmpty() ? s.uuid.toRawUTF8() : s.error.toRawUTF8());
    return bad;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::StringArray all;
    for (int i = 1; i < argc; ++i) all.add (juce::String::fromUTF8 (argv[i]));
    if (song::runAsHelper (all)) return 0;
    if (all[0] == "trennung")
    { whileSeparating (juce::File::getCurrentWorkingDirectory().getChildFile (all[1]), argc > 3 ? all[2].getIntValue() : 64, argc > 4 ? all[3].getIntValue() : 1, all.contains ("hier")); return 0; }
    if (argc > 1 && juce::String (argv[1]) == "bedienen")
    { operate (argc > 2 ? std::atoi (argv[2]) : 64, argc > 3 ? std::atof (argv[3]) : 4, argc > 4 ? std::atoi (argv[4]) : 3); return 0; }
    if (argc > 1 && juce::String (argv[1]) == "keimlinge")
    { keimlinge (argc > 2 ? std::atoi (argv[2]) : 64, argc > 3 ? std::atof (argv[3]) : 10); return 0; }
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
