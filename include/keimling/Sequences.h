// Sequences: short step patterns that know no pitches, only places in the chord. The
// same sequence therefore fits every chord, every key and every bar, also where the
// chord changes inside the bar.
//
// One character is a sixteenth:
//   0 1 2 3   root, third, fifth, seventh (triads: the octave) of the chord that sounds
//   a b c d   the same an octave higher      A B C D   an octave lower
//   < >       a step of the scale below / above the note before, a passing note
//   -         the note rings on              .         silence
// For the pad every note character strikes the whole chord. '!' in front is an accent.
//
// "grown:<n>" is no entry of the list: rhythm, course and accents come from three
// different parents and are crossed and mutated by the number n.
#pragma once

#include "Voices.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace keimling {

struct Sequence {
    const char* id;
    const char* name;    // UTF-8, German
    const char* group;   // style
    int lanes;           // bit per lane it is made for
    const char* steps;   // 16 characters a bar, 1, 2 or 4 bars
};

namespace sequences {
constexpr int kBassSeq = 1, kPadSeq = 2, kLeadSeq = 1 << 4, kArpSeq = (1 << 2) | (1 << 5), kHighSeq = kArpSeq | kLeadSeq;

inline const std::vector<Sequence>& list() {
    static const std::vector<Sequence> all = {
        // Bass
        {"roll", "Rollender Bass", "EDM", kBassSeq, "..00..00..00..00"},
        {"offbass", "Offbeat-Bass", "EDM", kBassSeq, "..!0-..!0-..!0-..!a-"},
        {"festival", "Festival-Bass", "EDM", kBassSeq, "!0--0--0-..0-0-a.!0--0--0-..0-a-2."},
        {"bounce", "Hüpfer", "EDM", kBassSeq, "!0.a.0.a.0.a.0.a."},
        {"future", "Future-Schub", "Future Bass", kBassSeq, "!0-----0--0--0---!0-----0---0-2-3-"},
        {"garage", "Garage", "House", kBassSeq, "!0--..0.a...0--2.!0--..0.a...3.2.."},
        {"deep", "Tiefer Gang", "House", kBassSeq, "!0-....0..2-..a..!0-....0..3-..2.."},
        {"acid", "Säure", "Elektronisch", kBassSeq, "!00a0.0b.!0a.00.3.!00a0.0b.!0a.3a.<."},
        {"minimal", "Minimal", "Techno", kBassSeq, "!0..0..0...0.0...!0..0..0..a..0.0."},
        {"warehouse", "Lagerhalle", "Techno", kBassSeq, "!0.000.000.000.00"},
        {"electro", "Electro", "Elektronisch", kBassSeq, "!0..0..a.0.0.a.0.!0..0..a.0.3.2.>."},
        {"halbzeit", "Halbzeit", "Trap", kBassSeq, "!0-------..0-0.a-!0-------....2---"},
        {"synthwave", "Nachtfahrt", "Synthwave", kBassSeq, "!0.0.0.0.!0.0.a.0."},
        // Pad: the whole chord
        {"gate", "Trance-Gate", "Trance", kPadSeq, "!0.00.0.0!0.00.0.0"},
        {"stab332", "Stiche 3-3-2", "EDM", kPadSeq, "!0-.!0-.!0-!0-.!0-.!0-"},
        {"housestab", "House-Stiche", "House", kPadSeq, "..!0..0.....0..0...!0..0.....0-..."},
        {"sidechain", "Pumpende Fläche", "EDM", kPadSeq, ".0--.0--.0--.0--"},
        {"dubchord", "Dub-Echo", "Techno", kPadSeq, "...!0-.....0-......!0-.....0-..0-."},
        {"futurechop", "Future-Schnitt", "Future Bass", kPadSeq, "!0--0--0-0.00-0-.!0--0--0-..0-0-0."},
        {"atem", "Atem", "Ambient", kPadSeq, "0-------------..0---------------"},
        {"anticipate", "Vorweg", "House", kPadSeq, "!0-----0-..0---0-"},
        // Arpeggio and lead
        {"up16", "Treppe hoch", "Trance", kArpSeq, "!0123!0123!0123!0123"},
        {"trance", "Trance-Lauf", "Trance", kHighSeq, "!0.2.a.2.1.2.a.b.!0.2.a.2.b.a.2.1."},
        {"offpluck", "Offbeat-Zupfer", "House", kHighSeq, "..!2...a...b...a."},
        {"cross", "Kreuzrhythmus", "Elektronisch", kArpSeq, "!0..1..!2..a..!2..1"},
        {"bubble", "Blasen", "Elektronisch", kArpSeq, "!0.a.1..b.2.a..1.!0.a.2..c.1.b..2."},
        {"glitch", "Splitter", "Elektronisch", kArpSeq, "!00.2..aa.1.b..2.!0.22..a.1a..c.b."},
        {"cascade", "Kaskade", "Ambient", kArpSeq, "!c.b.a.2.1.0.1.2.!d.c.b.a.2.1.2.a."},
        {"chip", "Chip-Triller", "Elektronisch", kArpSeq, "!02a02a02a02a02a0"},
        {"festlead", "Festival-Ruf", "EDM", kLeadSeq, "!a-.a-.b-a-.2-.1-!a-.a-.c-b-.>-a--"},
        {"hook", "Haken", "EDM", kLeadSeq, "!2-.a..b-..a.2...!2-.a..c-..b.a..."},
        {"ruf", "Ruf und Antwort", "House", kLeadSeq, "!a--.b-a-........!2-.1-2-..>-0-..."},
        {"hymne", "Hymne", "Trance", kLeadSeq, "!a-----b-c-----b-!a-----2-1---2---"},
        {"faden", "Goldener Faden", "Ambient", kLeadSeq, "2-------1-------a-----------b---"},
        {"stolper", "Stolperer", "Future Bass", kLeadSeq, "!a.a..b.a.2..a.b.!c.c..b.a.b..2..."},
        {"synthlead", "Neonlinie", "Synthwave", kLeadSeq, "!a---2-a-b-----a-!c---b-a-2-------"},
        {"rave", "Rave-Signal", "Techno", kHighSeq, "!0..0..0.1..1..1.!2..2..2.1..1..<."},
        {"puls", "Puls", "Techno", kArpSeq, "!0.0.0.0.!0.0.0.0."},
        {"schwebung", "Schwebung", "Synthwave", kArpSeq, "!0.2.a.b.a.2.0.2.!0.2.a.c.b.a.2.1."},
        {"tropen", "Tropenholz", "House", kHighSeq, "!a..2..a...b.a.2.!a..2..b...a.2..."},
    };
    return all;
}

struct Step { int at, length, degree, octave, pass; bool accent; };   // sixteenths; pass: -1/+1 = step of the scale
struct Pattern { int bars = 1; std::vector<Step> steps; };

inline Pattern read(const char* text) {
    Pattern p;
    int at = 0;
    bool accent = false;
    for (const char* c = text; *c != 0; ++c) {
        if (*c == '!') { accent = true; continue; }
        if (*c == '-') { if (!p.steps.empty()) ++p.steps.back().length; }
        else if (*c != '.') {
            Step s{at, 1, 0, 0, 0, accent};
            if (*c >= '0' && *c <= '3') s.degree = *c - '0';
            else if (*c >= 'a' && *c <= 'd') { s.degree = *c - 'a'; s.octave = 1; }
            else if (*c >= 'A' && *c <= 'D') { s.degree = *c - 'A'; s.octave = -1; }
            else if (*c == '<') s.pass = -1;
            else if (*c == '>') s.pass = 1;
            p.steps.push_back(s);
        }
        accent = false;
        ++at;
    }
    p.bars = std::max(1, (at + 15) / 16);
    return p;
}

inline const Sequence* find(const std::string& id) {
    for (const auto& s : list()) if (id == s.id) return &s;
    return nullptr;
}
inline bool grownId(const std::string& id) { return id.rfind("grown:", 0) == 0; }
inline bool known(const std::string& id) { return grownId(id) || find(id) != nullptr; }
inline std::string growId(uint64_t n) { return "grown:" + std::to_string(n % 1000000007ull); }

// Rhythm of one parent, course of another, accents of a third. Two bars; the second is a mutation of the first.
inline Pattern grow(uint64_t n, int lane) {
    std::vector<Pattern> parents;
    for (const auto& s : list()) if (s.lanes >> lane & 1) parents.push_back(read(s.steps));
    if (parents.empty()) for (const auto& s : list()) if (s.lanes & kLeadSeq) parents.push_back(read(s.steps));
    Rng r(detail::mix(n, 0x5E9Eu + uint64_t(lane)));
    auto parent = [&]() -> const Pattern& { return parents[size_t(r.range(0, int(parents.size()) - 1))]; };
    const auto &rhythm = parent(), &course = parent(), &weight = parent();
    Pattern out;
    out.bars = 2;
    const int turn = r.range(0, 3) * 2;                        // the course starts somewhere else
    for (const auto& s : rhythm.steps) {
        if (s.at >= 16) break;
        Step x = s;
        const auto& c = course.steps[(out.steps.size() + size_t(turn)) % course.steps.size()];
        x.degree = c.degree; x.octave = c.octave; x.pass = out.steps.empty() ? 0 : c.pass;
        x.length = std::min(x.length, 16 - x.at);
        x.accent = std::any_of(weight.steps.begin(), weight.steps.end(), [&](const Step& w) { return w.accent && w.at % 16 == s.at; });
        out.steps.push_back(x);
    }
    if (out.steps.empty()) out.steps.push_back({0, 2, 0, 0, 0, true});
    if (lane != 1 && out.steps.front().at > 0 && lane != 0) out.steps.insert(out.steps.begin(), {0, 1, 0, 0, 0, true});
    const auto first = out.steps;
    for (size_t i = 0; i < first.size(); ++i) {
        Step x = first[i];
        const bool late = x.at >= 8;
        if (i > 0 && late && r.chance(0.2)) continue;
        if (late && r.chance(0.45)) x.degree = r.range(0, 3);
        if (late && r.chance(0.2)) x.octave = std::clamp(x.octave + (r.chance(0.5) ? 1 : -1), 0, 1);
        x.at += 16;
        out.steps.push_back(x);
    }
    return out;
}

inline Pattern patternOf(const std::string& id, int lane) {
    if (grownId(id)) return grow(std::strtoull(id.c_str() + 6, nullptr, 10), lane);
    if (const auto* s = find(id)) return read(s->steps);
    return {};
}

// The sequence over the chords of the arrangement.
inline std::vector<NoteEvent> play(const Arrangement& a, const Pattern& p, int lane, double density, uint64_t seed) {
    std::vector<NoteEvent> out;
    if (a.chords.empty() || p.steps.empty() || lane < 0 || lane > 5) return out;
    static const int homes[] = {36, 60, 64, 62, 72, 76};       // lowest root per lane
    const Part part = partOfLane(lane);
    const double end = a.loopLengthBeats();
    std::vector<std::vector<int>> voicing(a.chords.size());     // what the pad really holds
    if (lane == 1)
        for (const auto& n : a.notes)
            if (n.part == Part::Pad) {
                auto& v = voicing[voices::chordAt(a, n.startBeat)];
                if (std::find(v.begin(), v.end(), n.pitch) == v.end()) v.push_back(n.pitch);
            }
    int last = homes[lane];
    for (int bar = 0; bar < a.bars; ++bar)
        for (size_t i = 0; i < p.steps.size(); ++i) {
            const auto& s = p.steps[i];
            if (s.at / 16 != bar % p.bars || s.at % 16 >= a.beatsPerBar * 4) continue;
            const int in = s.at % 16;
            // Light steps go first when it gets calmer; accents and the one always stay.
            const double light = s.accent || in == 0 ? 0.0 : in % 4 == 0 ? 0.15 : in % 2 == 0 ? 0.4 : 0.6;
            if (light + 0.3 * double(detail::mix(seed ^ 0x5E90u, i) % 1000) / 1000.0 > 0.3 + 1.4 * density) continue;
            const double at = bar * double(a.beatsPerBar) + in * 0.25;
            const size_t c = voices::chordAt(a, at);
            const auto& chord = a.chords[c].chord;
            double until = std::min(end, at + s.length * 0.25);
            const int vel = s.accent ? 104 : in % 4 == 0 ? 92 : 80;
            if (lane == 1) {
                if (c + 1 < a.chords.size()) until = std::min(until, a.chords[c + 1].startBeat);
                const auto& v = voicing[c].empty() ? chord.notes : voicing[c];
                for (int n : v) out.push_back({n, at, std::max(0.1, (until - at) * 0.95), vel - 6, part});
                continue;
            }
            int pitch;
            if (s.pass != 0) pitch = voices::scaleStep(a, last, s.pass);
            else {
                const auto& iv = chordTypes()[size_t(chord.typeIndex)].intervals;
                const int root = homes[lane] + ((chord.rootPc - homes[lane]) % 12 + 12) % 12 - (lane != 0 && ((chord.rootPc - homes[lane]) % 12 + 12) % 12 > 7 ? 12 : 0);
                pitch = root + (s.degree < int(iv.size()) ? iv[size_t(s.degree)] % 12 : 12) + 12 * s.octave;
            }
            for (size_t k = c + 1; k < a.chords.size() && a.chords[k].startBeat < until - 1e-9; ++k)
                if (!voices::inChord(a.chords[k].chord, pitch)) { until = a.chords[k].startBeat; break; }
            out.push_back({std::clamp(pitch, 0, 127), at, std::max(0.08, (until - at) * (s.length == 1 ? 0.75 : 0.95)), vel, part});
            last = pitch;
        }
    return out;
}

}  // namespace sequences
}  // namespace keimling
