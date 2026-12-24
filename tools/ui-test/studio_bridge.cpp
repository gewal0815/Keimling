// Entwickler-Werkzeug: das echte Studio-Modell ohne JUCE-Fenster, über stdin/stdout gesteuert.
// Damit läuft ui/studio.html in einem gewöhnlichen Browser gegen das richtige Backend (siehe studio-ui.test.cjs).
// Eingabe pro Zeile: {"id":1,"name":"addTrack","args":{...}}  ·  Ausgabe pro Zeile: {"id":1,"r":...}
#include "PluginProcessor.h"
#include "studio/StudioProcessor.h"
#include <atomic>
#include <cmath>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

juce::AudioProcessorEditor* StudioProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return nullptr; }

// "keimling": nur das Instrument, für ui/index.html (siehe keimling-ui.test.cjs). Klingt nicht, rechnet aber in Echtzeit.
static int instrument()
{
    KeimlingProcessor p;
    p.setPlayConfigDetails (0, 2, 48000, 512);
    p.prepareToPlay (48000, 512);
    std::mutex m; std::vector<std::string> in; std::atomic<bool> quit { false };
    std::atomic<float> level { 0 };
    std::thread reader ([&] { for (std::string l; std::getline (std::cin, l);) { const std::lock_guard<std::mutex> g (m); in.push_back (l); } quit = true; });
    std::thread audio ([&]
    {
        juce::AudioBuffer<float> b (2, 512);
        auto next = std::chrono::steady_clock::now();
        while (! quit) { juce::MidiBuffer midi; p.processBlock (b, midi); level = std::max (level.load() * 0.98f, b.getMagnitude (0, 512)); next += std::chrono::microseconds (10667); std::this_thread::sleep_until (next); }
    });
    while (! quit)
    {
        std::vector<std::string> todo;
        { const std::lock_guard<std::mutex> g (m); todo.swap (in); }
        for (auto& l : todo)
        {
            const auto q = juce::JSON::parse (juce::String::fromUTF8 (l.c_str()));
            const auto name = q["name"].toString();
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", q["id"]);
            if (name == "tick")
            {
                auto* t = new juce::DynamicObject();
                t->setProperty ("v", p.stateVersion()); t->setProperty ("h", p.harmonyVersion()); t->setProperty ("pos", p.positionVar()); t->setProperty ("level", level.load());
                o->setProperty ("r", juce::var (t));
            }
            else o->setProperty ("r", p.command (name, q["args"]));
            std::cout << juce::JSON::toString (juce::var (o), true).toStdString() << "\n" << std::flush;
        }
        juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
    }
    reader.join(); audio.join();
    return 0;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc > 1 && juce::String (argv[1]) == "keimling") return instrument();
    StudioProcessor p;
    p.prepareToPlay (48000, 512);
    p.audioStatus = []      // nachgebautes Audiogerät mit zwei Eingängen (leiser Sinus), damit sich Aufnahmen testen lassen
    {
        auto* o = new juce::DynamicObject(); juce::Array<juce::var> ins { "Test 1", "Test 2" };
        o->setProperty ("type", "Test"); o->setProperty ("dev", "Testgerät"); o->setProperty ("in", ins); o->setProperty ("ms", 0);
        return juce::var (o);
    };

    std::mutex m; std::vector<std::string> in; std::atomic<bool> quit { false };
    std::thread reader ([&] { for (std::string l; std::getline (std::cin, l);) { const std::lock_guard<std::mutex> g (m); in.push_back (l); } quit = true; });
    std::thread audio ([&]
    {
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer midi; std::vector<float> in1 (512); const float* chans[2] = { in1.data(), in1.data() }; long n = 0;
        auto next = std::chrono::steady_clock::now();
        while (! quit) { midi.clear(); for (auto& x : in1) { x = 0.3f * (float) (std::sin (n * 0.03) * std::abs (std::sin (n * 0.0001))); ++n; } p.engine().setLiveInput (chans, 2); p.processBlock (b, midi); next += std::chrono::microseconds (10667); std::this_thread::sleep_until (next); }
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
