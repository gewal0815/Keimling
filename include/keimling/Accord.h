// One harmony and one grid for everything that plays together. Every track is written on
// its own (by the arranger, a sequence, a language model); here they are made to agree,
// note by note, whatever they came from:
//
// - Pad and notes set by hand stand first, then bass and arpeggio, then the added voices:
//   a track that joins gives way to those that are there.
// - A note that carries (on the beat, or longer than half a beat) belongs to the chord.
//   Only a short one between the beats may pass through the key, and only in steps.
// - No two notes rub as a semitone or a minor ninth. The later one moves to the nearest
//   note of the chord that is free, or stays silent.
// - Nothing rings into a chord it does not belong to, and only the bass plays low.
#pragma once

#include "Voices.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace keimling {

struct PlayNote {
    int pitch;
    double startBeat;    // 0 <= startBeat < loop length
    double lengthBeats;  // > 0, may ring over the loop end
    int velocity;        // 1..127
    Part part;
};

namespace accord {

constexpr double kLate = 0.13;     // a swung note still belongs to the step before it
constexpr int kBassLow = 28, kBassHigh = 55, kOthersLow = 48, kHigh = 100;

inline bool rubs(int a, int b) { return std::abs(a - b) % 12 == 1 && std::abs(a - b) < 26; }
inline bool together(const PlayNote& a, const PlayNote& b) {
    return std::min(a.startBeat + a.lengthBeats, b.startBeat + b.lengthBeats) - std::max(a.startBeat, b.startBeat) > 0.04;
}
// On the beat, swing aside.
inline bool onBeat(double at) { const double x = at - std::floor(at + 1e-6); return x < 0.03; }
// A note between the beats, short enough to pass by.
inline bool light(const PlayNote& n) { return !onBeat(n.startBeat) && n.lengthBeats <= 0.55; }

// `written`: notes someone set by hand. They never move, the others go around them.
inline void settle(std::vector<PlayNote>& notes, const Arrangement& a, const std::vector<PlayNote>& written = {}) {
    if (a.chords.empty()) return;
    const double end = a.loopLengthBeats();
    std::vector<PlayNote> placed;
    placed.reserve(notes.size() + written.size());
    for (const auto& n : written) if (n.part != Part::Kick) placed.push_back(n);
    const size_t fixed = placed.size();
    std::vector<std::vector<size_t>> inBar(size_t(a.bars) + 2);  // who sounds in which bar
    auto remember = [&](size_t i) {
        const auto& n = placed[i];
        for (int b = int(n.startBeat / a.beatsPerBar); b <= int((n.startBeat + n.lengthBeats) / a.beatsPerBar) && b < int(inBar.size()); ++b) inBar[size_t(b)].push_back(i);
    };
    for (size_t i = 0; i < fixed; ++i) remember(i);
    auto free = [&](const PlayNote& n, int pitch) {
        for (int b = int(n.startBeat / a.beatsPerBar); b <= int((n.startBeat + n.lengthBeats) / a.beatsPerBar) && b < int(inBar.size()); ++b)
            for (size_t i : inBar[size_t(b)])
                if (rubs(placed[i].pitch, pitch) && together(placed[i], n)) return false;
        return true;
    };
    auto keep = [&](const PlayNote& n) { placed.push_back(n); remember(placed.size() - 1); };
    // Ends where a chord begins that the note does not belong to.
    auto cut = [&](PlayNote& n, size_t c) {
        const double until = n.startBeat + n.lengthBeats;
        for (size_t k = c + 1; k < a.chords.size() && a.chords[k].startBeat < until - 0.02; ++k)
            if (!voices::inChord(a.chords[k].chord, n.pitch)) { n.lengthBeats = std::max(0.05, a.chords[k].startBeat - n.startBeat); return; }
        // Over the seam the first chord follows.
        if (until > end + 0.02 && !voices::inChord(a.chords.front().chord, n.pitch)) n.lengthBeats = std::max(0.05, end - n.startBeat);
    };
    for (Part part : {Part::Pad, Part::Bass, Part::Arp, Part::Harmony, Part::Melody, Part::Arp2}) {
        std::vector<PlayNote> mine;
        for (const auto& n : notes) if (n.part == part) mine.push_back(n);
        std::stable_sort(mine.begin(), mine.end(), [](const auto& x, const auto& y) { return x.startBeat < y.startBeat; });
        const bool bass = part == Part::Bass;
        const int lowest = bass ? kBassLow : kOthersLow, highest = bass ? kBassHigh : kHigh;
        int last = -1;
        for (size_t i = 0; i < mine.size(); ++i) {
            auto n = mine[i];
            while (n.pitch < lowest) n.pitch += 12;
            while (n.pitch > highest) n.pitch -= 12;
            const size_t c = voices::chordAt(a, n.startBeat + kLate);
            const auto& chord = a.chords[c].chord;
            cut(n, c);
            if (part == Part::Pad) {
                // Inside the chord the root goes first, the bass has it.
                bool drop = !voices::inChord(chord, n.pitch) || !free(n, n.pitch);
                for (size_t j = 0; j < mine.size() && !drop; ++j) {
                    if (mine[j].startBeat > n.startBeat + 0.3) break;
                    int other = mine[j].pitch;
                    while (other < lowest) other += 12;
                    drop = j != i && std::abs(mine[j].startBeat - n.startBeat) < 0.3 && rubs(other, n.pitch) && (n.pitch - chord.rootPc) % 12 == 0;
                }
                const bool twice = std::any_of(placed.begin() + long(fixed), placed.end(), [&](const auto& p) { return p.pitch == n.pitch && std::abs(p.startBeat - n.startBeat) < 1e-6; });
                if (!drop && !twice) keep(n);
                continue;
            }
            // The bass names the chord.
            if (bass && std::abs(n.startBeat - a.chords[c].startBeat) < kLate) {
                const int d = ((chord.rootPc - n.pitch) % 12 + 12) % 12;
                n.pitch += d > 6 ? d - 12 : d;
                while (n.pitch < lowest) n.pitch += 12;
                n.lengthBeats = mine[i].lengthBeats;
                cut(n, c);
            }
            const int next = i + 1 < mine.size() ? mine[i + 1].pitch : -1;
            const auto step = [](int x, int y) { return x >= 0 && y >= 0 && std::abs(x - y) <= 2; };
            const bool passes = light(n) && voices::inKey(a, n.pitch) && (step(last, n.pitch) || step(n.pitch, next));
            if ((!voices::inChord(chord, n.pitch) && !passes) || !free(n, n.pitch)) {
                const bool up = last >= 0 && n.pitch > last;
                int found = -1;
                for (int d = 0; d <= 9 && found < 0; ++d)
                    for (int sign : {up ? 1 : -1, up ? -1 : 1}) {
                        const int p = n.pitch + sign * d;
                        if (p < lowest || p > highest || !voices::inChord(chord, p) || !free(n, p)) continue;
                        found = p;
                        break;
                    }
                if (found < 0) continue;
                n.pitch = found;
                n.lengthBeats = mine[i].lengthBeats;
                cut(n, c);
                if (!free(n, n.pitch)) continue;
            }
            last = n.pitch;
            keep(n);
        }
    }
    notes.erase(std::remove_if(notes.begin(), notes.end(), [](const auto& n) { return n.part != Part::Kick; }), notes.end());
    notes.insert(notes.end(), placed.begin() + long(fixed), placed.end());
}

// How well the tracks agree in one bar, measured: for the AI's report and the tests.
struct Report { double foreign = 0.0, rub = 0.0, late = 0.0; int notes = 0; };   // shares 0..1
inline Report measure(const std::vector<PlayNote>& notes, const Arrangement& a, double from, double to) {
    Report r;
    double carried = 0.0, off = 0.0, sum = 0.0, bad = 0.0;
    int lateNotes = 0;
    std::vector<const PlayNote*> here;
    for (const auto& n : notes) {
        if (n.part == Part::Kick || n.startBeat >= to || n.startBeat + n.lengthBeats <= from) continue;
        here.push_back(&n);
        if (n.startBeat < from - 1e-6) continue;
        ++r.notes;
        const double grid = n.startBeat * 4.0;
        lateNotes += std::abs(grid - std::round(grid)) > 0.02 ? 1 : 0;
        const auto& chord = a.chords[voices::chordAt(a, n.startBeat + kLate)].chord;
        carried += n.lengthBeats;
        if (!voices::inChord(chord, n.pitch) && !light(n)) off += n.lengthBeats;
    }
    for (double t = from + 0.06; t < to; t += 0.125) {
        bool rub = false;
        for (size_t i = 0; i < here.size() && !rub; ++i)
            for (size_t j = 0; j < i && !rub; ++j) {
                auto on = [&](const PlayNote* n) { return n->startBeat <= t && n->startBeat + n->lengthBeats > t; };
                rub = on(here[i]) && on(here[j]) && rubs(here[i]->pitch, here[j]->pitch) && together(*here[i], *here[j]);
            }
        sum += 1.0;
        bad += rub ? 1.0 : 0.0;
    }
    r.foreign = carried > 0.0 ? off / carried : 0.0;
    r.rub = sum > 0.0 ? bad / sum : 0.0;
    r.late = r.notes > 0 ? double(lateNotes) / r.notes : 0.0;
    return r;
}

}  // namespace accord
}  // namespace keimling
