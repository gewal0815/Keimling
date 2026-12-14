#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"

// Die Oberfläche ist eine eingebettete Web-Seite (ui/index.html).
// Sie ruft die Funktion "cmd" auf und bekommt Zustandsänderungen als Ereignis "state".
class KeimlingEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit KeimlingEditor (KeimlingProcessor&);
    void resized() override;

private:
    void timerCallback() override;
    static std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    KeimlingProcessor& proc;
    juce::WebBrowserComponent web;
    int lastSent = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeimlingEditor)
};
