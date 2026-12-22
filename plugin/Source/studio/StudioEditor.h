#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "StudioProcessor.h"
#include <map>

// Hauptfenster: das Arrangement (Web-Oberfläche ui/studio.html). Keimling und fremde Plugins
// öffnen sich über die e-Knöpfe als eigene Fenster (PluginHost::openEditor), wie in Cubase.
class StudioEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit StudioEditor (StudioProcessor&);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    juce::var pack (const juce::var&);

    StudioProcessor& proc;
    std::map<int, juce::String> chunks;
    int nextChunk = 1;
    juce::WebBrowserComponent web;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioEditor)
};
