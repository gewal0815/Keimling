#include "RtPool.h"
#include <chrono>
#include <thread>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif
#if JUCE_INTEL
 #include <immintrin.h>
#endif

namespace st
{
static inline void relax()
{
   #if JUCE_INTEL
    _mm_pause();
   #elif JUCE_ARM && ! JUCE_MSVC
    __asm__ __volatile__ ("yield");
   #endif
}

#if JUCE_WINDOWS
// Eigener std::thread: der Echtzeit-Thread von JUCE würde unter Windows den ganzen Prozess auf
// Echtzeit-Priorität heben und damit Maus, Treiber und Plugin-Fenster ausbremsen.
struct RtPool::Worker
{
    explicit Worker (RtPool& p, double) : th ([&p]
    {
        // MMCSS „Pro Audio“: dieselbe Klasse, die ASIO-Treiber und DAWs benutzen
        HMODULE avrt = LoadLibraryW (L"avrt.dll");
        using SetFn = HANDLE (WINAPI*) (LPCWSTR, LPDWORD);
        using RevertFn = BOOL (WINAPI*) (HANDLE);
        HANDLE task = nullptr;
        if (avrt)
        {
            DWORD idx = 0;
            if (auto f = reinterpret_cast<SetFn> (reinterpret_cast<void*> (GetProcAddress (avrt, "AvSetMmThreadCharacteristicsW"))))
                task = f (L"Pro Audio", &idx);
        }
        if (! task) SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        p.loop();
        if (task)
            if (auto f = reinterpret_cast<RevertFn> (reinterpret_cast<void*> (GetProcAddress (avrt, "AvRevertMmThreadCharacteristics"))))
                f (task);
        if (avrt) FreeLibrary (avrt);
    }) {}
    ~Worker() { th.join(); }
    std::thread th;
};
#else
struct RtPool::Worker : juce::Thread
{
    Worker (RtPool& p, double ms) : juce::Thread ("Keimling Audio"), pool (p)
    {
        if (! startRealtimeThread (RealtimeOptions {}.withPriority (8).withPeriodMs (ms).withMaximumProcessingTimeMs (ms * 0.8)))
            startThread (Priority::highest);
    }
    ~Worker() override { stopThread (2000); }
    void run() override { pool.loop(); }
    RtPool& pool;
};
#endif

RtPool::RtPool() = default;
RtPool::~RtPool() { stop(); }

void RtPool::start (int helpers, double blockMs, const juce::AudioWorkgroup& group)
{
    stop();
    quit.store (false);
    periodMs = blockMs; workgroup = group;
    for (int i = 0; i < helpers; ++i) workers.push_back (std::make_unique<Worker> (*this, blockMs));
}

void RtPool::stop()
{
    quit.store (true);
    wake.fetch_add (1); wake.notify_all();
    workers.clear();
}

bool RtPool::takeOne()
{
    auto t = ticket.load (std::memory_order_acquire);
    for (;;)
    {
        const auto next = (int) (uint32_t) t;
        if (next >= count.load (std::memory_order_relaxed)) return false;
        // Gelingt der Tausch, gehört die Aufgabe zur aktuellen Runde: sie kann nicht enden, bevor wir fertig sind.
        if (ticket.compare_exchange_weak (t, t + 1, std::memory_order_acq_rel, std::memory_order_acquire))
        {
            job.load (std::memory_order_relaxed) (ctx.load (std::memory_order_relaxed), next);
            finished.fetch_add (1, std::memory_order_acq_rel);
            return true;
        }
    }
}

void RtPool::run (Job j, void* c, int n)
{
    if (n <= 0) return;
    if (workers.empty() || n == 1) { for (int i = 0; i < n; ++i) j (c, i); return; }

    // Alte Runde ist abgeschlossen (finished == count), niemand liest mehr job/ctx.
    // Erst die Ausgabe schließen, dann die Felder setzen, dann die neue Runde öffnen.
    const auto round = (ticket.load (std::memory_order_relaxed) >> 32) + 1;
    ticket.store ((round << 32) | 0x7fffffffu, std::memory_order_seq_cst);
    job.store (j, std::memory_order_relaxed); ctx.store (c, std::memory_order_relaxed);
    finished.store (0, std::memory_order_relaxed);
    count.store (n, std::memory_order_release);
    ticket.store ((round + 1) << 32, std::memory_order_seq_cst);
    wake.fetch_add (1, std::memory_order_seq_cst);
    if (sleeping.load (std::memory_order_seq_cst) > 0) wake.notify_all();

    while (takeOne()) {}
    while (finished.load (std::memory_order_acquire) < n) relax();
}

void RtPool::loop()
{
    juce::ScopedNoDenormals nd;
    juce::WorkgroupToken token;
    workgroup.join (token);
    const auto spin = std::chrono::microseconds ((int) std::min (150.0, periodMs * 100.0));   // höchstens 10 % eines Blocks
    auto seen = wake.load();
    while (! quit.load (std::memory_order_acquire))
    {
        while (takeOne()) {}
        const auto until = std::chrono::steady_clock::now() + spin;
        auto now = wake.load (std::memory_order_acquire);
        while (now == seen && std::chrono::steady_clock::now() < until)
        {
            for (int i = 0; i < 16; ++i) relax();
            now = wake.load (std::memory_order_acquire);
        }
        if (now == seen)
        {
            sleeping.fetch_add (1, std::memory_order_seq_cst);
            wake.wait (seen, std::memory_order_seq_cst);
            sleeping.fetch_sub (1, std::memory_order_seq_cst);
            now = wake.load (std::memory_order_acquire);
        }
        seen = now;
    }
}
} // namespace st
