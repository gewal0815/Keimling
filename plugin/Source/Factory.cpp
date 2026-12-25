#include "Factory.h"
#include "FactoryScores.h"
#include "Presets.h"
#include "Synth.h"
#include <juce_core/juce_core.h>
#include <keimling/Form.h>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

namespace km
{
using namespace keimling;
namespace
{
// Mitte des Bereichs `index` von `count` gleich großen Bereichen
constexpr float at (int index, int count) { return ((float) index + 0.5f) / (float) count; }
constexpr float padOff = at (0, 7), padQuarter = at (1, 7), padEighth = at (2, 7), padHalf = at (4, 7), padCharleston = at (5, 7), pad332 = at (6, 7);
constexpr float bassOff = at (0, 5), bassOct = at (1, 5), bassWalk = at (3, 5), bass332 = at (4, 5);
constexpr float rate8 = at (0, 3), rate16 = at (1, 3), rateTrip = at (2, 3);
constexpr float low = at (0, 3), high = at (2, 3);
}

const std::vector<FactorySeed>& factorySeeds()
{
    using S = ScaleType;
    static const std::vector<FactorySeed> list {
        { "Morgentau", "Ruhig", 7, S::Major, "canon", 8, "Warmes Pad", "Sub-Bass", "Harfe", 11,
          { { gene::Complexity, 0.6f }, { gene::ArpPresence, 0.8f }, { gene::ArpRate, rate8 }, { gene::BassActivity, 0.1f }, { gene::ArpGate, 0.8f } } },
        { "Moosboden", "Ruhig", 2, S::Dorian, "dna", 16, "Dunkles Pad", "Sub-Bass", "Kalimba", 23,
          { { gene::Complexity, 0.8f }, { gene::ArpPresence, 0.7f }, { gene::ArpPattern, low }, { gene::BassActivity, 0.1f }, { gene::Register, 0.4f } } },
        { "Nachtfalter", "Ruhig", 9, S::NaturalMinor, "epic", 8, "Glas-Pad", "Sub-Bass", "Spieluhr", 5,
          { { gene::ArpPresence, 0.9f }, { gene::ArpRate, rateTrip }, { gene::ArpOctaves, high }, { gene::BassActivity, 0.1f } } },
        { "Lagerfeuer", "Akustisch", 7, S::Major, "pop", 8, "Harfe", "Zupf-Bass", "Kalimba", 3,
          { { gene::Strum, 0.3f }, { gene::PadRhythm, padCharleston }, { gene::ArpPresence, 0.25f }, { gene::BassActivity, 0.9f }, { gene::PadPresence, 1.0f } } },
        { "Kellerjazz", "Jazz", 5, S::Major, "jazz", 8, "E-Piano", "Zupf-Bass", "Marimba", 17,
          { { gene::Complexity, 0.95f }, { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassWalk }, { gene::ArpPresence, 0.15f }, { gene::PadPresence, 1.0f }, { gene::Humanise, 0.7f } } },
        { "Bossa im Beet", "Jazz", 0, S::Major, "jazzlong", 8, "Sanfte Keys", "Zupf-Bass", "Marimba", 29,
          { { gene::Complexity, 0.9f }, { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpPresence, 0.2f }, { gene::PadPresence, 1.0f } } },
        { "Neonranke", "Elektronisch", 4, S::NaturalMinor, "popminor", 8, "Supersaw", "Reese-Bass", "Arp-Pluck", 41,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOct }, { gene::ArpPresence, 1.0f }, { gene::ArpOctaves, high }, { gene::PadPresence, 1.0f }, { gene::Humanise, 0.1f }, { gene::Complexity, 0.1f } } },
        { "Trancewurzel", "Elektronisch", 9, S::NaturalMinor, "epic", 16, "Supersaw", "Acid-Bass", "Pluck", 8,
          { { gene::BassStyle, bassOff }, { gene::ArpPresence, 1.0f }, { gene::ArpRate, rate16 }, { gene::ArpPattern, high }, { gene::EnergyCurve, 0.8f }, { gene::Complexity, 0.1f } } },
        { "Haus im Grünen", "Elektronisch", 5, S::Dorian, "twochord", 8, "Orgel", "FM-Bass", "Pluck", 31,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOff }, { gene::ArpPresence, 0.4f }, { gene::Complexity, 0.8f }, { gene::PadPresence, 1.0f }, { gene::ArpGate, 0.2f } } },
        { "Lo-Fi-Linde", "Elektronisch", 10, S::Major, "jazz", 4, "E-Piano", "Sub-Bass", "FM-Glocke", 13,
          { { gene::Complexity, 1.0f }, { gene::Strum, 0.25f }, { gene::PadRhythm, padHalf }, { gene::ArpPresence, 0.35f }, { gene::ArpRate, rate8 }, { gene::PadPresence, 1.0f }, { gene::Humanise, 0.9f } } },
        { "Epos der Eiche", "Film", 2, S::NaturalMinor, "epic", 16, "Streicher", "Reese-Bass", "Harfe", 37,
          { { gene::EnergyCurve, 1.0f }, { gene::ArpPresence, 0.9f }, { gene::ArpRate, rateTrip }, { gene::PadRhythm, padEighth }, { gene::BassOctave, low }, { gene::Cadence, high }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } } },
        { "Andalusische Rose", "Film", 4, S::Phrygian, "dna", 8, "Clavinet", "Zupf-Bass", "Harfe", 19,
          { { gene::Strum, 0.2f }, { gene::PadRhythm, pad332 }, { gene::Tension, 0.8f }, { gene::ArpPresence, 1.0f }, { gene::BassActivity, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } } },
        { "Bläserblüte", "Film", 10, S::Mixolydian, "blues", 12, "Synth-Brass", "FM-Bass", "E-Piano", 47,
          { { gene::PadRhythm, padQuarter }, { gene::BassStyle, bassWalk }, { gene::ArpPresence, 0.2f }, { gene::Complexity, 0.7f }, { gene::PadPresence, 1.0f } } },
        // ---------- EDM ----------
        { "Hauptbühne", "EDM", 5, S::NaturalMinor, "popminor", 8, "Festival-Lead", "Pump-Bass", "Trance-Zupfer", 101,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::EnergyCurve, 0.8f } } },
        { "Lichtermeer", "EDM", 7, S::Major, "future", 8, "Supersaw", "Pump-Bass", "Glitzer-Arp", 108,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.4f }, { gene::ArpOctaves, high } } },
        { "Konfettiregen", "EDM", 0, S::Major, "pop", 8, "Festival-Lead", "Pump-Bass", "Trance-Zupfer", 115,
          { { gene::PadRhythm, padEighth }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::Register, 0.6f } } },
        { "Bassgewitter", "EDM", 4, S::NaturalMinor, "darkstep", 8, "Hoover", "Donner-Bass", "Säure-Lead", 122,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.05f }, { gene::ArpPattern, high } } },
        { "Future-Farn", "EDM", 8, S::Major, "future", 8, "Future-Akkord", "Pump-Bass", "Tropen-Zupfer", 129,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.85f }, { gene::ArpGate, 0.3f } } },
        { "Palmenhaus", "EDM", 2, S::Major, "pop", 8, "Rave-Piano", "Pump-Bass", "Tropen-Zupfer", 136,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.4f }, { gene::ArpPattern, high } } },
        { "Klavierhaus", "EDM", 9, S::NaturalMinor, "minorlift", 8, "Rave-Piano", "FM-Bass", "Pluck", 143,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.35f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.6f }, { gene::Humanise, 0.4f } } },
        { "Hymnenbaum", "EDM", 2, S::NaturalMinor, "epic", 16, "Supersaw", "Pump-Bass", "Trance-Zupfer", 150,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 1.0f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::EnergyCurve, 1.0f } } },
        { "Uplift", "EDM", 6, S::NaturalMinor, "trance", 16, "Supersaw", "Technobass", "Trance-Zupfer", 157,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 1.0f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::ArpPattern, high } } },
        { "Hardstamm", "EDM", 7, S::NaturalMinor, "darkstep", 8, "Hoover", "Donner-Bass", "Festival-Lead", 164,
          { { gene::PadRhythm, padQuarter }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.05f }, { gene::Velocity, 0.8f } } },
        { "Knurrwurzel", "EDM", 5, S::NaturalMinor, "onechord", 8, "Hoover", "Knurr-Bass", "Glitzer-Arp", 171,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.4f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::BassOctave, low } } },
        { "Halbzeit", "EDM", 1, S::NaturalMinor, "darkstep", 8, "Maschinenraum", "Knurr-Bass", "Glitzer-Arp", 178,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bass332 }, { gene::ArpRate, rateTrip }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.3f }, { gene::BassOctave, low } } },
        { "Slap im Garten", "EDM", 0, S::Dorian, "twochord", 8, "House-Orgel", "Knurr-Bass", "Pluck", 185,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.3f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.5f }, { gene::Humanise, 0.2f } } },
        { "Bigroom-Buche", "EDM", 6, S::Phrygian, "onechord", 8, "Festival-Lead", "Donner-Bass", "Festival-Lead", 192,
          { { gene::PadRhythm, padEighth }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.02f }, { gene::ArpOctaves, low } } },
        { "Tanzende Tulpe", "EDM", 10, S::Major, "popminor", 8, "Future-Akkord", "FM-Bass", "Marimba", 199,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.4f }, { gene::ArpGate, 0.4f } } },
        { "Moombah-Moos", "EDM", 9, S::HarmonicMinor, "andalusian", 8, "Hoover", "Donner-Bass", "Pluck", 206,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::ArpPattern, low } } },
        { "Sonnenaufgang", "EDM", 4, S::Major, "canon", 8, "Supersaw", "Sub-Bass", "Glitzer-Arp", 213,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.3f }, { gene::EnergyCurve, 0.9f } } },
        { "Rave-Rübe", "EDM", 8, S::NaturalMinor, "minorlift", 8, "Rave-Piano", "Reese-Bass", "Säure-Lead", 220,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.2f }, { gene::Velocity, 0.7f } } },
        { "Stadion-Staude", "EDM", 11, S::NaturalMinor, "epic", 8, "Synth-Brass", "Pump-Bass", "Trance-Zupfer", 227,
          { { gene::PadRhythm, padQuarter }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.05f }, { gene::Cadence, high } } },
        { "Neon-Nelke", "EDM", 3, S::Major, "future", 8, "Future-Akkord", "Pump-Bass", "Chiptune", 234,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.7f }, { gene::ArpOctaves, high } } },
        // ---------- Elektronisch ----------
        { "Technotanne", "Elektronisch", 9, S::Phrygian, "onechord", 8, "Dub-Akkord", "Technobass", "Säure-Lead", 241,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.05f }, { gene::ArpOctaves, low } } },
        { "Dubtechno-Distel", "Elektronisch", 2, S::NaturalMinor, "onechord", 16, "Dub-Akkord", "Sub-Bass", "Glitzer-Arp", 248,
          { { gene::PadRhythm, padCharleston }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.3f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.8f }, { gene::BassActivity, 0.2f } } },
        { "Säuregarten", "Elektronisch", 4, S::Phrygian, "twochord", 8, "Maschinenraum", "Acid-Bass", "Säure-Lead", 255,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 1.0f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::ArpPattern, high } } },
        { "Mitternachtsfahrt", "Elektronisch", 9, S::NaturalMinor, "popminor", 8, "Synthwave-Pad", "Pump-Bass", "Arp-Pluck", 262,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::ArpOctaves, high } } },
        { "Videothek", "Elektronisch", 5, S::NaturalMinor, "epic", 8, "Synthwave-Pad", "Reese-Bass", "Chiptune", 269,
          { { gene::PadRhythm, padQuarter }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.2f }, { gene::ArpGate, 0.4f } } },
        { "Eisblume", "Elektronisch", 11, S::NaturalMinor, "minorlift", 16, "Eisfläche", "Sub-Bass", "Glitzer-Arp", 276,
          { { gene::PadRhythm, padHalf }, { gene::ArpRate, rateTrip }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.6f }, { gene::BassActivity, 0.1f } } },
        { "Tiefenwurzel", "Elektronisch", 7, S::Dorian, "twochord", 8, "Sanfte Keys", "Sub-Bass", "Tropen-Zupfer", 283,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.4f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.95f }, { gene::Humanise, 0.6f } } },
        { "Garage-Ginster", "Elektronisch", 10, S::NaturalMinor, "jazz", 8, "House-Orgel", "Reese-Bass", "Pluck", 290,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.35f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.7f }, { gene::Humanise, 0.5f } } },
        { "Nebelbruch", "Elektronisch", 3, S::NaturalMinor, "darkstep", 16, "Eisfläche", "Reese-Bass", "FM-Glocke", 297,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.5f }, { gene::EnergyCurve, 0.7f } } },
        { "Pixelpilz", "Elektronisch", 0, S::Major, "pop", 8, "Rechteck-Lead", "Technobass", "Chiptune", 304,
          { { gene::PadRhythm, padEighth }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 1.0f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.05f }, { gene::ArpPattern, high } } },
        { "Zeitlupe", "Elektronisch", 6, S::Lydian, "dna", 8, "Glas-Pad", "Sub-Bass", "Kalimba", 311,
          { { gene::PadRhythm, padHalf }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.8f }, { gene::BassActivity, 0.1f } } },
        { "Schaltkreis", "Elektronisch", 2, S::Dorian, "dna", 8, "Maschinenraum", "Technobass", "Glitzer-Arp", 318,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.3f }, { gene::ArpOctaves, high } } },
        { "Berliner Bärlauch", "Elektronisch", 8, S::NaturalMinor, "twochord", 8, "House-Orgel", "Technobass", "Arp-Pluck", 325,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.4f }, { gene::ArpGate, 0.2f } } },
        { "Traumfänger", "Elektronisch", 5, S::Lydian, "canon", 16, "Eisfläche", "Sub-Bass", "Tropen-Zupfer", 332,
          { { gene::PadRhythm, padHalf }, { gene::ArpRate, rateTrip }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.7f }, { gene::ArpOctaves, high } } },
        { "Elektro-Efeu", "Elektronisch", 1, S::NaturalMinor, "andalusian", 8, "Rechteck-Lead", "Acid-Bass", "Arp-Pluck", 339,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::Tension, 0.7f } } },
        { "Morgen danach", "Elektronisch", 3, S::Major, "jazzlong", 8, "E-Piano", "Sub-Bass", "Tropen-Zupfer", 346,
          { { gene::PadRhythm, padHalf }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 1.0f }, { gene::Strum, 0.3f }, { gene::Humanise, 0.8f } } },
        // Mit Akkordwechseln im Takt, weiteren Spuren und 4/4-Kick
        { "Morgenröte über Ibiza", "Trance", 9, S::NaturalMinor, "uplifting", 16, "Supersaw", "Pump-Bass", "Trance-Zupfer", 1016,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.2f } },
          { 4, 0.45f, "Streicher", "Säge-Lead", "", false } },
        { "Sonnenwende", "Trance", 4, S::NaturalMinor, "sunrise", 16, "Trance-Zupfer", "Pump-Bass", "Arp-Pluck", 1023,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.3f } },
          { 8, 0.35f, "Chor-Pad", "", "Glitzer-Arp", false } },
        { "Goa-Farn", "Trance", 5, S::Phrygian, "phrygian", 8, "Säure-Lead", "Acid-Bass", "Säure-Lead", 1030,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 1.0f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } },
          { 8, 0.5f, "", "", "Laser", true } },
        { "Weitblick", "Trance", 2, S::NaturalMinor, "progressive", 16, "Wanderndes Pad", "Reese-Bass", "Pluck", 1037,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.5f } },
          { 2, 0.5f, "Glas-Pad", "Weicher Lead", "", false } },
        { "Rooftop", "House", 7, S::Dorian, "deepdorian", 8, "E-Piano", "Zupf-Bass", "Marimba", 1044,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.3f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.9f } },
          { 8, 0.4f, "Streicher", "", "", false } },
        { "Orgelhof", "House", 0, S::NaturalMinor, "house", 8, "House-Orgel", "Technobass", "Pluck", 1051,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.4f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.6f } },
          { 4, 0.5f, "", "Rechteck-Lead", "", false } },
        { "Sonntag im Garten", "House", 5, S::Major, "soulhouse", 8, "Sanfte Keys", "Zupf-Bass", "Kalimba", 1058,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.4f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 1.0f } },
          { 8, 0.3f, "Warmes Pad", "Weicher Lead", "", false } },
        { "Disco-Dahlie", "House", 10, S::NaturalMinor, "housewave", 8, "Rave-Piano", "Technobass", "Clavinet", 1065,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.4f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.4f } },
          { 4, 0.6f, "Streicher", "", "Tropen-Zupfer", true } },
        { "Betonblüte", "Techno", 6, S::NaturalMinor, "warehouse", 8, "Dub-Akkord", "Technobass", "Säure-Lead", 1072,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } },
          { 8, 0.3f, "", "", "Laser", true } },
        { "Kellergeist", "Techno", 1, S::Phrygian, "phrygian", 8, "Maschinenraum", "Acid-Bass", "Säure-Lead", 1079,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } },
          { 16, 0.35f, "", "", "", true } },
        { "Stille Halle", "Techno", 8, S::NaturalMinor, "hypnotic", 16, "Dub-Akkord", "Sub-Bass", "Glitzer-Arp", 1086,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.4f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.7f } },
          { 2, 0.4f, "Eisfläche", "", "", false } },
        { "Melodischer Mohn", "Techno", 9, S::NaturalMinor, "nightdrive", 16, "Synthwave-Pad", "Reese-Bass", "Arp-Pluck", 1093,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.3f } },
          { 4, 0.4f, "Chor-Pad", "Trance-Zupfer", "", false } },
        { "Zuckerwatte", "Future Bass", 5, S::Major, "future", 8, "Future-Akkord", "Reese-Bass", "Glitzer-Arp", 1100,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.9f } },
          { 8, 0.6f, "Chor-Pad", "Rechteck-Lead", "", false } },
        { "Wolkenschaum", "Future Bass", 3, S::Major, "longing", 8, "Supersaw", "Sub-Bass", "Tropen-Zupfer", 1107,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 1.0f } },
          { 8, 0.45f, "Glas-Pad", "", "Spieluhr", false } },
        { "Neonregen", "Future Bass", 8, S::Major, "futurefall", 16, "Future-Akkord", "Wobble-Bass", "Chiptune", 1114,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.8f } },
          { 16, 0.4f, "", "Festival-Lead", "", true } },
        { "Blütenregen", "Future Bass", 0, S::Major, "melodic", 16, "Supersaw", "Sub-Bass", "Harfe", 1121,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.6f } },
          { 4, 0.5f, "Streicher", "Pluck", "Spieluhr", false } },
        // Dezember 2026: EDM und Elektronisch mit eigener Besetzung
        { "Feuerwerk", "EDM", 5, S::NaturalMinor, "epic", 8, "Festival-Lead", "Donner-Bass", "Trance-Zupfer", 2003,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f }, { gene::EnergyCurve, 0.9f } },
          { 4, 0.4f, "Streicher", "Festival-Lead", "", false } },
        { "Drachenfrucht", "EDM", 1, S::NaturalMinor, "popminor", 8, "Future-Akkord", "Pump-Bass", "Tropen-Zupfer", 2010,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.5f } },
          { 8, 0.35f, "", "Marimba", "Glitzer-Arp", false } },
        { "Glutnest", "EDM", 9, S::HarmonicMinor, "andalusian", 8, "Hoover", "Donner-Bass", "Säure-Lead", 2017,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } },
          { 8, 0.5f, "", "Säge-Lead", "", true } },
        { "Herzschlag", "EDM", 3, S::Major, "longing", 16, "Supersaw", "Pump-Bass", "Pluck", 2024,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.4f }, { gene::EnergyCurve, 1.0f } },
          { 4, 0.45f, "Chor-Pad", "Weicher Lead", "", false } },
        { "Laserlilie", "EDM", 6, S::NaturalMinor, "trance", 8, "Rave-Piano", "Technobass", "Arp-Pluck", 2031,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.3f } },
          { 4, 0.5f, "Supersaw", "", "Laser", true } },
        { "Sommerloch", "EDM", 7, S::Major, "pop", 8, "Rave-Piano", "FM-Bass", "Marimba", 2038,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.4f }, { gene::Humanise, 0.4f } },
          { 8, 0.3f, "Warmes Pad", "Tropen-Zupfer", "", false } },
        { "Trapdoor-Distel", "EDM", 2, S::HarmonicMinor, "darkstep", 8, "Dunkles Pad", "Donner-Bass", "FM-Glocke", 2045,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bass332 }, { gene::ArpRate, rateTrip }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.2f }, { gene::BassOctave, low } },
          { 2, 0.4f, "", "Rechteck-Lead", "Spieluhr", false } },
        { "Zugabe", "EDM", 11, S::NaturalMinor, "uplifting", 16, "Supersaw", "Reese-Bass", "Trance-Zupfer", 2052,
          { { gene::PadRhythm, padEighth }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.2f }, { gene::EnergyCurve, 0.9f } },
          { 4, 0.55f, "Synth-Brass", "Säge-Lead", "Glitzer-Arp", false } },
        { "Glasfaser", "Elektronisch", 4, S::Dorian, "deepdorian", 8, "Glas-Pad", "Sub-Bass", "FM-Glocke", 2059,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.5f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.8f } },
          { 8, 0.4f, "Eisfläche", "", "Kalimba", false } },
        { "Nachtbus", "Elektronisch", 0, S::NaturalMinor, "nightdrive", 16, "Synthwave-Pad", "Pump-Bass", "Arp-Pluck", 2066,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.3f } },
          { 4, 0.35f, "", "Säge-Lead", "Chiptune", false } },
        { "Modularmoos", "Elektronisch", 10, S::Lydian, "dna", 8, "Wanderndes Pad", "Acid-Bass", "Glitzer-Arp", 2073,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bass332 }, { gene::ArpRate, rateTrip }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.6f } },
          { 8, 0.5f, "", "", "Laser", true } },
        { "Kupferdraht", "Elektronisch", 7, S::NaturalMinor, "hypnotic", 16, "Maschinenraum", "Technobass", "Säure-Lead", 2080,
          { { gene::PadRhythm, padOff }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.7f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.2f } },
          { 2, 0.4f, "Dub-Akkord", "", "Glitzer-Arp", false } },
        { "Regenrinne", "Elektronisch", 2, S::Major, "melodic", 8, "Sanfte Keys", "Sub-Bass", "Kalimba", 2087,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bassOff }, { gene::ArpRate, rate8 }, { gene::ArpPresence, 0.6f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.9f }, { gene::Humanise, 0.6f } },
          { 8, 0.35f, "Streicher", "E-Piano", "", false } },
        { "Polarlicht", "Elektronisch", 9, S::NaturalMinor, "sunrise", 16, "Eisfläche", "Reese-Bass", "Harfe", 2094,
          { { gene::PadRhythm, padHalf }, { gene::BassStyle, bassOff }, { gene::ArpRate, rateTrip }, { gene::ArpPresence, 0.8f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.5f } },
          { 4, 0.4f, "Chor-Pad", "Weicher Lead", "Spieluhr", false } },
        { "Breakbeet", "Elektronisch", 5, S::NaturalMinor, "housewave", 8, "House-Orgel", "Wobble-Bass", "Pluck", 2101,
          { { gene::PadRhythm, padCharleston }, { gene::BassStyle, bass332 }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.4f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.6f } },
          { 8, 0.6f, "", "Rechteck-Lead", "", true } },
        { "Datenstrom", "Elektronisch", 8, S::Phrygian, "phrygian", 8, "Dub-Akkord", "Acid-Bass", "Chiptune", 2108,
          { { gene::PadRhythm, pad332 }, { gene::BassStyle, bassOct }, { gene::ArpRate, rate16 }, { gene::ArpPresence, 0.9f }, { gene::PadPresence, 1.0f }, { gene::Complexity, 0.1f } },
          { 16, 0.35f, "Dunkles Pad", "", "Arp-Pluck", true } },
    };
    return list;
}

const char* factoryPadSound (const FactorySeed& f)
{
    const auto* score = scoreOf (f.name);
    return score != nullptr && score->sounds[0][0] != 0 ? score->sounds[0] : f.sound;
}

namespace
{
// What the phases do with the song: who plays when, how long, how dense and how bright.
void score (Seed& s, const Score& c, uint64_t dice)
{
    for (size_t i = 0; i < 6; ++i)
        s.sequences[i] = c.sequences[i] == std::string ("+") ? sequences::growId (dice * 31 + i) : c.sequences[i];
    if (c.sounds[1][0] != 0) s.layerSounds[0] = c.sounds[1];
    if (c.sounds[2][0] != 0) s.layerSounds[2] = c.sounds[2];
    for (size_t i = 0; i < 3; ++i)
    {
        auto& v = s.voices[i];
        if (c.voices[i][0] != 0) { v.on = true; v.sound = c.voices[i]; }
        v.dice = dice + i;
        v.density = 0.35f + 0.4f * c.busy;
        v.level = i == 0 ? 0.5f : 0.6f;
    }
    s.voices[0].feel = c.busy;                      // held in calm songs, moving in busy ones
    const bool drums = std::any_of (c.kit.begin(), c.kit.end(), [] (const char* k) { return k[0] != 0; }), kick = c.kit[0][0] != 0;
    s.kick.on = drums;
    if (kick) s.kick.sample = c.kit[0];
    s.kick.level = 0.7f;
    s.kick.room = 0.2f + 0.45f * c.busy;
    for (size_t i = 0; i < 3; ++i)
    {
        auto& d = s.drums[i];
        d.on = drums && c.kit[i + 1][0] != 0;
        if (d.on) d.sample = c.kit[i + 1];
        d.density = std::clamp (c.busy + 0.1f * float (int ((dice >> i) % 3)) - 0.1f, 0.0f, 1.0f);
    }
    // Keimen, Wachsen, Bluehen, Wuchern, Welken
    static constexpr int lengths[4][5] { { 4, 8, 16, 4, 4 }, { 8, 16, 16, 8, 8 }, { 16, 16, 32, 8, 16 }, { 16, 16, 16, 16, 16 } };
    const auto& bars = lengths[c.form == 's' ? 0 : c.form == 'l' ? 2 : c.form == 'w' ? 3 : 1];
    for (size_t i = 0; i < s.stages.size(); ++i)
    {
        auto& st = s.stages[i];
        st.on = true;
        st.lengthBars = std::max (bars[i], s.loopBars > 8 && i == 2 ? 16 : 4);
        if (! kick) st.drums &= ~1;
        st.swing = std::min (st.swing, c.busy > 0.5f ? 0.04f : 0.12f);
    }
    auto& rise = s.stage (Stage::Wuchern);          // tightens and brightens towards the bloom
    rise.density = 0.6f + 0.35f * c.busy;
    rise.brightness = 0.85f;
    rise.geneOffsets[gene::ArpGate] = -0.25f;
    s.stage (Stage::Bluehen).density = 0.7f + 0.3f * c.busy;
    auto& fade = s.stage (Stage::Welken);           // long notes, further apart
    fade.geneOffsets[gene::ArpGate] = 0.3f;
    fade.geneOffsets[gene::Humanise] = 0.2f;
    shapeSong (s, dice);
    if (c.busy <= 0.35f) s.stage (Stage::Wuchern).lanes |= 1 << 1;  // calm songs keep their pad
}
}

Seed makeFactorySeed (const FactorySeed& f)
{
    Seed s = makeBaseSeed (f.name);
    s.strain = f.style;
    s.genome[gene::Key] = at (f.key, 12);
    s.genome[gene::Scale] = at ((int) f.scale, (int) ScaleType::Count);
    for (auto& g : f.genes) s.genome[(size_t) g.first] = g.second;
    s.progression = progressionIndex (f.progression);
    s.loopBars = f.bars;
    s.randomSeed = f.variation;
    s.layerSounds = { f.bass, "", f.arp };
    s.turns = f.more.turns;
    s.turnAmount = f.more.amount;
    s.turnSeed = f.variation * 31;
    const char* const sounds[] = { f.more.harmony, f.more.melody, f.more.arp2 };
    for (size_t i = 0; i < s.voices.size(); ++i)
    {
        s.voices[i].on = sounds[i][0] != 0;
        s.voices[i].sound = sounds[i];
    }
    if (const auto* c = scoreOf (f.name)) score (s, *c, f.variation);
    s.phaseShuffle = f.more.wild;
    s.phaseSeed = f.variation;
    sanitise (s);
    return s;
}

float soundLevel (const Genome& g, int note, const std::shared_ptr<const Body>& body, float cross)
{
    constexpr int rate = 24000, len = rate / 3;
    auto syn = std::make_unique<Synth>();
    syn->prepare (rate);
    syn->setPatch (g);
    syn->provide();
    syn->setBody (body, cross);
    syn->noteOn (note, 0.7f);
    std::vector<float> L (size_t { len }), R (size_t { len });
    double best = 1e-10;
    for (int window = 0; window < 3; ++window)
    {
        std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
        syn->render (L.data(), R.data(), len);
        double sum = 0.0;
        for (size_t i = 0; i < L.size(); ++i) sum += double (L[i]) * L[i] + double (R[i]) * R[i];
        best = std::max (best, sum / (2.0 * len));
    }
    return float (10.0 * std::log10 (best));
}

// Factory sound for a layer, brought to a common loudness: the presets differ by
// more than 20 dB, which would make bass or arpeggio drown the rest. Message thread
// or offline bounce; the result is kept, so each sound is measured once.
const Genome* balancedSound(const std::string& name, int layer) {
    if (name.empty()) return nullptr;
    static std::mutex mutex;
    static std::map<std::pair<std::string, int>, Genome> cache;
    std::lock_guard<std::mutex> lock(mutex);
    const auto id = std::make_pair(name, layer);
    if (const auto it = cache.find(id); it != cache.end()) return &it->second;
    for (const auto& p : factoryPresets()) {
        if (p.name != name) continue;
        const int notes[] = {41, 62, 76};
        const float target[] = {0.09f, 0.075f, 0.08f};
        const auto l = size_t(juce::jlimit(0, 2, layer));
        // Loudest 0.4 s of a held note, so slow pads count at full level too.
        constexpr int rate = 24000, len = rate * 2 / 5;
        auto syn = std::make_unique<Synth>();
        syn->prepare(rate);
        syn->setPatch(p.genes);
        syn->provide();
        syn->noteOn(notes[l], 0.7f);
        std::vector<float> L(size_t{len}), R(size_t{len});
        double rms = 0.0;
        float peak = 0.0f;
        for (int window = 0; window < 6; ++window) {
            syn->render(L.data(), R.data(), len);
            double sum = 0.0;
            for (size_t i = 0; i < L.size(); ++i) {
                sum += double(L[i]) * L[i] + double(R[i]) * R[i];
                peak = std::max({peak, std::abs(L[i]), std::abs(R[i])});
            }
            rms = std::max(rms, std::sqrt(sum / (2.0 * len)));
        }
        rms = std::max(rms, 0.25 * double(peak));  // a short stroke is as loud as its start once it is repeated
        Genome g = p.genes;
        if (rms > 1e-5) g[VO] = juce::jlimit(0.1f, 1.0f, g[VO] * float(std::sqrt(double(target[l]) / rms)));
        return &cache.emplace(id, g).first->second;
    }
    return nullptr;
}
} // namespace km
