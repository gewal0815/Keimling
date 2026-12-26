#include "Gentle.h"

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <cerrno>
 #include <csignal>
 #include <sys/resource.h>
 #include <unistd.h>
 #if JUCE_MAC
  #include <pthread/qos.h>
 #endif
 #if JUCE_LINUX
  #include <sched.h>
  #include <sys/syscall.h>
 #endif
#endif

namespace song
{
using juce::String;

// One core in four stays free, at most four.
static int freeCores (int cores) { return cores < 2 ? 0 : std::clamp ((cores + 3) / 4, 1, 4); }

int workers()
{
    static const int n = [] { const int c = std::max (1, juce::SystemStats::getNumPhysicalCpus()); return std::min (16, c - freeCores (c)); }();
    return n;
}

void gentleThread()
{
   #if JUCE_WINDOWS
    SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
   #elif JUCE_LINUX
    setpriority (PRIO_PROCESS, id_t (syscall (SYS_gettid)), 10);
   #elif JUCE_MAC
    pthread_set_qos_class_self_np (QOS_CLASS_UTILITY, 0);
   #endif
}

// The whole process steps back, with the threads that OpenVINO starts.
static void gentleProcess()
{
   #if JUCE_WINDOWS
    SetPriorityClass (GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    // When memory gets short, Windows takes it from here first and not from the music.
    using SetInfoFn = BOOL (WINAPI*) (HANDLE, int, LPVOID, DWORD);
    if (auto f = reinterpret_cast<SetInfoFn> (reinterpret_cast<void*> (GetProcAddress (GetModuleHandleW (L"kernel32.dll"), "SetProcessInformation"))))
    {
        ULONG low = 2;                                                       // MEMORY_PRIORITY_LOW
        f (GetCurrentProcess(), 0 /* ProcessMemoryPriority */, &low, sizeof (low));
    }
    // Keep off the first cores: Windows serves the drivers there, USB audio too.
    DWORD bytes = 0;
    GetLogicalProcessorInformation (nullptr, &bytes);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> all (bytes / sizeof (SYSTEM_LOGICAL_PROCESSOR_INFORMATION) + 1);
    bytes = DWORD (all.size() * sizeof (SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    DWORD_PTR mine = 0, whole = 0;
    if (GetLogicalProcessorInformation (all.data(), &bytes) && GetProcessAffinityMask (GetCurrentProcess(), &mine, &whole))
    {
        std::vector<DWORD_PTR> cores;
        for (size_t i = 0; i < bytes / sizeof (SYSTEM_LOGICAL_PROCESSOR_INFORMATION); ++i)
            if (all[i].Relationship == RelationProcessorCore) cores.push_back (all[i].ProcessorMask);
        std::sort (cores.begin(), cores.end(), [] (auto a, auto b) { return (a & (~a + 1)) < (b & (~b + 1)); });
        DWORD_PTR use = 0;
        for (size_t i = size_t (freeCores (int (cores.size()))); i < cores.size(); ++i) use |= cores[i];
        if ((use & mine) != 0) SetProcessAffinityMask (GetCurrentProcess(), use & mine);
    }
   #else
    setpriority (PRIO_PROCESS, 0, 10);
    #if JUCE_LINUX
    cpu_set_t set;
    if (sched_getaffinity (0, sizeof (set), &set) == 0)
    {
        int leave = freeCores (CPU_COUNT (&set));
        for (int i = 0; i < CPU_SETSIZE && leave > 0; ++i) if (CPU_ISSET (i, &set)) { CPU_CLR (i, &set); --leave; }
        sched_setaffinity (0, sizeof (set), &set);
    }
    #endif
   #endif
}

// ---------------------------------------------------------------------------
static juce::File& helperFile() { static juce::File f; return f; }
void setHelper (const juce::File& f) { helperFile() = f; }
juce::File helper() { return helperFile(); }

// One line to the program that started this one. Fails when that program is gone.
static bool tell (const String& line)
{
    const auto s = (line.replaceCharacters ("\r\n", "  ") + "\n").toStdString();
   #if JUCE_WINDOWS
    DWORD n = 0;
    return WriteFile (GetStdHandle (STD_OUTPUT_HANDLE), s.data(), DWORD (s.size()), &n, nullptr) && n == s.size();
   #else
    size_t at = 0;
    while (at < s.size())
    {
        const auto n = write (STDOUT_FILENO, s.data() + at, s.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += size_t (n);
    }
    return true;
   #endif
}

bool runAsHelper (const juce::StringArray& args)
{
    if (args.isEmpty() || args[0] != kHelperFlag) return false;
   #if ! JUCE_WINDOWS
    std::signal (SIGPIPE, SIG_IGN);
   #endif
    gentleProcess();
    juce::Array<juce::File> files;
    for (int i = 1; i < args.size(); ++i) if (juce::File::isAbsolutePath (args[i])) files.add (juce::File (args[i]));

    Import import;
    import.start (files, true);
    for (;;)
    {
        const auto s = import.state();
        // Several times a second, also without news: this is how the helper notices that the app has been closed.
        const bool heard = tell ("lied:" + String (s.busy ? "part" : s.error.isNotEmpty() ? "error" : "done") + ":"
                                 + (s.busy ? s.what + ":" + String (s.part, 4) : s.error.isNotEmpty() ? s.error : s.uuid));
        if (! heard) std::_Exit (1);
        if (! s.busy) return true;
        juce::Thread::sleep (150);
    }
}
} // namespace song
