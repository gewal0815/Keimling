// Judges what a seed plays: hard rules (is it possible?) and a score (how well does
// it hang together?). Used to pick the best of several variations and to turn down
// proposals from outside.
#pragma once

#include "Sequencer.h"

#include <set>
#include <string>

namespace keimling {

struct Verdict {
    // Hard rules: each counts how often it is broken.
    int offKey = 0;        // notes outside the scale
    int unplayable = 0;    // chords one hand cannot play
    int emptyBars = 0;     // bars without any note
    int noGround = 0;      // chords without their root in the bass at the start
    int strayArp = 0;      // arpeggio notes that are not in the chord
    int missingParts = 0;  // full density only: bars without bass, pad or arpeggio
    // Softer signs, 0..1 each.
    double flow = 0.0;     // small steps from chord to chord, also over the loop seam
    double variety = 0.0;  // different chords, not the same one throughout
    double tension = 0.0;  // chords lead to each other by function
    double room = 0.0;     // bass and pad keep out of each other's way
    double score = 0.0;    // 0..100, 0 if a hard rule is broken

    bool ok() const { return offKey + unplayable + emptyBars + noGround + strayArp + missingParts == 0; }
    std::string why() const {
        if (offKey) return "notes outside the key";
        if (unplayable) return "a chord one hand cannot play";
        if (emptyBars) return "an empty bar";
        if (noGround) return "a chord without its root in the bass";
        if (strayArp) return "arpeggio notes that do not belong to the chord";
        if (missingParts) return "a part is missing at full density";
        return {};
    }
};

inline Verdict judge(const PlaySnapshot& s, bool fullDensity = false, const PlayabilityRules& rules = {}) {
    Verdict v;
    const auto& a = s.arrangement;
    const auto& chords = a.chords;
    if (chords.empty()) { v.emptyBars = a.bars; return v; }

    std::vector<int> heard(size_t(a.bars), 0);  // bit per part
    std::vector<int> low(chords.size(), 200), high(chords.size(), 0);
    std::vector<bool> ground(chords.size(), false);
    const auto& steps = scaleSteps(a.scale);
    size_t c = 0;
    for (const auto& n : a.notes) {  // before swing and octave shift, in time order
        while (c + 1 < chords.size() && chords[c + 1].startBeat <= n.startBeat + 1e-6) ++c;
        const auto& ch = chords[c];
        const int pc = ((n.pitch - a.keyPc) % 12 + 12) % 12;
        if (std::find(steps.begin(), steps.end(), pc) == steps.end()) ++v.offKey;
        heard[size_t(std::clamp(int(n.startBeat / a.beatsPerBar), 0, a.bars - 1))] |= 1 << int(n.part);
        if (n.part == Part::Bass) {
            if (n.startBeat - ch.startBeat < 1e-6 && n.pitch % 12 == ch.chord.rootPc) ground[c] = true;
            high[c] = std::max(high[c], n.pitch);
        } else if (n.part == Part::Pad) {
            low[c] = std::min(low[c], n.pitch);
        } else if (std::none_of(ch.chord.notes.begin(), ch.chord.notes.end(), [&](int p) { return (p - n.pitch) % 12 == 0; })) {
            ++v.strayArp;
        }
    }
    for (int h : heard) {
        v.emptyBars += h == 0;
        v.missingParts += fullDensity && h != 7;
    }

    std::set<std::pair<int, int>> kinds;
    double move = 0.0, lead = 0.0, clear = 0.0;
    for (size_t i = 0; i < chords.size(); ++i) {
        const auto& now = chords[i].chord;
        const auto& next = chords[(i + 1) % chords.size()].chord;
        v.unplayable += !isPlayable(now.notes, rules);
        v.noGround += !ground[i];
        kinds.insert({now.rootPc, now.typeIndex});
        if (!now.notes.empty() && !next.notes.empty())
            move += double(voiceLeadingCost(now.notes, next.notes)) / double(now.notes.size() + next.notes.size());
        // A step without function weighs more than a good one. The seam counts like any other step.
        const double pull = now.degree == next.degree ? 0.8 : detail::degreeWeight(now.degree, next.degree, 0.5, steps[2] == 3);
        lead += pull < 0.65 ? pull - 0.9 : std::min(1.0, 0.4 + 0.5 * pull);
        clear += low[i] > high[i] ? 1.0 : 0.0;
    }
    const double n = double(chords.size());
    v.flow = std::clamp(1.0 - (move / n - 1.0) / 4.0, 0.0, 1.0);          // one semitone per voice and less is ideal
    v.variety = std::clamp(double(kinds.size()) / std::min(6.0, std::max(2.0, n * 0.6)), 0.0, 1.0);
    v.tension = std::clamp(lead / n, 0.0, 1.0);
    v.room = clear / n;
    if (v.ok()) v.score = 100.0 * (0.2 * v.flow + 0.15 * v.variety + 0.5 * v.tension + 0.15 * v.room);
    return v;
}

// All stages of a seed that take part. The score is the average, a broken rule in one stage breaks the seed.
inline Verdict judge(const Seed& seed) {
    Verdict sum;
    double count = 0.0;
    for (const auto& st : seed.stages) count += st.on ? 1.0 : 0.0;
    count = std::max(1.0, count);
    for (int i = 0; i < kNumStages; ++i) {
        if (!seed.stages[size_t(i)].on) continue;
        const Verdict v = judge(buildSnapshot(seed, Stage(i), 0.0f, false), seed.stableChords && seed.stage(Stage(i)).density >= 0.999f);
        sum.offKey += v.offKey;
        sum.unplayable += v.unplayable;
        sum.emptyBars += v.emptyBars;
        sum.noGround += v.noGround;
        sum.strayArp += v.strayArp;
        sum.missingParts += v.missingParts;
        sum.flow += v.flow / count;
        sum.variety += v.variety / count;
        sum.tension += v.tension / count;
        sum.room += v.room / count;
        sum.score += v.score / count;
    }
    if (!sum.ok()) sum.score = 0.0;
    return sum;
}

// What tells two variations apart: the roots and chord types in order.
inline std::vector<int> chordLine(const Seed& seed) {
    std::vector<int> out;
    for (const auto& c : buildSnapshot(seed, seed.currentStage, 0.0f, false).arrangement.chords)
        out.push_back(c.bar * 1000 + c.chord.rootPc * 20 + c.chord.typeIndex);
    return out;
}

// The chord changes inside the bar go, the chords on the one stay.
inline void dropTurns(Seed& s) {
    s.composed.erase(std::remove_if(s.composed.begin(), s.composed.end(), [](const FixedChord& c) { return c.pos > 0; }), s.composed.end());
}

// How many of the chords in b are the same as in a at their place.
inline double sameChords(const std::vector<int>& a, const std::vector<int>& b) {
    size_t same = 0;
    for (size_t k = 0; k < std::min(a.size(), b.size()); ++k) same += a[k] == b[k];
    return double(same) / double(std::max<size_t>(1, b.size()));
}

// Only the chord changes inside the bar are thrown again, the best of several throws.
inline Seed varyTurns(const Seed& from, uint64_t dice, int throws = 12) {
    Seed base = from;
    base.stableChords = base.phrased = true;
    dropTurns(base);
    if (base.turns == 0) return base;
    Rng rng(dice);
    const auto now = chordLine(from);
    Seed best = base;
    double bestScore = -1.0;
    for (int i = 0; i < throws; ++i) {
        Seed s = base;
        s.turnSeed = rng.next();
        const auto line = chordLine(s);
        const double score = judge(s).score - 30.0 * sameChords(now, line);
        if (i == 0 || score > bestScore) { bestScore = score; best = s; }
    }
    return best;
}

// A new variation: many throws, the best one that differs from the chords now.
inline Seed vary(const Seed& from, uint64_t dice, int throws = 24) {
    Rng rng(dice);
    const auto now = chordLine(from);
    Seed best = from;
    double bestScore = -1.0;
    for (int i = 0; i < throws; ++i) {
        Seed s = from;
        s.randomSeed = rng.next();
        s.stableChords = s.phrased = true;
        s.composed.clear();
        s.turnSeed = rng.next();
        double score = judge(s).score;
        const auto line = chordLine(s);
        score -= 30.0 * sameChords(now, line) + (line == now ? 1000.0 : 0.0);
        if (i == 0 || score > bestScore) { bestScore = score; best = s; }
    }
    return best;
}

// New harmony genes that go together, instead of 24 independent throws. Key and scale stay.
inline void throwGenes(Genome& g, Rng& rng) {
    auto in = [&](double lo, double hi) { return float(lo + (hi - lo) * rng.uniform()); };
    auto pick = [](int i, int count) { return (float(i) + 0.5f) / float(count); };
    // Grooves that work together: pad rhythm (of 7), bass style (of 5), arpeggio rate, pattern (of 3), gate.
    struct Feel { int pad, bass, rate, pattern; float gate; };
    static const Feel feels[] = {
        {3, 2, 0, 0, 0.6f}, {3, 4, 1, 1, 0.45f}, {4, 2, 0, 1, 0.55f}, {0, 0, 1, 1, 0.35f}, {0, 1, 1, 0, 0.35f},
        {1, 0, 1, 2, 0.4f}, {6, 4, 1, 2, 0.45f}, {5, 3, 0, 0, 0.5f},  {5, 4, 0, 2, 0.5f},  {4, 1, 1, 0, 0.4f},
        {3, 3, 2, 1, 0.6f}, {2, 0, 0, 2, 0.4f},  {6, 1, 1, 1, 0.35f}, {3, 0, 1, 0, 0.5f},
    };
    const Feel& f = feels[size_t(rng.range(0, int(std::size(feels)) - 1))];
    g[gene::PadRhythm] = pick(f.pad, 7);
    g[gene::BassStyle] = pick(f.bass, 5);
    g[gene::ArpRate] = pick(f.rate, 3);
    g[gene::ArpPattern] = pick(f.pattern, 3);
    g[gene::ArpGate] = f.gate + in(-0.08, 0.08);
    g[gene::Complexity] = in(0.05, 0.85);
    g[gene::Tension] = in(0.2, 0.8);
    g[gene::Register] = in(0.35, 0.65);
    g[gene::HarmonicRhythm] = rng.chance(0.15) ? 0.85f : 0.5f;
    g[gene::Repetition] = in(0.2, 0.8);
    g[gene::BassActivity] = in(0.0, 1.0);
    g[gene::PadPresence] = in(0.5, 1.0);
    g[gene::ArpPresence] = in(0.35, 1.0);
    g[gene::ArpDirection] = in(0.0, 1.0);
    g[gene::Velocity] = in(0.4, 0.8);
    g[gene::Humanise] = in(0.1, 0.6);
    g[gene::EnergyCurve] = in(0.2, 0.9);
    g[gene::Span] = in(0.4, 1.0);
    g[gene::Strum] = rng.chance(0.7) ? 0.5f : in(0.3, 0.7);
    g[gene::ArpOctaves] = in(0.0, 1.0);
    g[gene::Cadence] = rng.chance(0.6) ? 0.5f : in(0.0, 1.0);
    g[gene::BassOctave] = rng.chance(0.8) ? 0.5f : in(0.0, 1.0);
}

}  // namespace keimling
