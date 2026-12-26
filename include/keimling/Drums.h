// Hi-hat, shaker and clap around a four-on-the-floor kick. The patterns are not taken
// from a list: they grow out of the piece. Every sixteenth of two bars is weighed by how
// much the other parts play there. Hats go where the song leaves gaps, the shaker leans
// on the places where it plays, and the clap answers on two and four with a push towards
// the next phrase. So every song gets drums that belong to it, and new notes move them.
#pragma once

#include "Voices.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace keimling {

constexpr int kNumDrums = 3;                                         // hat, shaker, clap; the kick has its own settings
constexpr int kClapNote = 39, kHatNote = 42, kOpenHatNote = 46, kShakerNote = 70;  // as in General MIDI
constexpr std::array<int, kNumDrums> kDrumNotes{kHatNote, kShakerNote, kClapNote};

struct DrumPiece {
    bool on = true;
    float level = 0.6f;     // 0..1
    float density = 0.5f;   // 0..1, how much it plays
    std::string sample;     // "" = the first one of its kind
};

inline bool isDrumNote(int pitch) { return pitch == kKickNote || pitch == kClapNote || pitch == kHatNote || pitch == kOpenHatNote || pitch == kShakerNote; }
// Index into the pieces, -1 = kick.
inline int drumOf(int pitch) { return pitch == kHatNote || pitch == kOpenHatNote ? 0 : pitch == kShakerNote ? 1 : pitch == kClapNote ? 2 : -1; }

namespace drums {

// `played`: what the other parts play, before swing. energy 0..1 comes from the phase.
inline std::vector<NoteEvent> grow(const Arrangement& a, const std::vector<NoteEvent>& played, const std::array<DrumPiece, kNumDrums>& set, double energy, uint64_t seed) {
    std::vector<NoteEvent> out;
    const int steps = a.beatsPerBar * 4, bars = a.bars;
    if (steps < 4 || bars < 1) return out;
    std::vector<double> busy(size_t(steps) * 2, 0.0);
    double most = 1e-9;
    for (const auto& n : played) {
        if (n.part == Part::Pad || n.part == Part::Kick) continue;
        const long k = std::lround(n.startBeat * 4.0);
        if (k < 0) continue;
        auto& b = busy[size_t(k) % busy.size()];
        b += n.part == Part::Bass ? 1.2 : 1.0;
        most = std::max(most, b);
    }
    for (auto& b : busy) b /= most;
    auto dice = [&](uint64_t what, uint64_t k) { return double(detail::mix(seed ^ what, k) % 4096) / 4096.0; };
    auto add = [&](int bar, int step, double length, int pitch, double vel) {
        out.push_back({pitch, bar * double(a.beatsPerBar) + step * 0.25, length, std::clamp(int(std::lround(vel)), 1, 127), Part::Kick});
    };
    const double calm = 0.35 + 0.65 * std::clamp(energy, 0.0, 1.0);
    const int openBar = dice(0x0FE4, 1) < 0.5 ? 1 : 0;       // one open hat every two bars
    const int openStep = 2 + 4 * int(dice(0x0FE4, 2) * a.beatsPerBar);
    for (int bar = 0; bar < bars; ++bar) {
        const bool phraseEnd = bar % 4 == 3, turn = bar % 8 == 7;
        if (set[0].on) {
            // The off-beat always stands; the rest goes where the song leaves the most room.
            const size_t first = size_t((bar % 2) * steps);
            std::vector<std::pair<double, int>> room;
            for (int s = 0; s < steps; ++s)
                if (s % 4 != 2) room.push_back({busy[first + size_t(s)] + (s % 4 == 0 ? 0.35 : 0.0) + 0.2 * dice(0x4A7, first + size_t(s)), s});
            std::sort(room.begin(), room.end());
            room.resize(std::min(room.size(), size_t(std::lround(0.72 * steps * double(set[0].density) * calm))));
            for (int s = 0; s < steps; ++s) {
                const size_t k = first + size_t(s);
                const bool off = s % 4 == 2, on = s % 4 == 0;
                if (!off && std::none_of(room.begin(), room.end(), [&](const auto& r) { return r.second == s; })) continue;
                const bool open = off && bar % 2 == openBar && s == openStep && energy > 0.4 && set[0].density > 0.3f;
                add(bar, s, open ? 0.5 : 0.12, open ? kOpenHatNote : kHatNote, open ? 84 : off ? 92 : on ? 58 : 48 + 20 * dice(0x4A8, k));
            }
        }
        if (set[1].on) {
            const double want = double(set[1].density) * calm;
            for (int s = 0; s < steps; ++s) {
                const size_t k = size_t((bar % 2) * steps + s);
                if (s % 2 == 1 && want < 0.3) continue;               // calm: eighths, else sixteenths
                if (want < 0.12 && s % 4 != 2) continue;
                add(bar, s, 0.12, kShakerNote, (s % 4 == 2 ? 78 : s % 4 == 0 ? 62 : 44) + 20 * busy[k]);
            }
        }
        if (set[2].on) {
            for (int beat = 1; beat < a.beatsPerBar; beat += 2) add(bar, beat * 4, 0.2, kClapNote, 100);
            const double want = double(set[2].density) * calm;
            if (phraseEnd && want > 0.3) add(bar, steps - 1, 0.12, kClapNote, 58);
            if (turn && want > 0.45) { add(bar, steps - 6, 0.12, kClapNote, 50); add(bar, steps - 3, 0.12, kClapNote, 70); }
            if (want > 0.7 && bar % 2 == 1) add(bar, 7, 0.12, kClapNote, 42);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const NoteEvent& x, const NoteEvent& y) { return x.startBeat < y.startBeat; });
    return out;
}

}  // namespace drums
}  // namespace keimling
