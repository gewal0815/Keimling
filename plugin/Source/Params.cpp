#include "Params.h"
#include "Instruments.h"
#include <keimling/seed/SeedBank.h>

namespace km
{
static juce::String u8 (const char* s) { return juce::String::fromUTF8 (s); }
static juce::String percent (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; }
static juce::String sign (float v) { return v > 0 ? "+" : ""; }

juce::String harmonyGeneName (int i)
{
    static const char* n[numHarmonyGenes] = {
        "Tonart", "Skala", "Komplexität", "Spannung", "Lage", "Harmonie-Rhythmus", "Wiederholung", "Bass-Aktivität",
        "Pad-Anteil", "Arpeggio-Anteil", "Arpeggio-Tempo", "Arpeggio-Richtung", "Dynamik", "Humanize", "Energiebogen",
        "Spannweite", "Pad-Rhythmus", "Strum", "Bass-Stil", "Arpeggio-Oktaven", "Arpeggio-Länge", "Arpeggio-Muster",
        "Schlussakkord", "Bass-Oktave" };
    return u8 (n[(size_t) juce::jlimit (0, numHarmonyGenes - 1, i)]);
}

juce::String harmonyGeneText (int i, float v)
{
    using namespace keimling;
    auto pick = [v] (std::initializer_list<const char*> names)
    { return u8 (*(names.begin() + detail::geneIndex (v, (int) names.size()))); };
    switch (i)
    {
        case gene::Key:            return pitchClassName (detail::geneIndex (v, 12));
        case gene::Scale:          return pick ({ "Dur", "Moll", "Harmonisch Moll", "Dorisch", "Phrygisch", "Lydisch", "Mixolydisch" });
        case gene::Complexity:     return pick ({ "Dreiklänge", "Sus und 6", "Septakkorde", "Nonen" });
        case gene::HarmonicRhythm: return v > 0.7f ? "2 Akkorde pro Takt" : "1 Akkord pro Takt";
        case gene::BassActivity:   return pick ({ "Gehalten", "Viertel", "Grundton und Quinte" });
        case gene::ArpRate:        return pick ({ "Achtel", "Sechzehntel", "Triolen" });
        case gene::ArpDirection:   return pick ({ "Auf", "Ab", "Auf und ab", "Zufall" });
        case gene::PadRhythm:      return pick ({ "Offbeat", "Viertel", "Achtel", "Gehalten", "Halbe", "Charleston", "3-3-2" });
        case gene::Strum:          return std::abs (v - 0.5f) < 0.04f ? u8 ("Zusammen") : (v < 0.5f ? u8 ("Von unten ") : u8 ("Von oben ")) + percent (std::abs (v - 0.5f) * 2.0f);
        case gene::BassStyle:      return pick ({ "Offbeat", "Oktaven", "Schlicht", "Walking", "3-3-2" });
        case gene::ArpOctaves:     return pick ({ "Tief", "Eine Oktave", "Zwei Oktaven" });
        case gene::ArpPattern:     return pick ({ "5 aus 8", "Jeder Schritt", "3-3-2" });
        case gene::Cadence:        return pick ({ "Endet auf IV", "Frei", "Endet auf V" });
        case gene::BassOctave:     return pick ({ "Tiefer", "Normal", "Höher" });
        default:                   return percent (v);
    }
}

juce::String geneText (int gi, float v)
{
    const auto& d = geneDefs()[(size_t) gi];
    const float r = mapGene (d, v);
    const juce::String unit = u8 (d.unit);
    static const char* wave[] = { "Sinus", "Dreieck", "Sägezahn", "Rechteck" };
    static const char* filt[] = { "Tiefpass", "Bandpass", "Hochpass" };
    static const char* lfo[]  = { "Sinus", "Dreieck", "Sägezahn", "Rechteck", "Zufall" };
    if (unit == "wave")
    {
        const int k = juce::jlimit (0, 3, (int) std::floor (r + 0.001f));
        if (std::abs (r - std::round (r)) < 0.12f) return u8 (wave[juce::jlimit (0, 3, juce::roundToInt (r))]);
        return u8 (wave[k]) + " > " + u8 (wave[std::min (3, k + 1)]);
    }
    if (unit == "ftyp") return u8 (filt[juce::jlimit (0, 2, (int) r)]);
    if (unit == "lfo")  return u8 (lfo[juce::jlimit (0, 4, (int) r)]);
    if (unit == "inst")
    {
        const auto* i = instrumentInfo ((int) r);
        return i != nullptr ? u8 (i->name) : juce::String ("Oszillator");
    }
    if (unit == "vokal")
    {
        static const char* vowel[] = { "A", "E", "I", "O", "U" };
        const int k = juce::jlimit (0, 4, (int) std::floor (r + 0.001f));
        if (std::abs (r - std::round (r)) < 0.12f) return vowel[juce::jlimit (0, 4, juce::roundToInt (r))];
        return juce::String (vowel[k]) + " > " + vowel[std::min (4, k + 1)];
    }
    if (unit == "slope") return r > 0.5f ? "24 dB" : "12 dB";
    const int places = d.map == Map::Step ? 0 : 1;
    auto num = [&] (float x, int p) { return p == 0 ? juce::String (juce::roundToInt (x)) : juce::String (x, p); };
    if (unit == "okt")  return sign (r) + num (r, places) + " Okt";
    if (unit == "st")   return sign (r) + num (r, places) + " HT";
    if (unit == "ct")   return sign (r) + num (r, 0) + " Cent";
    if (unit == "Hz")   return r >= 1000 ? num (r / 1000, 1) + " kHz" : num (r, r < 10 ? 2 : 0) + " Hz";
    if (unit == "s")    return r < 1 ? num (r * 1000, 0) + " ms" : num (r, 2) + " s";
    if (unit == "ms")   return num (r, 0) + " ms";
    if (unit == "x")    return d.map == Map::Step ? num (r, 0) + "x" : num (r, 2) + "x";
    return percent (r);
}

juce::AudioProcessorValueTreeState::ParameterLayout makeParameterLayout()
{
    using namespace juce;
    using FA = AudioParameterFloatAttributes;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto pct = [] (float v, int) { return percent (v); };
    auto bip = [] (float v, int) { return sign (v) + percent (v); };
    auto addF = [&] (const String& id, const String& name, float lo, float hi, float def, std::function<String (float, int)> text)
    { l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi), def,
                                                    FA().withStringFromValueFunction (std::move (text)))); };

    // ---- 0..7: unverändert lassen ----
    StringArray names { "Samen" };
    for (int i = 1; i <= 7; ++i) names.add ("Ast " + String (i));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "branch", 1 }, "Ast", names, 0));
    addF ("growth", "Wachstum", 0, 1, 0, pct);
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "play", 1 }, "Eigener Takt", false));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "tempo", 1 }, "Tempo", NormalisableRange<float> (40.0f, 240.0f, 0.1f), 120.0f,
                                                  FA().withLabel ("BPM")));
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "slot", 1 }, "Slot", 1, keimling::kNumSeedSlots, 1));
    addF ("lvlBass", "Bass", 0, 1, 0.75f, pct);
    addF ("lvlPad", "Pad", 0, 1, 0.55f, pct);
    addF ("lvlArp", "Arpeggio", 0, 1, 0.5f, pct);

    // ---- Spielen ----
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "phase", 1 }, "Phase",
           StringArray { "Automatisch", "Keimen", "Wachsen", u8 ("Blühen"), "Wuchern", "Welken" }, 0));
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "transpose", 1 }, "Transponieren", -12, 12, 0));
    addF ("density", "Dichte +/-", -1, 1, 0, bip);
    for (int i = 0; i < numMacros; ++i) addF (macroId (i), "Makro " + String (i + 1), -1, 1, 0, bip);
    addF ("reverb", "Hall", 0, 1, 0, pct);
    addF ("reverbSize", u8 ("Hallgröße"), 0, 1, 0.6f, pct);
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "keys", 1 }, "Tasten spielen", StringArray { "Noten", "Akkorde" }, 0));
    addF ("lvlKeys", "Tasten", 0, 1, 0.55f, pct);
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "bend", 1 }, "Bend-Bereich", 1, 24, 2));

    // ---- DNA ----
    for (int i = 0; i < numHarmonyGenes; ++i)
        addF (harmonyId (i), harmonyGeneName (i), 0, 1, 0.5f, [i] (float v, int) { return harmonyGeneText (i, v); });
    auto addGenes = [&] (int from, int to)
    {
        for (int i = from; i < to; ++i)
            addF (geneId (i), u8 (geneDefs()[(size_t) i].name), 0, 1, geneDefs()[(size_t) i].init, [i] (float v, int) { return geneText (i, v); });
    };
    addGenes (0, numFirstGenes);

    // ---- Ebenen stumm und solo ----
    for (const char* n : { "Bass", "Pad", "Arp" })
        l.add (std::make_unique<AudioParameterBool> (ParameterID { String ("mute") + n, 1 }, String (n) + " stumm", false));
    for (const char* n : { "Bass", "Pad", "Arp" })
        l.add (std::make_unique<AudioParameterBool> (ParameterID { String ("solo") + n, 1 }, String (n) + " solo", false));

    // ---- Lied auf den Ästen ----
    addF ("cross", "Kreuzung +/-", -1, 1, 0, bip);
    addF ("lvlAst", u8 ("Äste"), 0, 1, 0.6f, pct);

    // ---- Weitere Spuren und Kick ----
    static const std::pair<const char*, const char*> more[] = { { "Harm", "Harmonie" }, { "Mel", "Melodie" }, { "Arp2", "Arpeggio 2" }, { "Kick", "Kick" } };
    for (const auto& n : more)
        l.add (std::make_unique<AudioParameterBool> (ParameterID { String ("mute") + n.first, 1 }, String (n.second) + " stumm", false));
    for (const auto& n : more)
        l.add (std::make_unique<AudioParameterBool> (ParameterID { String ("solo") + n.first, 1 }, String (n.second) + " solo", false));
    // ---- Neue Klang-Gene ----
    addGenes (numFirstGenes, NG);
    return l;
}
} // namespace km
