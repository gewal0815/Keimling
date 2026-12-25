// How the ready-made Keimlinge play: one line for each, over the harmony in Factory.cpp.
#pragma once

#include <array>
#include <string_view>

namespace km
{
struct Score
{
    const char* name;
    std::array<const char*, 6> sequences;   // bass, pad, arpeggio, harmony, melody, second arpeggio; "" = own generator, "+" = grown for this one
    std::array<const char*, 3> sounds;      // pad and keys, bass, arpeggio; "" = as in the list
    std::array<const char*, 3> voices;      // harmony, melody, second arpeggio; "" = as in the list
    std::array<const char*, 4> kit;         // kick, hat, shaker, clap; "" = not in it
    float busy;                             // 0..1, how much the drums play
    char form;                              // length of the phases: s short, n normal, l long, w wide and even
};

inline const Score* scoreOf (const char* name)
{
    static const Score all[] {
        { "Morgentau", { "", "atem", "cascade", "", "faden", "" }, { "", "", "Konzertharfe" }, { "", "Flügel mit Fläche", "" }, { "", "", "", "" }, 0.3f, 'w' },
        { "Moosboden", { "", "", "bubble", "", "faden", "" }, { "", "", "Echte Kalimba" }, { "Hauchsaite", "", "" }, { "", "", "shaker-gross", "" }, 0.3f, 'w' },
        { "Nachtfalter", { "", "atem", "cascade", "", "faden", "" }, { "", "", "" }, { "", "Glasharfe", "Gestrichenes Vibraphon" }, { "", "", "", "" }, 0.35f, 'n' },
        { "Lagerfeuer", { "", "", "", "", "hook", "" }, { "Nylonsaite", "", "Echte Kalimba" }, { "", "Dan-Tranh-Zither", "" }, { "808-kurz", "", "shaker-gross", "clap-haende" }, 0.35f, 'n' },
        { "Kellerjazz", { "", "anticipate", "", "", "ruf", "" }, { "FM-Piano 81", "", "Vibraphon" }, { "", "Saxofon", "" }, { "", "hat-becken", "", "" }, 0.45f, 'n' },
        { "Bossa im Beet", { "", "", "tropen", "", "ruf", "" }, { "Flügel", "", "Holz-Marimba" }, { "", "Vibraphon", "" }, { "", "hat-becken", "shaker-cabasa", "" }, 0.6f, 'n' },
        { "Neonranke", { "electro", "stab332", "cross", "", "synthlead", "" }, { "", "Falter-Bass", "" }, { "", "Schmaler Puls", "" }, { "909-kurz", "hat-808", "shaker-808", "clap-808" }, 0.6f, 'n' },
        { "Trancewurzel", { "roll", "gate", "trance", "", "hymne", "up16" }, { "", "", "" }, { "Streicher", "Säge-Lead", "Glitzer-Arp" }, { "909-klassisch", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'l' },
        { "Haus im Grünen", { "garage", "housestab", "offpluck", "", "ruf", "" }, { "Pfeifenorgel", "", "" }, { "", "Vibraphon", "" }, { "909-kurz", "hat-909", "shaker-cabasa", "clap-909" }, 0.6f, 'n' },
        { "Lo-Fi-Linde", { "", "", "", "", "faden", "" }, { "FM-Piano 81", "", "" }, { "", "Filz-Flügel", "" }, { "808-rund", "hat-808", "shaker-klein", "clap-haende" }, 0.35f, 'n' },
        { "Epos der Eiche", { "", "", "up16", "", "hymne", "" }, { "", "Gestrichene Saite", "Konzertharfe" }, { "Orgelnebel", "Röhrenglocken", "" }, { "808-tief", "", "", "clap-haende" }, 0.3f, 'l' },
        { "Andalusische Rose", { "", "", "trance", "", "hook", "" }, { "", "", "Dan-Tranh-Zither" }, { "Gestrichene Saite", "Nylonsaite", "" }, { "", "", "shaker-cabasa", "clap-haende" }, 0.6f, 'n' },
        { "Bläserblüte", { "", "anticipate", "", "", "ruf", "" }, { "", "", "Flügel" }, { "", "Saxofon", "" }, { "808-rund", "hat-becken", "", "clap-haende" }, 0.45f, 'n' },
        { "Hauptbühne", { "festival", "stab332", "trance", "", "festlead", "" }, { "", "", "" }, { "Streicher", "Festival-Lead", "" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'n' },
        { "Lichtermeer", { "future", "futurechop", "up16", "", "stolper", "cascade" }, { "", "", "" }, { "Vokal-Pad", "Vokal-Lead", "Handglocken" }, { "909-klassisch", "hat-909", "shaker-klein", "clap-808" }, 0.6f, 'n' },
        { "Konfettiregen", { "bounce", "stab332", "offpluck", "", "festlead", "" }, { "", "", "" }, { "", "Festival-Lead", "" }, { "909-klassisch", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'n' },
        { "Bassgewitter", { "festival", "sidechain", "rave", "", "rave", "" }, { "", "Yaya-Bass", "" }, { "", "Falter-Lead", "" }, { "909-hart", "hat-909", "", "clap-909" }, 0.55f, 'n' },
        { "Future-Farn", { "future", "futurechop", "tropen", "", "stolper", "" }, { "", "", "Vibraphon" }, { "Vokal-Pad", "Schmaler Puls", "" }, { "808-lang", "hat-808", "shaker-klein", "clap-808" }, 0.65f, 'n' },
        { "Palmenhaus", { "bounce", "anticipate", "tropen", "", "tropen", "" }, { "", "", "Holz-Marimba" }, { "Warmes Pad", "Vokal-Lead", "" }, { "909-kurz", "hat-808", "shaker-gross", "clap-haende" }, 0.6f, 'n' },
        { "Klavierhaus", { "garage", "housestab", "offpluck", "", "hook", "" }, { "Flügel", "", "" }, { "Streicher", "Vokal-Lead", "" }, { "909-klassisch", "hat-909", "shaker-cabasa", "clap-909" }, 0.6f, 'n' },
        { "Hymnenbaum", { "offbass", "sidechain", "up16", "", "hymne", "" }, { "", "", "" }, { "Chor-Pad", "Säge-Lead", "" }, { "909-klassisch", "hat-909", "shaker-808", "clap-909" }, 0.6f, 'l' },
        { "Uplift", { "roll", "gate", "trance", "", "hymne", "up16" }, { "", "", "" }, { "Streicher", "Säge-Lead", "Gläserner Falter" }, { "909-lang", "hat-909", "shaker-808", "clap-909" }, 0.75f, 'l' },
        { "Hardstamm", { "warehouse", "stab332", "rave", "", "festlead", "" }, { "", "Klick-Bass", "" }, { "", "Säge-Lead", "" }, { "909-hart", "hat-909", "", "clap-909" }, 0.8f, 'n' },
        { "Knurrwurzel", { "electro", "sidechain", "glitch", "", "stolper", "" }, { "", "Yaya-Bass", "Stahlgitter" }, { "", "Falter-Lead", "" }, { "808-tief", "hat-808", "shaker-808", "clap-808" }, 0.6f, 'n' },
        { "Halbzeit", { "halbzeit", "atem", "glitch", "", "faden", "" }, { "Sprechendes Pad", "", "Gläserner Falter" }, { "", "Röhrenglocken", "" }, { "808-lang", "hat-808", "", "clap-808" }, 0.75f, 'n' },
        { "Slap im Garten", { "garage", "housestab", "cross", "", "ruf", "" }, { "", "Saitenbass", "" }, { "", "Vokal-Lead", "" }, { "909-kurz", "hat-909", "shaker-cabasa", "clap-haende" }, 0.6f, 'n' },
        { "Bigroom-Buche", { "warehouse", "sidechain", "rave", "", "festlead", "" }, { "", "Donner-Bass", "" }, { "Orgelnebel", "Festival-Lead", "" }, { "909-lang", "hat-909", "", "clap-909" }, 0.5f, 'n' },
        { "Tanzende Tulpe", { "bounce", "futurechop", "tropen", "", "tropen", "" }, { "", "", "Holz-Marimba" }, { "", "Pluck", "" }, { "909-klassisch", "hat-808", "shaker-klein", "clap-haende" }, 0.6f, 'n' },
        { "Moombah-Moos", { "festival", "stab332", "cross", "", "rave", "" }, { "", "Klick-Bass", "" }, { "", "Vokal-Lead", "" }, { "808-rund", "hat-808", "shaker-gross", "clap-808" }, 0.6f, 'n' },
        { "Sonnenaufgang", { "offbass", "sidechain", "cascade", "", "hymne", "" }, { "", "", "Handglocken" }, { "Vokal-Pad", "Weicher Lead", "" }, { "909-klassisch", "hat-909", "shaker-klein", "clap-808" }, 0.5f, 'l' },
        { "Rave-Rübe", { "acid", "housestab", "rave", "", "rave", "" }, { "", "", "" }, { "", "Säure-Lead", "" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.75f, 'n' },
        { "Stadion-Staude", { "offbass", "stab332", "up16", "", "festlead", "" }, { "", "", "" }, { "Chor-Pad", "Synth-Brass", "" }, { "909-hart", "hat-909", "shaker-808", "clap-haende" }, 0.6f, 'n' },
        { "Neon-Nelke", { "future", "futurechop", "chip", "", "stolper", "" }, { "", "", "" }, { "", "Schmaler Puls", "" }, { "808-kurz", "hat-808", "shaker-808", "clap-808" }, 0.65f, 'n' },
        { "Technotanne", { "warehouse", "dubchord", "puls", "", "", "" }, { "", "Klick-Bass", "" }, { "Schwebender Falter", "", "" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'l' },
        { "Dubtechno-Distel", { "minimal", "dubchord", "bubble", "", "", "" }, { "", "", "Gestrichenes Vibraphon" }, { "Eisfläche", "", "" }, { "808-rund", "hat-808", "shaker-klein", "" }, 0.45f, 'l' },
        { "Säuregarten", { "acid", "dubchord", "cross", "", "rave", "" }, { "", "", "" }, { "", "Säure-Lead", "" }, { "909-kurz", "hat-909", "", "clap-909" }, 0.75f, 'n' },
        { "Mitternachtsfahrt", { "synthwave", "sidechain", "schwebung", "", "synthlead", "" }, { "", "", "" }, { "Streicher", "Schmaler Puls", "" }, { "808-kurz", "hat-808", "", "clap-808" }, 0.55f, 'n' },
        { "Videothek", { "synthwave", "atem", "schwebung", "", "synthlead", "" }, { "", "", "" }, { "", "Säge-Lead", "" }, { "909-klassisch", "hat-808", "shaker-808", "clap-808" }, 0.5f, 'n' },
        { "Eisblume", { "", "atem", "cascade", "", "faden", "bubble" }, { "", "", "Glasharfe" }, { "Hauchsaite", "Gestrichenes Vibraphon", "Handglocken" }, { "", "hat-808", "shaker-klein", "" }, 0.35f, 'w' },
        { "Tiefenwurzel", { "deep", "housestab", "offpluck", "", "ruf", "" }, { "FM-Piano 81", "Marimba-Bass", "" }, { "", "Saxofon", "" }, { "909-kurz", "hat-909", "shaker-cabasa", "clap-808" }, 0.5f, 'l' },
        { "Garage-Ginster", { "garage", "housestab", "glitch", "", "stolper", "" }, { "", "", "Vibraphon" }, { "", "Vokal-Lead", "" }, { "909-kurz", "hat-909", "shaker-klein", "clap-909" }, 0.65f, 'n' },
        { "Nebelbruch", { "halbzeit", "atem", "glitch", "", "faden", "" }, { "", "Falter-Bass", "Zerbrochene Harfe" }, { "Hauchsaite", "Vokal-Lead", "" }, { "808-tief", "hat-808", "shaker-klein", "clap-808" }, 0.6f, 'w' },
        { "Pixelpilz", { "electro", "stab332", "chip", "", "hook", "" }, { "", "", "" }, { "", "Schmaler Puls", "" }, { "808-kurz", "hat-808", "", "clap-808" }, 0.6f, 's' },
        { "Zeitlupe", { "", "atem", "bubble", "", "faden", "" }, { "", "", "Echte Kalimba" }, { "Hauchsaite", "Glasharfe", "" }, { "808-rund", "", "shaker-gross", "" }, 0.3f, 'w' },
        { "Schaltkreis", { "minimal", "dubchord", "glitch", "", "rave", "" }, { "", "", "Stahlgitter" }, { "", "Falter-Lead", "" }, { "909-kurz", "hat-808", "shaker-808", "clap-909" }, 0.6f, 'n' },
        { "Berliner Bärlauch", { "minimal", "housestab", "puls", "", "", "" }, { "Pfeifenorgel", "", "" }, { "Schwebender Falter", "", "" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.6f, 'l' },
        { "Traumfänger", { "", "atem", "cascade", "", "faden", "" }, { "", "", "Konzertharfe" }, { "Vokal-Pad", "Flügel mit Fläche", "" }, { "", "", "shaker-klein", "" }, 0.3f, 'w' },
        { "Elektro-Efeu", { "acid", "stab332", "cross", "", "hook", "" }, { "", "", "" }, { "", "Falter-Lead", "" }, { "808-kurz", "hat-808", "shaker-808", "clap-808" }, 0.65f, 'n' },
        { "Morgen danach", { "", "", "", "", "faden", "" }, { "Filz-Flügel", "", "" }, { "Warmes Pad", "Saxofon", "" }, { "808-rund", "hat-becken", "shaker-gross", "" }, 0.35f, 'n' },
        { "Morgenröte über Ibiza", { "roll", "gate", "trance", "", "hymne", "" }, { "", "", "" }, { "", "", "" }, { "909-klassisch", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'l' },
        { "Sonnenwende", { "roll", "gate", "up16", "", "hymne", "trance" }, { "", "", "" }, { "Chor-Pad", "Vokal-Lead", "Glitzer-Arp" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'l' },
        { "Goa-Farn", { "acid", "dubchord", "trance", "", "rave", "cross" }, { "", "", "" }, { "", "Falter-Lead", "Laser" }, { "909-kurz", "hat-909", "shaker-808", "" }, 0.8f, 'l' },
        { "Weitblick", { "offbass", "atem", "schwebung", "", "hymne", "" }, { "", "", "" }, { "Schwebender Falter", "Weicher Lead", "" }, { "909-lang", "hat-909", "shaker-klein", "clap-808" }, 0.5f, 'l' },
        { "Rooftop", { "deep", "housestab", "tropen", "", "ruf", "" }, { "FM-Piano 81", "", "Holz-Marimba" }, { "Streicher", "Saxofon", "" }, { "909-klassisch", "hat-909", "shaker-cabasa", "clap-haende" }, 0.6f, 'n' },
        { "Orgelhof", { "bounce", "housestab", "offpluck", "", "hook", "" }, { "Pfeifenorgel", "", "" }, { "", "Vokal-Lead", "" }, { "909-kurz", "hat-909", "shaker-cabasa", "clap-909" }, 0.6f, 'n' },
        { "Sonntag im Garten", { "garage", "anticipate", "tropen", "", "ruf", "" }, { "Flügel", "Saitenbass", "Echte Kalimba" }, { "Warmes Pad", "Vibraphon", "" }, { "808-rund", "hat-becken", "shaker-gross", "clap-haende" }, 0.45f, 'n' },
        { "Disco-Dahlie", { "bounce", "housestab", "offpluck", "", "hook", "trance" }, { "", "", "" }, { "Streicher", "Saxofon", "Tropen-Zupfer" }, { "909-klassisch", "hat-becken", "shaker-cabasa", "clap-haende" }, 0.7f, 'n' },
        { "Betonblüte", { "warehouse", "dubchord", "puls", "", "", "rave" }, { "", "", "" }, { "Schwebender Falter", "", "Laser" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'l' },
        { "Kellergeist", { "acid", "dubchord", "rave", "", "", "" }, { "", "", "Stahlgitter" }, { "Sprechendes Pad", "", "" }, { "909-lang", "hat-909", "", "clap-909" }, 0.7f, 'l' },
        { "Stille Halle", { "minimal", "dubchord", "bubble", "", "faden", "" }, { "", "", "Röhrenglocken" }, { "Eisfläche", "Gestrichenes Vibraphon", "" }, { "808-kurz", "hat-808", "shaker-klein", "" }, 0.35f, 'l' },
        { "Melodischer Mohn", { "offbass", "sidechain", "schwebung", "", "synthlead", "" }, { "", "", "" }, { "Chor-Pad", "Trance-Zupfer", "" }, { "909-klassisch", "hat-909", "shaker-808", "clap-909" }, 0.55f, 'l' },
        { "Zuckerwatte", { "future", "futurechop", "up16", "", "stolper", "" }, { "", "", "Handglocken" }, { "Vokal-Pad", "Rechteck-Lead", "" }, { "808-lang", "hat-808", "shaker-klein", "clap-808" }, 0.65f, 'n' },
        { "Wolkenschaum", { "future", "futurechop", "tropen", "", "faden", "cascade" }, { "", "", "" }, { "Glas-Pad", "Vokal-Lead", "Spieluhr" }, { "808-rund", "hat-808", "shaker-klein", "clap-haende" }, 0.5f, 'n' },
        { "Neonregen", { "halbzeit", "futurechop", "chip", "", "stolper", "" }, { "", "", "" }, { "", "", "" }, { "808-tief", "hat-808", "shaker-808", "clap-808" }, 0.75f, 'n' },
        { "Blütenregen", { "future", "sidechain", "cascade", "", "hook", "bubble" }, { "", "", "Konzertharfe" }, { "Streicher", "Flügel mit Fläche", "Spieluhr" }, { "808-kurz", "hat-808", "shaker-gross", "clap-haende" }, 0.45f, 'w' },
        { "Feuerwerk", { "festival", "stab332", "up16", "", "festlead", "" }, { "", "", "" }, { "", "", "" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'n' },
        { "Drachenfrucht", { "bounce", "futurechop", "tropen", "", "tropen", "bubble" }, { "", "", "" }, { "", "Holz-Marimba", "Glitzer-Arp" }, { "909-klassisch", "hat-808", "shaker-gross", "clap-haende" }, 0.65f, 'n' },
        { "Glutnest", { "festival", "housestab", "rave", "", "hook", "" }, { "", "Yaya-Bass", "" }, { "", "Falter-Lead", "" }, { "808-tief", "hat-909", "shaker-808", "clap-909" }, 0.65f, 'n' },
        { "Herzschlag", { "offbass", "sidechain", "trance", "", "hymne", "" }, { "", "", "Gezupfte Saite" }, { "Chor-Pad", "Weicher Lead", "" }, { "909-klassisch", "hat-909", "shaker-808", "clap-909" }, 0.55f, 'l' },
        { "Laserlilie", { "electro", "housestab", "cross", "", "festlead", "chip" }, { "", "", "" }, { "Supersaw", "Vokal-Lead", "Laser" }, { "909-kurz", "hat-909", "shaker-808", "clap-909" }, 0.7f, 'n' },
        { "Sommerloch", { "bounce", "anticipate", "tropen", "", "tropen", "" }, { "Flügel", "", "Holz-Marimba" }, { "Warmes Pad", "Tropen-Zupfer", "" }, { "808-rund", "hat-808", "shaker-gross", "clap-haende" }, 0.55f, 'n' },
        { "Trapdoor-Distel", { "halbzeit", "atem", "glitch", "", "hook", "cascade" }, { "", "", "Handglocken" }, { "", "Rechteck-Lead", "Spieluhr" }, { "808-lang", "hat-808", "", "clap-808" }, 0.85f, 'n' },
        { "Zugabe", { "roll", "gate", "trance", "", "festlead", "up16" }, { "", "", "" }, { "", "", "" }, { "909-lang", "hat-909", "shaker-808", "clap-909" }, 0.75f, 'l' },
        { "Glasfaser", { "deep", "dubchord", "bubble", "", "faden", "offpluck" }, { "", "", "Glasharfe" }, { "Eisfläche", "Vibraphon", "Echte Kalimba" }, { "808-kurz", "hat-808", "shaker-klein", "clap-808" }, 0.45f, 'l' },
        { "Nachtbus", { "synthwave", "sidechain", "schwebung", "", "synthlead", "chip" }, { "", "", "" }, { "", "", "" }, { "909-klassisch", "hat-808", "shaker-808", "clap-808" }, 0.55f, 'n' },
        { "Modularmoos", { "", "atem", "+", "", "+", "+" }, { "", "", "Gläserner Falter" }, { "Schwebender Falter", "Falter-Lead", "Laser" }, { "808-rund", "hat-808", "shaker-klein", "" }, 0.45f, 'w' },
        { "Kupferdraht", { "minimal", "dubchord", "puls", "", "", "rave" }, { "", "Klick-Bass", "Stahlgitter" }, { "Dub-Akkord", "", "Glitzer-Arp" }, { "909-hart", "hat-909", "shaker-808", "clap-909" }, 0.65f, 'l' },
        { "Regenrinne", { "deep", "anticipate", "bubble", "", "ruf", "" }, { "Filz-Flügel", "", "Echte Kalimba" }, { "Streicher", "E-Piano", "" }, { "808-rund", "hat-becken", "shaker-gross", "clap-haende" }, 0.4f, 'n' },
        { "Polarlicht", { "", "atem", "cascade", "", "faden", "bubble" }, { "", "", "Konzertharfe" }, { "Hauchsaite", "Weicher Lead", "Spieluhr" }, { "", "hat-808", "shaker-klein", "" }, 0.3f, 'w' },
        { "Breakbeet", { "garage", "housestab", "+", "", "stolper", "" }, { "", "Yaya-Bass", "" }, { "", "Rechteck-Lead", "" }, { "808-tief", "hat-909", "shaker-cabasa", "clap-909" }, 0.75f, 'n' },
        { "Datenstrom", { "electro", "dubchord", "chip", "", "+", "glitch" }, { "", "", "Stahlgitter" }, { "Dunkles Pad", "Schmaler Puls", "Arp-Pluck" }, { "909-kurz", "hat-808", "shaker-808", "clap-808" }, 0.75f, 'n' },
    };
    for (const auto& s : all) if (std::string_view (s.name) == name) return &s;
    return nullptr;
}
} // namespace km
