// The AI that listens. Keimling renders what the layers play right now, measures it and
// sends sound, measurements, DNA and settings to a model that understands audio. Jev
// checks its analysis against the measurements. Then Grow makes the new sounds.
#pragma once

#include "Ai.h"
#include "Grow.h"

#include <keimling/Sequencer.h>

namespace ai {

// Everything that makes the sound at this moment. Filled on the message thread.
struct Scene
{
    km::Genome dna {};                             // the seed
    std::array<km::Genome, 3> sound {};            // bass, pad, arpeggio as they play, stage and macros included
    std::array<juce::String, 3> source;            // where each comes from, in English
    std::array<float, 3> gain { 1, 1, 1 };         // level faders, 0 = silenced
    std::array<bool, 3> grow { true, true, true }; // which layers get a new sound
    std::vector<keimling::PlayNote> notes;         // of the current stage
    struct More { int part; km::Genome sound; float gain; const char* name; };
    std::vector<More> more;                        // harmony, melody, second arpeggio: heard in the mix only
    bool kick = false;
    double loopBeats = 16.0, bpm = 120.0;
    float reverb = 0.0f, reverbSize = 0.5f;
    int transpose = 0;
    juce::String macros;                           // "Schmutz 40 %", empty = none in use
};

struct Rendered { std::array<std::vector<float>, 3> layer; std::vector<float> mix; int rate = 24000; };  // mono
Rendered render (const Scene&, float seconds, const std::function<bool()>& cancelled);
juce::String wavBase64 (const std::vector<float>& mono, int rate);

// What the model says after listening.
struct Analysis
{
    juce::String summary;                          // for the user, in German
    std::array<juce::String, 3> heard, issue;
    std::array<km::Character, 3> target {};
};
juce::String factsText (const Scene&, const keimling::Seed&, const Rendered&);   // measurements, DNA, settings
juce::String listenBody (const Scene&, const Rendered&, const juce::String& facts, int direction, uint64_t dice);
bool readAnalysis (const juce::var&, Analysis&, juce::String& why);
juce::String jevEarBody (const Scene&, const juce::String& facts, const Analysis&);
double jevEarScore (const juce::var& answer);      // 0..1, below 0 = no usable answer

// Ten numbers 0..10 per layer, also used by "Gene würfeln".
juce::var characterSchema();
const char* traitHelp();                           // what the numbers mean
const char* mood (uint64_t dice);                  // a word that sends the model somewhere else each time
bool readCharacter (const juce::var&, km::Character&);

} // namespace ai
