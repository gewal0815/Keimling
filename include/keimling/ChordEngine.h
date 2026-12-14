// Keimling chord engine: playable-only chord generator.
// Header-only, C++17, no dependencies (no JUCE needed), identical output on
// Windows (MSVC), macOS (Apple Clang) and Linux for the same strain + seed.
//
// [ANNAHME] markers flag guesses about the Keimling plugin that must be checked
// against the real code once the repository is available.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

namespace keimling {

// [ANNAHME] A strain (DNA strand) has 24 genes, each normalised to 0..1.
constexpr int kNumGenes = 24;
using Genome = std::array<float, kNumGenes>;

// ---------------------------------------------------------------------------
// Deterministic RNG. std::mt19937 is portable, but std::*_distribution is not
// (MSVC and libc++ give different numbers), so we roll our own.
// ---------------------------------------------------------------------------
class Rng {
public:
    explicit Rng(uint64_t seed) : state_(seed) {}
    uint64_t next() {  // splitmix64
        uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uniform() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
    int range(int lo, int hiInclusive) {
        return lo + int(next() % uint64_t(hiInclusive - lo + 1));
    }
    bool chance(double p) { return uniform() < p; }
    // Picks an index according to non-negative weights; -1 if all are zero.
    int weighted(const std::vector<double>& w) {
        double total = 0.0;
        for (double x : w) total += std::max(0.0, x);
        if (total <= 0.0) return -1;
        double r = uniform() * total;
        for (size_t i = 0; i < w.size(); ++i) {
            r -= std::max(0.0, w[i]);
            if (r < 0.0) return int(i);
        }
        for (size_t i = w.size(); i-- > 0;)
            if (w[i] > 0.0) return int(i);
        return -1;
    }

private:
    uint64_t state_;
};

inline uint64_t hashGenome(const Genome& g, uint64_t seed) {
    uint64_t h = 1469598103934665603ull ^ seed;  // FNV-1a over quantised genes
    for (float v : g) {
        auto q = uint32_t(std::clamp(v, 0.0f, 1.0f) * 65535.0f + 0.5f);
        for (int b = 0; b < 4; ++b) {
            h ^= (q >> (8 * b)) & 0xFFu;
            h *= 1099511628211ull;
        }
    }
    return h;
}

// ---------------------------------------------------------------------------
// Scales and chord types
// ---------------------------------------------------------------------------
enum class ScaleType { Major, NaturalMinor, HarmonicMinor, Dorian, Phrygian, Lydian, Mixolydian, Count };

inline const std::vector<int>& scaleSteps(ScaleType s) {
    static const std::vector<int> tbl[] = {
        {0, 2, 4, 5, 7, 9, 11},  // Major
        {0, 2, 3, 5, 7, 8, 10},  // Natural minor
        {0, 2, 3, 5, 7, 8, 11},  // Harmonic minor
        {0, 2, 3, 5, 7, 9, 10},  // Dorian
        {0, 1, 3, 5, 7, 8, 10},  // Phrygian
        {0, 2, 4, 6, 7, 9, 11},  // Lydian
        {0, 2, 4, 5, 7, 9, 10},  // Mixolydian
    };
    return tbl[int(s)];
}

inline const char* scaleName(ScaleType s) {
    static const char* n[] = {"Major", "Minor", "Harmonic minor", "Dorian", "Phrygian", "Lydian", "Mixolydian"};
    return n[int(s)];
}

struct ChordType {
    const char* suffix;
    std::vector<int> intervals;  // semitones above root
    int complexity;              // 0 = triad, 1 = sus/6, 2 = seventh, 3 = ninth
};

inline const std::vector<ChordType>& chordTypes() {
    static const std::vector<ChordType> t = {
        {"", {0, 4, 7}, 0},          {"m", {0, 3, 7}, 0},         {"dim", {0, 3, 6}, 0},
        {"aug", {0, 4, 8}, 0},       {"sus2", {0, 2, 7}, 1},      {"sus4", {0, 5, 7}, 1},
        {"6", {0, 4, 7, 9}, 1},      {"m6", {0, 3, 7, 9}, 1},     {"maj7", {0, 4, 7, 11}, 2},
        {"m7", {0, 3, 7, 10}, 2},    {"7", {0, 4, 7, 10}, 2},     {"m7b5", {0, 3, 6, 10}, 2},
        {"dim7", {0, 3, 6, 9}, 2},   {"mMaj7", {0, 3, 7, 11}, 2}, {"add9", {0, 4, 7, 14}, 3},
        {"madd9", {0, 3, 7, 14}, 3}, {"maj9", {0, 4, 7, 11, 14}, 3}, {"m9", {0, 3, 7, 10, 14}, 3},
        {"9", {0, 4, 7, 10, 14}, 3},
    };
    return t;
}

inline const char* pitchClassName(int pc) {
    static const char* n[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return n[((pc % 12) + 12) % 12];
}

// ---------------------------------------------------------------------------
// Playability rules. A chord is only offered if it passes ALL of these.
// [ANNAHME] Defaults model "playable by one hand on a keyboard / sounds clean";
// they are exposed so the plugin UI can tweak them.
// ---------------------------------------------------------------------------
struct PlayabilityRules {
    int lowestNote = 40;           // E2: lowest voiced chord note (bass is separate)
    int highestNote = 88;          // E6
    int maxHandSpan = 14;          // semitones, lowest to highest chord note (major 9th)
    int minVoices = 3;
    int maxVoices = 5;
    int muddyBelow = 52;           // below E3 ...
    int minIntervalWhenLow = 5;    // ... adjacent notes must be >= a 4th apart
    int maxVoiceMove = 7;          // max semitones any voice moves between chords
    bool diatonicOnly = true;      // every chord tone must be in the key
    int maxComplexity = 3;         // 0..3, see ChordType::complexity
};

struct Chord {
    int rootPc = 0;                // 0..11
    int typeIndex = 0;             // index into chordTypes()
    int degree = 0;                // 0..6 scale degree of the root
    std::vector<int> notes;        // MIDI notes, ascending (the voicing)

    std::string name() const { return std::string(pitchClassName(rootPc)) + chordTypes()[size_t(typeIndex)].suffix; }
};

// Returns an empty string if playable, otherwise the first rule it breaks.
inline std::string whyUnplayable(const std::vector<int>& notes, const PlayabilityRules& r) {
    if (int(notes.size()) < r.minVoices) return "too few voices";
    if (int(notes.size()) > r.maxVoices) return "too many voices";
    if (!std::is_sorted(notes.begin(), notes.end())) return "voicing not sorted";
    if (notes.front() < r.lowestNote || notes.back() > r.highestNote) return "out of range";
    if (notes.back() - notes.front() > r.maxHandSpan) return "span too wide";
    for (size_t i = 1; i < notes.size(); ++i) {
        if (notes[i] == notes[i - 1]) return "duplicate note";
        if (notes[i - 1] < r.muddyBelow && notes[i] - notes[i - 1] < r.minIntervalWhenLow) return "muddy low interval";
    }
    return {};
}

inline bool isPlayable(const std::vector<int>& notes, const PlayabilityRules& r) {
    return whyUnplayable(notes, r).empty();
}

inline bool chordFitsKey(int rootPc, const ChordType& t, int keyPc, ScaleType s) {
    const auto& steps = scaleSteps(s);
    for (int iv : t.intervals) {
        int rel = (((rootPc + iv - keyPc) % 12) + 12) % 12;
        if (std::find(steps.begin(), steps.end(), rel) == steps.end()) return false;
    }
    return true;
}

inline int voiceLeadingCost(const std::vector<int>& a, const std::vector<int>& b, int* maxMoveOut = nullptr) {
    // Each note of b is matched to the nearest note in a (and vice versa).
    int cost = 0, maxMove = 0;
    auto nearest = [](const std::vector<int>& from, int n) {
        int best = std::numeric_limits<int>::max();
        for (int x : from) best = std::min(best, std::abs(x - n));
        return best;
    };
    for (int n : b) { int d = nearest(a, n); cost += d; maxMove = std::max(maxMove, d); }
    for (int n : a) { int d = nearest(b, n); cost += d; maxMove = std::max(maxMove, d); }
    if (maxMoveOut) *maxMoveOut = maxMove;
    return cost;
}

// ---------------------------------------------------------------------------
// ChordGenerator: lists only chords that fit the key AND have at least one
// playable voicing. Everything else is ruled out.
// ---------------------------------------------------------------------------
class ChordGenerator {
public:
    ChordGenerator(int keyPc, ScaleType scale, PlayabilityRules rules = {})
        : key_(((keyPc % 12) + 12) % 12), scale_(scale), rules_(rules) {
        build();
    }

    const std::vector<Chord>& playableChords() const { return chords_; }
    int key() const { return key_; }
    ScaleType scale() const { return scale_; }
    const PlayabilityRules& rules() const { return rules_; }

    // All playable voicings of a chord type on a root, ascending by pitch.
    std::vector<std::vector<int>> voicings(int rootPc, int typeIndex) const {
        std::vector<std::vector<int>> out;
        const auto& t = chordTypes()[size_t(typeIndex)];
        const int n = int(t.intervals.size());
        // Inversions: rotate which chord tone is lowest, then stack upward closely.
        for (int inv = 0; inv < n; ++inv) {
            for (int base = rules_.lowestNote; base <= rules_.highestNote; ++base) {
                if ((((base - rootPc - t.intervals[size_t(inv)]) % 12) + 12) % 12 != 0) continue;
                std::vector<int> v{base};
                for (int k = 1; k < n; ++k) {
                    int pc = (rootPc + t.intervals[size_t((inv + k) % n)]) % 12;
                    int note = v.back() + 1;
                    while ((note % 12 + 12) % 12 != pc) ++note;
                    v.push_back(note);
                }
                if (isPlayable(v, rules_)) out.push_back(v);
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    // Best voicing for a chord: smoothest move from prev (or nearest to
    // centreNote if no previous chord). Empty if none satisfies the rules.
    std::vector<int> voice(int rootPc, int typeIndex, const std::vector<int>& prev, int centreNote) const {
        std::vector<int> best;
        int bestScore = std::numeric_limits<int>::max();
        for (auto& v : voicings(rootPc, typeIndex)) {
            int score;
            if (prev.empty()) {
                int mid = (v.front() + v.back()) / 2;
                score = std::abs(mid - centreNote);
            } else {
                int maxMove = 0;
                score = voiceLeadingCost(prev, v, &maxMove);
                if (maxMove > rules_.maxVoiceMove) continue;  // ruled out: jump too big
                int mid = (v.front() + v.back()) / 2;
                score = score * 4 + std::abs(mid - centreNote);  // avoid drifting
            }
            if (score < bestScore) { bestScore = score; best = v; }
        }
        return best;
    }

private:
    void build() {
        const auto& steps = scaleSteps(scale_);
        const auto& types = chordTypes();
        for (int d = 0; d < int(steps.size()); ++d) {
            int root = (key_ + steps[size_t(d)]) % 12;
            for (int ti = 0; ti < int(types.size()); ++ti) {
                const auto& t = types[size_t(ti)];
                if (t.complexity > rules_.maxComplexity) continue;
                if (int(t.intervals.size()) > rules_.maxVoices) continue;
                if (rules_.diatonicOnly && !chordFitsKey(root, t, key_, scale_)) continue;
                if (voicings(root, ti).empty()) continue;
                Chord c;
                c.rootPc = root;
                c.typeIndex = ti;
                c.degree = d;
                chords_.push_back(c);
            }
        }
    }

    int key_;
    ScaleType scale_;
    PlayabilityRules rules_;
    std::vector<Chord> chords_;
};

}  // namespace keimling
