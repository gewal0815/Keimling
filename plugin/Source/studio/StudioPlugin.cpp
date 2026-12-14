#include "StudioEditor.h"

juce::AudioProcessorEditor* StudioProcessor::createEditor() { return new StudioEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StudioProcessor(); }
