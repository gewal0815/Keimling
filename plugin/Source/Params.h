// Host-Parameter des Keimling-Instruments.
//
// Reihenfolge nur hinten erweitern: das Arrangement speichert Automation nach Index.
//   0..7    ast, growth, play, tempo, slot, Pegel Bass/Pad/Arpeggio (wie bisher)
//   8..     Phase, Transponieren, Dichte, 8 Makros, Hall, Hallgröße, Tasten, Pegel Tasten, Bend-Bereich
//   danach  24 Harmonie-Gene (h0..h23) und alle Klang-Gene (g_<Kürzel>)
//   zuletzt stumm und solo für Bass, Pad, Arpeggio
//
// Die Gene sind in beide Richtungen mit dem aktiven Keimling verbunden: Automation
// ändert den Keimling, und Laden/Pflanzen/Mutieren bewegt die Parameter.
#pragma once
#include "Genes.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace km
{
inline constexpr int numMacros = 8;
inline constexpr int numHarmonyGenes = 24;

juce::AudioProcessorValueTreeState::ParameterLayout makeParameterLayout();
juce::String harmonyGeneName (int i);
juce::String harmonyGeneText (int i, float v);      // "D", "Moll", "Charleston", "62 %" ...
juce::String geneText (int gene, float v);          // "1.2 kHz", "35 ms", "Tiefpass" ...
inline juce::String macroId (int i)   { return "macro" + juce::String (i + 1); }
inline juce::String harmonyId (int i) { return "h" + juce::String (i); }
inline juce::String geneId (int i)    { return "g_" + juce::String (geneDefs()[(size_t) i].key); }
} // namespace km
