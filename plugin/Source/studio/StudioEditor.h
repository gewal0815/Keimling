#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "StudioProcessor.h"
#include <map>

// Eine App: oben die Umschaltung Keimling / Arrangement. „Keimling“ zeigt die gewohnte
// Keimling-Oberfläche der gewählten Keimling-Spur, „Arrangement“ das Arrangement (Web-Oberfläche).
class StudioEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit StudioEditor (StudioProcessor&);
    ~StudioEditor() override;
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    juce::var pack (const juce::var&);
    void showKeimling (const juce::String& trackId);
    void showArrangement();
    void refreshTrackBox();

    StudioProcessor& proc;
    std::map<int, juce::String> chunks;
    int nextChunk = 1;
    juce::TextButton bKeim { "Keimling" }, bArr { "Arrangement" }, bAdd { "+ Keimling-Spur" }, bAudio;
    juce::ComboBox trackBox;
    juce::Label info;
    juce::WebBrowserComponent web;
    std::unique_ptr<juce::AudioProcessorEditor> keimEditor;
    juce::AudioProcessor* keimProc = nullptr;
    juce::String keimTrack;
    juce::StringArray lastIds;
    bool keimMode = true;
    int audioTick = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioEditor)
};
