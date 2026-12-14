// Keimling editor: slot bank, seed name/UUID, stages, bar selector, randomise,
// save/load by UUID, stage settings and the 24 genes. Plain JUCE widgets.
#pragma once

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

// Shows the chords of the loop as blocks with a moving playhead.
class LoopView : public juce::Component {
public:
    explicit LoopView(KeimlingProcessor& p) : proc_(p) {}
    void paint(juce::Graphics& g) override;

private:
    KeimlingProcessor& proc_;
};

class KeimlingEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit KeimlingEditor(KeimlingProcessor&);
    ~KeimlingEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob {
        juce::Slider slider{juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow};
        juce::Label label;
    };

    void timerCallback() override;
    void refreshFromSeed();
    void refreshStoreList();
    void setupKnob(Knob& k, const juce::String& name, double lo, double hi, double step);
    void setStatus(const juce::String& s) { status_.setText(s, juce::dontSendNotification); }

    KeimlingProcessor& proc_;
    int lastVersion_ = -1;
    int lastSlot_ = -1;

    // Header
    juce::Label title_;
    std::array<juce::TextButton, keimling::kNumSeedSlots> slotButtons_;
    juce::ToggleButton playButton_{"Eigener Takt"};
    juce::ToggleButton synthButton_{"Interner Klang"};
    juce::Slider tempo_{juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight};
    juce::Slider gain_{juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight};
    juce::Label tempoLabel_, gainLabel_;
    std::unique_ptr<ButtonAttachment> playAtt_, synthAtt_;
    std::unique_ptr<SliderAttachment> tempoAtt_, gainAtt_;

    // Seed
    juce::Label nameLabel_, strainLabel_, uuid_;
    juce::TextEditor name_, strain_;

    // Stages
    std::array<juce::TextButton, keimling::kNumStages> stageButtons_;
    juce::ToggleButton autoAdvance_{"Phasen automatisch"};
    juce::ToggleButton loopStages_{"Phasen wiederholen"};
    juce::Label stageInfo_;

    // Arrangement
    juce::Label barsLabel_;
    juce::Slider bars_{juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight};
    juce::TextButton randomise_{"Neue Variation"};
    juce::TextButton randomGenes_{juce::String::fromUTF8("Gene würfeln")};
    juce::TextButton resetBase_{"Basiswerte"};

    // Store
    juce::TextButton save_{"Speichern"};
    juce::TextButton duplicate_{"Als Kopie"};
    juce::ComboBox stored_;
    juce::TextButton load_{"Laden"};
    juce::TextButton refresh_{"Liste"};
    juce::TextButton openFolder_{"Ordner"};
    juce::Label status_;
    std::vector<keimling::SeedInfo> storedList_;

    // Stage settings (edit the stage that is playing)
    juce::Label stageSettingsTitle_;
    Knob lengthBars_, density_, velocity_, octave_, swing_, mutation_, attack_, release_, brightness_, complexity_;

    // Genes
    juce::Label genesTitle_;
    std::array<juce::Slider, keimling::kNumGenes> genes_;
    std::array<juce::Label, keimling::kNumGenes> geneLabels_;

    LoopView loopView_;
    juce::TooltipWindow tooltip_{this, 400};
    juce::Random rng_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeimlingEditor)
};
