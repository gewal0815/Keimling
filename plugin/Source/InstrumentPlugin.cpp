#include "PluginProcessor.h"

// Einstieg für "Keimling Instrument": nur das Instrument, ohne Arrangement.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KeimlingProcessor(); }
