// The voices that join bass, pad and arpeggio: Harmony (a singing counter-voice),
// Melody (a phrase with a motif, not arpeggiated) and Arp2 (an arpeggio in the gaps
// of the first one). They are written against what already plays, so adding one never
// changes the others:
//
// - Harmony looks for the path through all chords of the loop that sings best: small
//   steps, against the bass, thirds and sevenths rather than doubled roots. The path
//   closes over the loop seam.
// - Melody throws a rhythm and a contour for two bars. The phrase plays motif, motif
//   with another ending, contrast, way back. Heavy notes land on chord tones.
// - Arp2 only plays on steps the first arpeggio leaves free and runs against it.
#pragma once

#include "Arranger.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace keimling {

constexpr int kNumVoices = 3;  // Harmony, Melody, Arp2
constexpr int kNumLanes = 7;   // bass, pad, arp, harmony, melody, arp2, kick
constexpr int kAllLanes = (1 << kNumLanes) - 1;
constexpr int kKickNote = 36;

// Lanes count without gaps, parts are fixed numbers (part + 1 = MIDI channel).
inline int laneOf(Part p) {
    const int i = int(p);
    return i <= 2 ? i : i >= int(Part::Harmony) && i <= int(Part::Kick) ? i - int(Part::Harmony) + 3 : -1;
}
inline Part partOfLane(int lane) { return Part(lane < 3 ? lane : lane - 3 + int(Part::Harmony)); }

struct VoiceSettings {
    bool on = false;
    float level = 0.6f;     // 0..1
    float density = 0.5f;   // 0..1, how much it plays
    float feel = 0.5f;      // 0..1: harmony from held to moving, melody from calm to leaping, arp2 from short to long
    float gate = 0.5f;      // 0..1, note length: 0.5 as written, shorter below, tied above
    int octave = 0;         // -2..+2
    uint64_t dice = 0;      // its own dice: another line over the same chords
    std::string sound;      // as Seed::layerSounds
};

// A line someone composed for one part over the whole loop, by a language model for
// example. It is kept as an idea, not as fixed notes: wherever the chords change, every
// note finds its place in the chord that sounds then. Shorter lines repeat.
struct LineNote {
    int bar;
    double at, length;      // beats in the bar
    int pitch;              // from the key note, as HandNote::pitch
    float velocity;         // 0..1
};
struct Line { Part part = Part::Melody; int bars = 8; std::vector<LineNote> notes; };
// A pad is a chord and a kick a pulse, they have no line.
inline bool canHaveLine(Part p) { return laneOf(p) >= 0 && p != Part::Pad && p != Part::Kick; }

namespace voices {

inline bool inKey(const Arrangement& a, int pitch) {
    const int pc = ((pitch - a.keyPc) % 12 + 12) % 12;
    const auto& st = scaleSteps(a.scale);
    return std::find(st.begin(), st.end(), pc) != st.end();
}
inline bool inChord(const Chord& c, int pitch) {
    return std::any_of(c.notes.begin(), c.notes.end(), [&](int n) { return (n - pitch) % 12 == 0; });
}
// The nearest pitch that passes the test, upwards first when `up`.
template <class Ok>
int nearest(int pitch, bool up, Ok&& ok) {
    for (int d = 0; d < 12; ++d)
        for (int sign : {up ? 1 : -1, up ? -1 : 1})
            if (ok(pitch + sign * d)) return pitch + sign * d;
    return pitch;
}
inline int scaleStep(const Arrangement& a, int pitch, int steps) {
    const int dir = steps < 0 ? -1 : 1;
    for (int k = 0; k < std::abs(steps); ++k) {
        pitch += dir;
        while (!inKey(a, pitch)) pitch += dir;
    }
    return pitch;
}
// Index of the chord that sounds at this beat.
inline size_t chordAt(const Arrangement& a, double beat) {
    size_t c = 0;
    while (c + 1 < a.chords.size() && a.chords[c + 1].startBeat <= beat + 1e-6) ++c;
    return c;
}

inline std::vector<NoteEvent> harmony(const Arrangement& a, const VoiceSettings& v, double density, uint64_t seed) {
    std::vector<NoteEvent> out;
    const size_t n = a.chords.size();
    if (n == 0) return out;
    const uint64_t dice = detail::mix(seed, v.dice ^ 0xA11Cu);
    const int centre = 67;
    std::vector<std::vector<int>> can(n);
    for (size_t i = 0; i < n; ++i) {
        for (int p = centre - 9; p <= centre + 9; ++p)
            if (inChord(a.chords[i].chord, p)) can[i].push_back(p);
        if (can[i].empty()) can[i].push_back(centre);
    }
    auto own = [&](size_t i, int p) {
        const auto& c = a.chords[i].chord;
        const int iv = ((p - c.rootPc) % 12 + 12) % 12;
        const double colour = iv == 0 ? 0.9 : iv == 7 ? 0.5 : iv == 3 || iv == 4 ? 0.0 : 0.15;
        Rng r(detail::mix(dice, uint64_t(i % 8) * 64 + uint64_t(p)));  // the dice decide between equals, alike every 8 chords
        return colour + 0.05 * std::abs(p - centre) + 0.9 * r.uniform();
    };
    auto step = [&](size_t i, int p, size_t j, int q) {
        const int d = std::abs(q - p);
        double cost = d == 0 ? 0.35 : d <= 2 ? 0.0 : d <= 4 ? 0.6 : 0.6 + 0.45 * (d - 4);
        int bass = ((a.chords[j].chord.rootPc - a.chords[i].chord.rootPc) % 12 + 12) % 12;
        if (bass > 6) bass -= 12;
        if (bass * (q - p) > 0) {  // the same way as the bass, worst into an octave or a fifth
            const int iv = ((q - a.chords[j].chord.rootPc) % 12 + 12) % 12;
            cost += iv == 0 || iv == 7 ? 1.0 : 0.25;
        }
        return cost;
    };
    // Best path for every start; the way back into the start counts too.
    std::vector<int> line(n, centre);
    double best = 1e18;
    for (size_t s = 0; s < can[0].size(); ++s) {
        std::vector<std::vector<size_t>> from(n);
        std::vector<double> cost(can[0].size(), 1e17);
        cost[s] = own(0, can[0][s]);
        for (size_t i = 1; i < n; ++i) {
            std::vector<double> next(can[i].size(), 1e18);
            from[i].assign(can[i].size(), 0);
            for (size_t k = 0; k < can[i].size(); ++k) {
                const double o = own(i, can[i][k]);
                for (size_t j = 0; j < can[i - 1].size(); ++j)
                    if (const double c = cost[j] + step(i - 1, can[i - 1][j], i, can[i][k]) + o; c < next[k]) { next[k] = c; from[i][k] = j; }
            }
            cost = std::move(next);
        }
        for (size_t k = 0; k < cost.size(); ++k) {
            const double c = n > 1 ? cost[k] + step(n - 1, can[n - 1][k], 0, can[0][s]) : cost[k];
            if (c >= best || (n == 1 && k != s)) continue;
            best = c;
            size_t at = k;
            for (size_t i = n; i-- > 0;) {
                line[i] = can[i][at];
                if (i > 0) at = from[i][at];
            }
        }
    }
    static const double keep[4] = {0.0, 0.3, 0.12, 0.42};  // which bars of a phrase it leaves first
    for (size_t i = 0; i < n; ++i) {
        const auto& c = a.chords[i];
        if (density < keep[c.bar % 4]) continue;
        const int now = line[i], next = line[(i + 1) % n];
        Rng r(detail::mix(dice, 0x9000u + uint64_t(c.bar % 4) * 16 + uint64_t(std::lround((c.startBeat - c.bar * a.beatsPerBar) * 4.0))));
        const double L = c.lengthBeats;
        const bool moves = L >= 2.0 && r.uniform() < double(v.feel);
        if (moves) {  // leaves for the last beat over a neighbour towards the next note
            const int over = next == now ? scaleStep(a, now, r.chance(0.5) ? 1 : -1) : scaleStep(a, now, next > now ? 1 : -1);
            const double turn = L >= 4.0 && v.feel > 0.6f && r.chance(0.5) ? L - 2.0 : L - 1.0;
            out.push_back({now, c.startBeat, turn, 78, Part::Harmony});
            out.push_back({over, c.startBeat + turn, L - turn, 70, Part::Harmony});
        } else if (!out.empty() && i > 0 && out.back().pitch == now && v.feel < 0.75f &&
                   std::abs(out.back().startBeat + out.back().lengthBeats - c.startBeat) < 1e-6 && out.back().lengthBeats + L <= 8.0) {
            out.back().lengthBeats += L;  // a common tone is held
        } else {
            out.push_back({now, c.startBeat, L, 78, Part::Harmony});
        }
    }
    if (density > 0.75) {  // a second voice below it
        const size_t count = out.size();
        for (size_t i = 0; i < count; ++i) {
            const auto x = out[i];
            const auto& c = a.chords[chordAt(a, x.startBeat)];
            for (int p = x.pitch - 3; p >= x.pitch - 9; --p)
                if (inChord(c.chord, p) && inChord(c.chord, x.pitch) && x.lengthBeats <= c.lengthBeats + 1e-6) {
                    out.push_back({p, x.startBeat, x.lengthBeats, 66, Part::Harmony});
                    break;
                }
        }
    }
    return out;
}

inline std::vector<NoteEvent> melody(const Arrangement& a, const VoiceSettings& v, double density, uint64_t seed) {
    std::vector<NoteEvent> out;
    if (a.chords.empty()) return out;
    const uint64_t dice = detail::mix(seed, v.dice ^ 0x3E10u);
    struct Hit { int at, length, step; };  // sixteenths in two bars, steps of the scale around the centre
    auto motif = [&](uint64_t which) {
        Rng r(detail::mix(dice, which));
        std::vector<Hit> m;
        // Longer values when it is sparse. The line breathes at the end of its two bars.
        const double busy = std::clamp(density, 0.0, 1.0);
        int at = r.weighted({0.6, 0.25 * busy + 0.05, 0.2}) * 2;
        const int end = busy < 0.35 ? 24 : 28;
        int step = r.range(-1, 3), dir = r.chance(0.6) ? 1 : -1;
        while (at < end) {
            const std::vector<double> w{0.55 * busy * busy, 1.1 * busy, 0.9 * busy, 1.0, 0.5, 1.3 * (1.0 - busy), 1.0 * (1.0 - busy)};
            static const int values[] = {1, 2, 3, 4, 6, 8, 12};
            int len = values[size_t(std::max(0, r.weighted(w)))];
            if (at % 2 == 1) len = 1;  // a sixteenth is answered by its partner
            len = std::min(len, 32 - at);
            m.push_back({at, len, step});
            if (r.chance(0.3)) dir = -dir;
            int move = r.weighted({0.12, 0.6, 0.2 + 0.4 * double(v.feel), 0.35 * double(v.feel), 0.25 * double(v.feel)});
            if (std::abs(step + dir * move) > 5) dir = step > 0 ? -1 : 1;
            step += dir * move;
            at += len;
        }
        return m;
    };
    const auto statement = motif(1), other = motif(2);
    const auto ending = motif(3);
    const int centre = nearest(74, true, [&](int p) { return inKey(a, p); });
    const int bpb = a.beatsPerBar;
    int last = centre;
    for (int pair = 0; pair * 2 < a.bars; ++pair) {
        const int place = pair % 4;                     // eight bars: statement, varied, contrast, way back
        if (density < 0.15 && pair % 2 == 1) continue;  // sparse: only the call, no answer
        const auto& m = place == 2 ? other : statement;
        std::vector<Hit> line;
        for (const auto& h : m) if (place % 2 == 0 || h.at < 16) line.push_back(h);
        if (place % 2 == 1) for (const auto& h : ending) if (h.at >= 16) line.push_back(h);
        for (size_t i = 0; i < line.size(); ++i) {
            const double at = pair * 2 * bpb + line[i].at * 0.25;
            if (at >= a.loopLengthBeats() - 1e-9) break;
            double until = i + 1 < line.size() ? pair * 2 * bpb + line[i + 1].at * 0.25 : at + line[i].length * 0.25;
            until = std::min({until, at + line[i].length * 0.25, a.loopLengthBeats()});
            const size_t c = chordAt(a, at);
            const auto& chord = a.chords[c].chord;
            int p = scaleStep(a, centre, line[i].step);
            const bool heavy = line[i].at % 4 == 0 || line[i].length >= 4;
            if (heavy) p = nearest(p, p < last, [&](int x) { return inChord(chord, x); });
            while (p - last > 9) p -= 12;
            while (last - p > 9) p += 12;
            if (p < centre - 10) p += 12;
            if (p > centre + 12) p -= 12;
            if (!inKey(a, p) || (heavy && !inChord(chord, p))) p = nearest(p, true, [&](int x) { return heavy ? inChord(chord, x) : inKey(a, x); });
            // It may only ring into the next chord where it belongs to it, too.
            for (size_t k = c + 1; k < a.chords.size() && a.chords[k].startBeat < until - 1e-9; ++k)
                if (!inChord(a.chords[k].chord, p)) { until = a.chords[k].startBeat; break; }
            out.push_back({p, at, std::max(0.1, (until - at) * 0.94), line[i].at % 8 == 0 ? 92 : heavy ? 84 : 74, Part::Melody});
            last = p;
        }
    }
    return out;
}

// density 0..1 leaves out light notes first; from 0.45 on everything plays.
inline std::vector<NoteEvent> composed(const Arrangement& a, const Line& line, double density, uint64_t seed) {
    std::vector<NoteEvent> out;
    if (a.chords.empty() || line.bars < 1) return out;
    const int up = (a.keyPc + 6) % 12 - 6;
    const double keep = 0.4 + 1.35 * density, end = a.loopLengthBeats();
    for (int bar = 0; bar < a.bars; ++bar) {
        size_t k = 0;
        for (const auto& n : line.notes) {
            ++k;
            if (n.bar != bar % line.bars || n.at >= a.beatsPerBar) continue;
            const double at = bar * a.beatsPerBar + n.at;
            const bool beat = std::abs(n.at - std::round(n.at)) < 0.03;
            const bool heavy = beat || n.length >= 1.0;
            const double light = n.at < 0.03 ? 0.0 : beat ? 0.2 : std::abs(n.at * 2 - std::round(n.at * 2)) < 0.05 ? 0.5 : 0.75;
            if (light + 0.25 * double(detail::mix(seed ^ 0x11E0u, k) % 1000) / 1000.0 > keep) continue;
            const size_t c = chordAt(a, at);
            const auto& chord = a.chords[c].chord;
            int p = n.pitch + up;
            // The first bass note of a chord is its root.
            const bool ground = line.part == Part::Bass && at - a.chords[c].startBeat < 0.03;
            if (ground) {
                const int d = ((chord.rootPc - p) % 12 + 12) % 12;
                p += d > 6 ? d - 12 : d;
            } else if (heavy ? !inChord(chord, p) : !inKey(a, p) && !inChord(chord, p))
                p = nearest(p, false, [&](int x) { return heavy ? inChord(chord, x) : inKey(a, x); });
            double until = std::min(at + n.length, end);
            for (size_t i = c + 1; i < a.chords.size() && a.chords[i].startBeat < until - 1e-9; ++i)
                if (!inChord(a.chords[i].chord, p)) { until = a.chords[i].startBeat; break; }
            out.push_back({std::clamp(p, 0, 127), at, std::max(0.05, until - at), std::clamp(int(std::lround(double(n.velocity) * 127.0)), 1, 127), line.part});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const NoteEvent& x, const NoteEvent& y) { return x.startBeat < y.startBeat; });
    return out;
}

// Shorter or longer notes. A longer one never runs into the next of its part.
inline void applyGate(std::vector<NoteEvent>& notes, float gate, double loopEnd) {
    if (std::abs(gate - 0.5f) < 0.005f) return;
    for (size_t i = 0; i < notes.size(); ++i) {
        auto& n = notes[i];
        if (gate < 0.5f) { n.lengthBeats = std::max(0.05, n.lengthBeats * (0.15 + 1.7 * double(gate))); continue; }
        double next = loopEnd;
        for (size_t j = i + 1; j < notes.size(); ++j) if (notes[j].startBeat > n.startBeat + 1e-6) { next = notes[j].startBeat; break; }
        const double most = std::max(n.lengthBeats, std::min(next - n.startBeat, 4.0));
        n.lengthBeats += (most - n.lengthBeats) * (double(gate) - 0.5) * 2.0;
    }
}

inline std::vector<NoteEvent> counterArp(const Arrangement& a, const VoiceSettings& v, double density, uint64_t seed, int perBeat, bool down) {
    std::vector<NoteEvent> out;
    if (a.chords.empty()) return out;
    const uint64_t dice = detail::mix(seed, v.dice ^ 0xC0A7u);
    const int steps = int(std::lround(a.loopLengthBeats() * perBeat));
    std::vector<bool> taken(size_t(std::max(1, steps)), false);
    int top = 0;
    for (const auto& n : a.notes)
        if (n.part == Part::Arp) {
            const int k = int(std::floor(n.startBeat * perBeat + 1e-6));
            if (k >= 0 && k < steps) taken[size_t(k)] = true;
            top = std::max(top, n.pitch);
        }
    size_t c = 0, run = 0;
    const double gate = 0.35 + 0.9 * double(v.feel);
    for (int k = 0; k < steps; ++k) {
        const double at = double(k) / perBeat;
        const size_t before = c;
        while (c + 1 < a.chords.size() && a.chords[c + 1].startBeat <= at + 1e-6) ++c;
        if (c != before) run = 0;
        const auto& slot = a.chords[c];
        if (slot.chord.notes.empty()) continue;
        const int inBar = k % (perBeat * a.beatsPerBar);
        // Where the first one leaves no gap this one marks a slow cross rhythm above it.
        const int from = k - inBar;
        bool full = true;
        for (int j = from; j < std::min(steps, from + perBeat * a.beatsPerBar); ++j) full = full && taken[size_t(j)];
        if (full ? inBar % 3 != 2 : taken[size_t(k)]) continue;
        Rng r(detail::mix(dice, uint64_t(inBar) + 64u * uint64_t(slot.bar % 2)));
        if (r.uniform() > 0.2 + 0.85 * density) continue;
        const auto& notes = slot.chord.notes;
        const size_t len = notes.size() * 2;
        const size_t i = run++ % len;
        const size_t j = down ? len - 1 - i : i;
        int p = notes[j % notes.size()] + (j >= notes.size() ? 24 : 12);
        if (p > 100) p -= 12;
        const double room = slot.startBeat + slot.lengthBeats - at;
        out.push_back({p, at, std::max(0.05, std::min(gate / perBeat, room)), inBar % perBeat == 0 ? 80 : 68, Part::Arp2});
    }
    return out;
}

}  // namespace voices
}  // namespace keimling
