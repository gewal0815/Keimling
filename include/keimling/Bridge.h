// The chord bridge: how the harmony moves inside a bar.
//
// Two chords of the loop are the banks, home (on the one) and next. Between them a
// path of further chords is thrown, but every throw already knows where it has to
// arrive: the chance of a step is its own weight times everything that can still
// lead from there to the other bank. So any path that comes out fits, however the
// dice fall, and no path has to be thrown away afterwards.
//
// Places in a bar are counted in sixteenths from the one.
#pragma once

#include "ChordEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace keimling {

// Note values a chord may change on inside the bar; 0 = the bar keeps its chord.
inline int turnGrid(int v) { return v == 2 || v == 4 || v == 8 || v == 16 ? v : 0; }

namespace detail {

// The rhythm of the changes: places in (0, length) on the chosen grid. The amount
// (0..1) says how many. One place always is of the chosen note value itself, so 1/8
// never sounds like 1/4. A quick change right before a beat pulls towards it.
inline std::vector<int> turnMotif(Rng& rng, int grid, double amount, int length, bool busy) {
    const int step = 16 / grid;
    static const int most[] = {1, 3, 5, 8};
    const int top = most[grid == 2 ? 0 : grid == 4 ? 1 : grid == 8 ? 2 : 3];
    std::vector<int> free, out;
    for (int p = step; p < length; p += step) free.push_back(p);
    const double share = double(length) / 16.0;
    const int want = std::clamp(int(std::lround((1.0 + amount * (top - 1)) * share)) + (busy ? 1 : 0), 1, std::max(1, int(std::lround(top * share))));
    while (!free.empty() && int(out.size()) < want) {
        std::vector<double> w;
        for (const int p : free) {
            double x = p % 8 == 0 ? 1.0 : p % 4 == 0 ? 0.8 : p % 2 == 0 ? 0.7 : 0.45;
            if (p < 4) x *= 0.3;                                   // home needs time to be heard
            if (p % 4 != 0 && (p + step) % 4 == 0) x *= 1.5;       // right before a beat
            if (out.empty() && step < 8 && p % (2 * step) == 0) x = 0.0;
            for (const int q : out) if (std::abs(p - q) == 1) x *= 0.4;
            w.push_back(x);
        }
        const int i = rng.weighted(w);
        if (i < 0) break;
        out.push_back(free[size_t(i)]);
        free.erase(free.begin() + i);
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Notes two triads of a scale share: 3 the same chord, 2 a third apart, 1 a fourth or fifth, 0 neighbours.
inline int sharedNotes(int a, int b) {
    static const int n[7] = {3, 0, 2, 1, 1, 2, 0};
    return n[((a - b) % 7 + 7) % 7];
}

// The degrees at the places, from home to next. `lead(a, b)` is the weight of a step by
// function. Empty if there is no way across.
template <class Lead>
std::vector<int> bridge(Rng& rng, int home, int next, const std::vector<int>& places, const std::array<bool, 7>& usable, Lead&& lead) {
    const size_t n = places.size();
    // Heavy beats want something that shares notes with home, light ones are free for passing chords.
    auto stand = [&](size_t i, int d) {
        if (!usable[size_t(d)]) return 0.0;
        const double heavy = places[i] % 8 == 0 ? 1.0 : places[i] % 4 == 0 ? 0.6 : 0.2;
        const double x = 1.0 - heavy + heavy * (0.2 + 0.45 * sharedNotes(d, home));
        return d == home ? x * 0.4 : x;  // coming home in between is fine, but not the point
    };
    auto step = [&](size_t to, int a, int b) {
        if (a == b) return 0.0;
        const double x = lead(a, b);
        const bool light = to < n && places[to] % 4 != 0;
        return light && sharedNotes(a, b) == 0 ? std::max(x, 0.7) : x;  // neighbours in passing
    };
    // Already standing on the next chord just before the bar line: an anticipation.
    auto land = [&](int d) { return d == next ? (places[n - 1] % 4 != 0 ? 0.6 : 0.1) : lead(d, next); };

    std::vector<std::array<double, 7>> reach(n);  // from here, how well does it still get across?
    for (size_t i = n; i-- > 0;)
        for (int d = 0; d < 7; ++d) {
            double sum = 0.0;
            if (i + 1 == n) sum = land(d);
            else for (int e = 0; e < 7; ++e) sum += step(i + 1, d, e) * reach[i + 1][size_t(e)];
            reach[i][size_t(d)] = sum * stand(i, d);
        }
    std::vector<int> path;
    int now = home;
    for (size_t i = 0; i < n; ++i) {
        std::vector<double> w(7, 0.0);
        for (int d = 0; d < 7; ++d) w[size_t(d)] = step(i, now, d) * reach[i][size_t(d)];
        now = rng.weighted(w);
        if (now < 0) return {};
        path.push_back(now);
    }
    return path;
}

}  // namespace detail
}  // namespace keimling
