// The course of a song: which tracks and drums play in which phase. Not a table of
// arrangements: every element gets a place in a queue, thrown anew but leaning on what it is
// (a pad opens sooner than a melody). The phases let the queue in step by step. Before the
// bloom something that carried the song goes away for a moment, so that its return is the
// drop, and wilting takes the elements out again, the first ones last.
#pragma once

#include "seed/Seed.h"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace keimling {

constexpr int kNumElements = 10;     // the lanes 0..5, then kick, hat, shaker, clap
inline const char* elementName(int e) {
    static const char* const n[] = {"bass", "pad", "arpeggio", "harmony", "melody", "second_arpeggio", "kick", "hat", "shaker", "clap"};
    return n[std::clamp(e, 0, kNumElements - 1)];
}

// Bit per element: what the song has at all.
inline int elementsOf(const Seed& s) {
    int bits = 0;
    for (size_t i = 0; i < 3; ++i) bits |= (s.parts[i] ? 1 << i : 0) | (s.voices[i].on ? 8 << i : 0);
    if (!s.kick.on) return bits;
    if (std::any_of(s.stages.begin(), s.stages.end(), [](const auto& st) { return (st.drums & 1) != 0; })) bits |= 1 << 6;  // else only the small drums play
    for (size_t i = 0; i < s.drums.size(); ++i) if (s.drums[i].on) bits |= 128 << i;
    return bits;
}
// What plays in one phase, as far as the song has it.
inline int elementsOf(const Seed& s, Stage stage) {
    const auto& st = s.stage(stage);
    const int drums = st.lanes >> laneOf(Part::Kick) & 1 ? st.drums : 0;
    return elementsOf(s) & ((st.lanes & 63) | drums << 6);
}
// Elements the song does not have keep their bits, so that a track that comes later plays where it did.
inline void setElements(Seed& s, Stage stage, int bits) {
    auto& st = s.stage(stage);
    const int has = elementsOf(s);
    st.lanes = (st.lanes & ~(has & 63)) | (bits & has & 63);
    if (!s.kick.on) return;
    const int drums = bits >> 6 & has >> 6 & 15;
    const int lane = 1 << laneOf(Part::Kick);
    st.lanes = drums != 0 ? st.lanes | lane : st.lanes & ~lane;
    if (drums != 0) st.drums = drums | (st.drums & ~(has >> 6) & 15);
}

inline void shapeSong(Seed& s, uint64_t dice) {
    constexpr int tonal = 0b111111;
    const int has = elementsOf(s);
    if ((has & tonal) == 0) return;
    Rng r(dice * 0x9E3779B97F4A7C15ull + 11);
    std::array<int, kNumStages> before{};
    for (size_t i = 0; i < before.size(); ++i) before[i] = s.stages[i].lanes;
    static const double soon[] = {0.42, 0.10, 0.35, 0.45, 0.78, 0.70, 0.40, 0.55, 0.30, 0.80};
    std::vector<std::pair<double, int>> queue;
    for (int e = 0; e < kNumElements; ++e)
        if (has >> e & 1) queue.emplace_back(soon[e] + 0.6 * r.uniform(), e);
    std::sort(queue.begin(), queue.end());
    // Something that shows the chords opens the song.
    const auto first = std::find_if(queue.begin(), queue.end(), [](const auto& q) { return tonal >> q.second & 1; });
    std::rotate(queue.begin(), first, first + 1);
    const int n = int(queue.size());
    auto upTo = [&](double share) {
        int bits = 0;
        for (int i = 0; i < std::clamp(int(std::lround(share * n)), 1, n); ++i) bits |= 1 << queue[size_t(i)].second;
        return bits;
    };
    setElements(s, Stage::Keimen, upTo(0.30 + 0.12 * r.uniform()));
    setElements(s, Stage::Wachsen, n < 5 ? has : upTo(0.62 + 0.10 * r.uniform()));
    int rise = upTo(0.90);
    if (n >= 5) {  // breath before the drop
        std::vector<int> pillars;
        for (int e : {0, 6, 1}) if (rise >> e & 1) pillars.push_back(e);
        if (!pillars.empty()) rise &= ~(1 << pillars[size_t(r.range(0, int(pillars.size()) - 1))]);
        if ((rise & tonal) == 0) rise |= 1 << queue.front().second;
    }
    setElements(s, Stage::Wuchern, rise);
    setElements(s, Stage::Bluehen, has);
    setElements(s, Stage::Welken, upTo(0.35 + 0.15 * r.uniform()));
    // What someone wrote by hand stays to be heard, where it was.
    for (const auto& h : s.hand)
        for (size_t i = 0; i < s.stages.size(); ++i) s.stages[i].lanes |= before[i] & 1 << laneOf(h.part);
}

}  // namespace keimling
