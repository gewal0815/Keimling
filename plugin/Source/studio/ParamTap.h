#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

namespace st
{
// Lauscht an einem Instrument oder Effekt, welche Parameter in seiner eigenen Ansicht bewegt werden,
// damit sie sich als Automation schreiben lassen. Nur Bewegungen zwischen Anfassen und Loslassen zählen:
// Werte, die Automation oder Regler des Arrangements setzen, laufen so nicht im Kreis.
// Muss vor dem Prozessor zerstört werden (in den Laufzeitobjekten nach ihm deklarieren).
class ParamTap : private juce::AudioProcessorListener
{
public:
    enum Kind { Begin, Move, End };
    struct Event { Kind kind; int param; float value; };

    explicit ParamTap (juce::AudioProcessor& p) : proc (p) { proc.addListener (this); }
    ~ParamTap() override { proc.removeListener (this); }

    std::vector<Event> take()        // Message-Thread
    {
        std::vector<Event> out;
        const std::lock_guard<std::mutex> l (mutex);
        out.swap (events);
        return out;
    }

private:
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChanged (juce::AudioProcessor*, int i, float v) override
    {
        if (held.load() == 0) return;                  // häufigster Fall, auch im Audio-Thread ohne Sperre
        const std::lock_guard<std::mutex> l (mutex);
        if (std::find (touched.begin(), touched.end(), i) == touched.end()) return;
        if (! events.empty() && events.back().kind == Move && events.back().param == i) events.back().value = v;
        else events.push_back ({ Move, i, v });
    }
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int i) override
    {
        const std::lock_guard<std::mutex> l (mutex);
        touched.push_back (i); held.store ((int) touched.size()); events.push_back ({ Begin, i, 0 });
    }
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int i) override
    {
        const std::lock_guard<std::mutex> l (mutex);
        touched.erase (std::remove (touched.begin(), touched.end(), i), touched.end());
        held.store ((int) touched.size()); events.push_back ({ End, i, 0 });
    }

    juce::AudioProcessor& proc;
    std::mutex mutex;
    std::vector<Event> events;
    std::vector<int> touched;
    std::atomic<int> held { 0 };
};
} // namespace st
