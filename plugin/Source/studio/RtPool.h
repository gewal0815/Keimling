#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>
#include <juce_audio_basics/juce_audio_basics.h>

namespace st
{
// Hebt den aufrufenden Thread auf Audio-Priorität (Windows: MMCSS „Pro Audio“). Einmal pro Thread rufen;
// ist er schon angemeldet, etwa durch den ASIO-Treiber, ändert sich nichts. Sonst überall ohne Wirkung.
bool boostAudioThread();
void prepareAudioBoost();           // vorher auf dem Message-Thread: lädt, was boostAudioThread braucht, und nimmt den Prozess vom Stromsparen aus

// Bisherige Rechenzeit des aufrufenden Threads, ohne Unterbrechungen durch das System. Einheit je nach System
// verschieden (Windows: Takte), daher nur für Verhältnisse gut.
double threadWork();

// Rechen-Threads für den Audio-Weg: verteilen die Spuren eines Blocks auf mehrere Kerne.
// run() wird nur vom Audio-Thread aufgerufen, sperrt nie und legt nichts an.
// Die Helfer warten nach einem Block kurz aktiv und legen sich dann schlafen.
class RtPool
{
public:
    using Job = void (*) (void* ctx, int index);
    RtPool();
    ~RtPool();
    void start (int helpers, double blockMs, const juce::AudioWorkgroup& group = {});     // nicht während run() aufrufen
    void stop();
    int size() const { return (int) workers.size(); }
    void run (Job job, void* ctx, int count);     // kehrt zurück, wenn alle Aufgaben fertig sind

private:
    struct Worker;
    bool takeOne();                               // eine Aufgabe holen und rechnen; false = keine mehr da
    void loop();
    std::vector<std::unique_ptr<Worker>> workers;
    std::atomic<uint64_t> ticket { 0 };           // obere 32 Bit: Runde, untere 32 Bit: nächste Aufgabe
    std::atomic<int> count { 0 }, finished { 0 };
    std::atomic<Job> job { nullptr };
    std::atomic<void*> ctx { nullptr };
    std::atomic<uint32_t> wake { 0 };
    std::atomic<int> sleeping { 0 };
    std::atomic<bool> quit { false };
    double periodMs = 5;
    juce::AudioWorkgroup workgroup;               // macOS: Helfer gehören zur Gruppe des Audiogeräts
};
} // namespace st
