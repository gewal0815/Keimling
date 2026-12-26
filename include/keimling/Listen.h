// Finds key and chords in notes someone else has written, so that a new Keimling can
// play along. Every bar gets the chord of the key that explains its notes best; the key
// is the one in which the bars are explained best and that starts or ends at home.
#pragma once

#include "seed/Seed.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace keimling {

struct HeardNote { int pitch; double at, length; };  // beats from the start of the song

// Writes key, scale, loop length and chords into `s`. False: too little to go by.
inline bool hearHarmony(const std::vector<HeardNote>& notes, Seed& s) {
    if (notes.size() < 6) return false;
    double end = 0.0;
    for (const auto& n : notes) end = std::max(end, n.at + n.length);
    const int all = std::clamp(int(std::ceil(end / 4.0 - 0.02)), 1, kMaxBars);
    // How long each pitch class sounds in each bar; low notes tell more about the root.
    std::vector<std::array<double, 12>> weight(size_t(all), std::array<double, 12>{});
    std::vector<std::array<double, 12>> low(size_t(all), std::array<double, 12>{});
    for (const auto& n : notes) {
        const int pc = ((n.pitch % 12) + 12) % 12;
        for (int b = std::max(0, int(n.at / 4.0)); b < all && b * 4.0 < n.at + n.length; ++b) {
            const double part = std::min(n.at + n.length, b * 4.0 + 4.0) - std::max(n.at, b * 4.0);
            if (part <= 0.0) continue;
            weight[size_t(b)][size_t(pc)] += std::min(part, 2.0);
            if (n.pitch < 52) low[size_t(b)][size_t(pc)] += part;
        }
    }
    // The loop: 4, 8 or 16 bars when the song repeats itself that way, else as long as it is.
    auto alike = [&](int len) {
        double same = 0.0, sum = 0.0;
        for (int b = len; b < all; ++b)
            for (size_t p = 0; p < 12; ++p) {
                const double x = weight[size_t(b)][p], y = weight[size_t(b % len)][p];
                same += std::min(x, y);
                sum += std::max(x, y);
            }
        return sum > 0.0 ? same / sum : 0.0;
    };
    int bars = std::min(all, 32);
    for (int len : {4, 8, 16}) if (all >= 2 * len && alike(len) > 0.6) { bars = len; break; }

    struct Found { double score = -1e9; int key = 0; ScaleType scale = ScaleType::Major; std::vector<FixedChord> chords; } best;
    int triads[2] = {-1, -1};
    for (size_t t = 0; t < chordTypes().size(); ++t) {
        const auto& iv = chordTypes()[t].intervals;
        if (iv.size() == 3 && iv[1] == 4 && iv[2] == 7) triads[0] = int(t);
        if (iv.size() == 3 && iv[1] == 3 && iv[2] == 7) triads[1] = int(t);
    }
    if (triads[0] < 0 || triads[1] < 0) return false;
    for (ScaleType scale : {ScaleType::Major, ScaleType::NaturalMinor})
        for (int key = 0; key < 12; ++key) {
            const auto& steps = scaleSteps(scale);
            Found f;
            f.score = 0.0;
            f.key = key;
            f.scale = scale;
            for (int b = 0; b < bars; ++b) {
                const auto& w = weight[size_t(b)];
                double top = -1e9;
                FixedChord c{b, 0, 0, triads[scale == ScaleType::Major ? 0 : 1]};
                double inKey = 0.0, sum = 0.0;
                for (size_t p = 0; p < 12; ++p) {
                    sum += w[p];
                    if (std::find(steps.begin(), steps.end(), (int(p) - key + 12) % 12) != steps.end()) inKey += w[p];
                }
                if (sum <= 0.0) {  // silence goes on with the chord before
                    if (!f.chords.empty()) { c = f.chords.back(); c.bar = b; }
                    f.chords.push_back(c);
                    continue;
                }
                for (int d = 0; d < 7; ++d) {
                    const auto step = [&](int k) { return (key + steps[size_t((d + k) % 7)]) % 12; };
                    const int third = (step(2) - step(0) + 12) % 12, fifth = (step(4) - step(0) + 12) % 12;
                    if (fifth != 7) continue;  // no diminished ones
                    const double fit = (1.15 * w[size_t(step(0))] + w[size_t(step(2))] + w[size_t(step(4))]) / sum + 0.5 * low[size_t(b)][size_t(step(0))] / (sum + 1e-9);
                    if (fit > top) { top = fit; c.degree = d; c.typeIndex = third == 4 ? triads[0] : triads[1]; }
                }
                f.score += top + 1.5 * inKey / sum;
                f.chords.push_back(c);
            }
            f.score /= double(bars);
            if (f.chords.front().degree == 0) f.score += 0.12;
            if (f.chords.back().degree == 0 || f.chords.back().degree == 4) f.score += 0.03;
            if (f.score > best.score) best = f;
        }
    s.genome[gene::Key] = (float(best.key) + 0.5f) / 12.0f;
    s.genome[gene::Scale] = (float(int(best.scale)) + 0.5f) / float(int(ScaleType::Count));
    s.loopBars = bars;
    s.composed = best.chords;
    s.fixedChords.clear();
    s.turns = 0;
    s.stableChords = s.phrased = true;
    sanitise(s);
    return !s.composed.empty();
}

}  // namespace keimling
