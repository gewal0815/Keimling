// Entwickler-Werkzeug: das echte Studio-Modell ohne JUCE-Fenster, über stdin/stdout gesteuert.
// Damit läuft ui/studio.html in einem gewöhnlichen Browser gegen das richtige Backend (siehe studio-ui.test.cjs).
// Eingabe pro Zeile: {"id":1,"name":"addTrack","args":{...}}  ·  Ausgabe pro Zeile: {"id":1,"r":...}
#include "PluginProcessor.h"
#include "studio/StudioProcessor.h"
#include <atomic>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

juce::AudioProcessorEditor* StudioProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return nullptr; }

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    StudioProcessor p;
    p.prepareToPlay (48000, 512);

    std::mutex m; std::vector<std::string> in; std::atomic<bool> quit { false };
    std::thread reader ([&] { for (std::string l; std::getline (std::cin, l);) { const std::lock_guard<std::mutex> g (m); in.push_back (l); } quit = true; });
    std::thread audio ([&]
    {
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer midi;
        auto next = std::chrono::steady_clock::now();
        while (! quit) { midi.clear(); p.processBlock (b, midi); next += std::chrono::microseconds (10667); std::this_thread::sleep_until (next); }
    });
    while (! quit)
    {
        std::vector<std::string> todo;
        { const std::lock_guard<std::mutex> g (m); todo.swap (in); }
        for (auto& l : todo)
        {
            const auto q = juce::JSON::parse (juce::String::fromUTF8 (l.c_str()));
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", q["id"]); o->setProperty ("r", p.command (q["name"].toString(), q["args"]));
            std::cout << juce::JSON::toString (juce::var (o), true).toStdString() << "\n" << std::flush;
        }
        juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
    }
    reader.join(); audio.join();
    return 0;
}
