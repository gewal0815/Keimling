// The order in which the phases of a seed play. In order: every phase that is switched
// on, from germ to wilting. Thrown ("wild growth"): two rounds through the same phases.
// A round is weighed like a set: energy climbs in small steps, a drop goes right down to
// a break, nothing follows itself, some phases are cut to half. It always begins with the
// first phase and is the same for the same dice, so a place in the song keeps its phase.
#pragma once

#include "seed/Seed.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace keimling {

struct StagePos { int stage = 0; int bar = 0; int step = 0; };

struct PhasePath {
    struct Step { int stage; int bars; };
    std::vector<Step> steps;
    bool loop = true;

    int64_t bars() const {
        int64_t n = 0;
        for (const auto& s : steps) n += std::max(1, s.bars);
        return n;
    }
    // Which phase plays in a bar of the song. Without a loop it stays in the last one.
    StagePos at(int64_t bar) const {
        if (steps.empty()) return {};
        int64_t b = std::max<int64_t>(0, bar);
        if (const int64_t all = bars(); loop && all > 0) b %= all;
        for (size_t i = 0; i < steps.size(); ++i) {
            const int64_t l = std::max(1, steps[i].bars);
            if (b < l || i + 1 == steps.size()) return {steps[i].stage, int(std::min<int64_t>(b, 1 << 20)), int(i)};
            b -= l;
        }
        return {};
    }
};

namespace phases {
inline double energy(int stage) {
    static const double e[kNumStages] = {0.15, 0.5, 1.0, 0.75, 0.3};  // Keimen, Wachsen, Bluehen, Wuchern, Welken
    return e[stage];
}
// How well b follows a, 0..1.
inline double follows(int a, int b) {
    if (a == b) return -2.0;
    const double d = energy(b) - energy(a);
    if (d > 0.0) return d <= 0.4 ? 1.0 : d <= 0.6 ? 0.6 : 0.25;
    return energy(b) <= 0.35 ? 0.9 : d >= -0.3 ? 0.45 : 0.6;
}
}  // namespace phases

inline PhasePath phasePath(const Seed& s) {
    PhasePath p;
    p.loop = s.loopStages;
    std::vector<PhasePath::Step> on;
    for (int i : kStageOrder)
        if (s.stages[size_t(i)].on) on.push_back({i, s.stages[size_t(i)].lengthBars});
    if (on.empty()) on.push_back({0, s.stages[0].lengthBars});
    p.steps = on;
    if (!s.phaseShuffle || on.size() < 2) return p;

    Rng rng(s.phaseSeed ^ 0x9A5Eu);
    int64_t once = p.bars();
    const int rounds = once * 2 <= kMaxBars ? 2 : 1;
    double best = -1e9;
    for (int k = 0; k < 24; ++k) {
        std::vector<PhasePath::Step> x;
        for (int r = 0; r < rounds; ++r) {
            const size_t from = x.size();
            for (const auto& step : on) x.push_back(step);
            for (size_t i = on.size(); i > (r == 0 ? 2u : 1u); --i)
                std::swap(x[from + i - 1], x[from + size_t(rng.range(r == 0 ? 1 : 0, int(i) - 1))]);
        }
        double score = 1.2 * rng.uniform();
        for (size_t i = 0; i < x.size(); ++i) score += phases::follows(x[i].stage, x[(i + 1) % x.size()].stage);
        if (score > best) { best = score; p.steps = x; }
    }
    for (size_t i = 1; i < p.steps.size(); ++i)
        if (auto& b = p.steps[i].bars; b >= 4 && b % 2 == 0 && rng.chance(0.3)) b /= 2;
    return p;
}

}  // namespace keimling
