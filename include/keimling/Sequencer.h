// Keimling sequencer: turns a seed into a playable note list ("snapshot") and
// plays it in a loop against a beat clock (host PPQ or an internal clock).
// Header-only, C++17, no dependencies, no JUCE. The audio thread only calls
// Sequencer::process(), which never allocates or locks.
//
// [ANNAHME] markers flag guesses that must be checked by ear.
#pragma once

#include "Accord.h"
#include "Phases.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace keimling {

// PlayNote (Accord.h) is one note as it is played: stage settings (density, octave,
// velocity, swing) are already applied.

// Everything the audio thread needs for one seed in one stage. Immutable once built.
struct PlaySnapshot {
    Arrangement arrangement;     // for the chord display
    std::vector<PlayNote> notes; // sorted by startBeat
    double loopLengthBeats = 16.0;
    int beatsPerBar = 4;
    float attackMs = 10.0f;
    float releaseMs = 300.0f;
    float brightness = 0.5f;
    Stage stage = Stage::Keimen;
};

// MIDI channel per layer (1-based), so a DAW can route bass/pad/arp separately.
inline int midiChannelFor(Part p) { return int(p) + 1; }

namespace seq_detail {
inline double hash01(uint64_t a, uint64_t b) {
    uint64_t z = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return double(z >> 11) * (1.0 / 9007199254740992.0);
}

// [ANNAHME] Swing delays the off-beat 8th (or 16th) by up to half a grid step.
inline double swingShift(double beat, double swing) {
    if (swing <= 0.0) return 0.0;
    const double frac = beat - std::floor(beat);
    auto near = [](double x, double y) { return std::abs(x - y) < 1e-6; };
    if (near(frac, 0.5)) return swing * 0.5;
    if (near(frac, 0.25) || near(frac, 0.75)) return swing * 0.25;
    return 0.0;
}

// The nearest line of the raster, but never into another chord: a chord stays where it
// starts, whatever the raster, and its notes stay inside it.
inline double quantizeBeat(double beat, double raster, double chordStart, double chordEnd) {
    double best = chordStart;
    const double k = std::floor(beat / raster);
    for (double x : {k * raster, (k + 1.0) * raster})
        if (x >= chordStart - 1e-6 && x < chordEnd - 1e-6 && std::abs(x - beat) < std::abs(best - beat) - 1e-9) best = x;
    return best;
}
}  // namespace seq_detail

inline PlaySnapshot buildSnapshot(const Seed& seed, Stage stage, float densityOffset = 0.0f, bool everything = true);

// Builds the snapshot for the seed's current stage.
inline PlaySnapshot buildSnapshot(const Seed& seed) { return buildSnapshot(seed, seed.currentStage); }

// Written notes count from the key note, taken as -6..+5 around C.
inline int handKey(int keyPc) { return (keyPc + 6) % 12 - 6; }
// The factor a stage puts on every velocity. [ANNAHME] 0.7 = unchanged, 0 = 40 %, 1 = 125 %.
inline double stageVelocity(const StageSettings& st) { return 0.4 + 0.85 * double(st.velocity); }

// The added voices lie high already, a stage only takes them down.
inline int stageOctave(const StageSettings& st, int lane) { return lane >= 3 ? std::min(0, st.octaveShift) : st.octaveShift; }

// The genome the arranger gets in a stage.
// [ANNAHME] The stage's chordComplexity is blended 50/50 with the complexity gene.
inline Genome playGenome(const Seed& seed, Stage stage) {
    Genome g = seed.genomeFor(stage);
    g[gene::Complexity] = std::clamp(0.5f * (g[gene::Complexity] + seed.stage(stage).chordComplexity), 0.0f, 1.0f);
    // With drums everything runs in their sixteenths, no triplets against them.
    if (seed.kick.on && detail::geneIndex(g[gene::ArpRate], 3) == 2) g[gene::ArpRate] = 0.5f;
    return g;
}

// densityOffset (-1..1) comes from the performance control and is not saved in the seed.
// everything = false: only what the arranger writes, for judging many throws quickly.
inline PlaySnapshot buildSnapshot(const Seed& seed, Stage stage, float densityOffset, bool everything) {
    using namespace seq_detail;
    PlaySnapshot snap;
    snap.stage = stage;
    const StageSettings& st = seed.stage(stage);
    const Genome g = playGenome(seed, stage);

    ArrangerSettings as;
    as.bars = seed.loopBars;
    as.seed = seed.randomSeed;
    as.progression = seed.progression;
    as.fixed = seed.fixedChords;
    as.stable = seed.stableChords;
    as.composed = seed.composed;
    as.phrased = seed.stableChords && seed.phrased;
    as.turns = seed.turns;
    as.turnAmount = double(seed.turnAmount);
    as.turnSeed = seed.turnSeed;
    const double density = double(std::clamp(st.density + densityOffset, 0.0f, 1.0f));
    if (as.stable) as.density = density;
    snap.arrangement = Arranger::generate(g, as);
    snap.loopLengthBeats = snap.arrangement.loopLengthBeats();
    snap.beatsPerBar = snap.arrangement.beatsPerBar;
    snap.attackMs = st.attackMs;
    snap.releaseMs = st.releaseMs;
    snap.brightness = st.brightness;

    // Seeds of version 1: density thins pad chords (whole chord) and arp notes; bass always plays.
    // All others hand it to the arranger, which fills the bars.
    const double keep = as.stable ? 2.0 : 0.3 + 0.7 * density;
    const double velScale = stageVelocity(st);
    const uint64_t thinSeed = seed.randomSeed ^ (uint64_t(stage) << 56);
    const double swing = double(st.swing);
    const double loopLen = snap.loopLengthBeats;
    const double chosen = quantizeGrids()[size_t(std::clamp(seed.quantize, 0, int(quantizeGrids().size()) - 1))].beats;
    const double raster = chosen > 0.0 ? chosen : seed.kick.on ? 0.25 : 0.0;   // the drums play sixteenths, the others follow
    const auto& chords = snap.arrangement.chords;
    const double perBeat = seed.turns ? 4.0 : 2.0;  // the finest step a pad chord starts on
    size_t slot = 0;
    std::vector<double> taken(128 * size_t(kNumLanes), -1.0);  // quantized: the last start per part and pitch

    std::vector<NoteEvent> written = snap.arrangement.notes;
    if (everything) {
        const auto lineOf = [&](Part p) -> const Line* {
            for (const auto& l : seed.lines) if (l.part == p) return &l;
            return nullptr;
        };
        const double calm = std::clamp(0.2 + 0.6 * density, 0.0, 1.0);
        written.erase(std::remove_if(written.begin(), written.end(), [&](const NoteEvent& n) { return !seed.parts[size_t(laneOf(n.part))] || lineOf(n.part) != nullptr || !seed.sequences[size_t(laneOf(n.part))].empty(); }), written.end());
        auto join = [&](std::vector<NoteEvent> more) { written.insert(written.end(), more.begin(), more.end()); };
        for (Part p : {Part::Bass, Part::Arp})
            if (const auto* l = lineOf(p); l != nullptr && seed.parts[size_t(laneOf(p))]) join(voices::composed(snap.arrangement, *l, calm, seed.randomSeed));
        auto sequence = [&](int lane, double much) { return sequences::play(snap.arrangement, sequences::patternOf(seed.sequences[size_t(lane)], lane), lane, much, seed.randomSeed); };
        for (int lane = 0; lane < 3; ++lane)
            if (seed.parts[size_t(lane)] && !seed.sequences[size_t(lane)].empty() && lineOf(partOfLane(lane)) == nullptr) join(sequence(lane, density));
        auto full = [&](const VoiceSettings& v) { return std::clamp(double(v.density) * (0.4 + 1.2 * density), 0.0, 1.0); };
        const auto& v = seed.voices;
        auto wants = [&](int i) { return v[size_t(i)].on && (st.lanes >> (3 + i) & 1); };
        static const int rates[] = {2, 4, 3};
        const int rate = rates[detail::geneIndex(g[gene::ArpRate], 3)];
        for (int i = 0; i < kNumVoices; ++i) {
            if (!wants(i)) continue;
            const auto& vo = v[size_t(i)];
            std::vector<NoteEvent> notes;
            if (const auto* l = lineOf(partOfLane(3 + i))) notes = voices::composed(snap.arrangement, *l, full(vo), seed.randomSeed);
            else if (!seed.sequences[size_t(3 + i)].empty()) notes = sequence(3 + i, full(vo));
            else if (i == 0) notes = voices::harmony(snap.arrangement, vo, full(vo), seed.randomSeed);
            else if (i == 1) notes = voices::melody(snap.arrangement, vo, full(vo), seed.randomSeed);
            else {  // into the gaps of the first arpeggio as it really plays
                auto now = snap.arrangement;
                now.notes = written;
                notes = voices::counterArp(now, vo, full(vo), seed.randomSeed, rate == 2 ? 4 : rate, detail::geneIndex(g[gene::ArpDirection], 4) != 1);
            }
            voices::applyGate(notes, vo.gate, snap.loopLengthBeats);
            join(std::move(notes));
        }
        std::stable_sort(written.begin(), written.end(), [](const NoteEvent& a, const NoteEvent& b) { return a.startBeat < b.startBeat; });
    }

    uint64_t idx = 0;
    for (const auto& n : written) {
        ++idx;
        const int lane = laneOf(n.part);
        if (!(st.lanes >> lane & 1)) continue;
        if (n.part == Part::Pad || n.part == Part::Arp) {
            // Pad notes of one chord share a key so they are kept or dropped together.
            const uint64_t key = n.part == Part::Pad ? uint64_t(std::llround(std::floor(n.startBeat * perBeat + 1e-6) * 96.0 / perBeat)) + (1ull << 40) : idx;
            if (hash01(thinSeed, key) >= keep) continue;
        }
        int pitch = n.pitch + 12 * (stageOctave(st, lane) + (lane >= 3 ? seed.voices[size_t(lane - 3)].octave : 0));
        if (n.part == Part::Bass) pitch = std::max(pitch, 24);  // keep bass audible
        if (pitch < 0 || pitch > 127) continue;
        // Strummed pad notes swing together with the first note of their chord.
        double grid = n.part == Part::Pad ? std::floor(n.startBeat * perBeat + 1e-6) / perBeat : n.startBeat;
        double at = n.startBeat, length = n.lengthBeats;
        if (raster > 0.0 && !chords.empty()) {
            while (slot + 1 < chords.size() && chords[slot + 1].startBeat <= n.startBeat + 1e-6) ++slot;
            const double head = chords[slot].startBeat, end = head + chords[slot].lengthBeats;
            at = quantizeBeat(grid, raster, head, end);
            // Notes that fall on the same place and pitch are one note, and a single line stays one.
            auto& seen = taken[size_t(lane) * 128 + size_t(n.part == Part::Pad || n.part == Part::Harmony ? pitch : 0)];
            if (std::abs(seen - at) < 1e-6) continue;
            seen = at;
            const double over = std::max(0.0, n.startBeat + n.lengthBeats - end);  // what rang into the next chord still may
            length = std::max(0.02, std::min(n.lengthBeats, end + over - at));
            grid = at;
        }
        const double shift = swingShift(grid, swing);
        double start = at + shift;
        double len = std::max(0.02, length - shift);
        if (start >= loopLen) continue;
        len = std::min(len, loopLen - start + length);  // may ring over the seam
        const int vel = std::clamp(int(std::lround(double(n.velocity) * velScale)), 1, 127);
        snap.notes.push_back({pitch, start, len, vel, n.part});
    }
    if (everything) {
        std::vector<PlayNote> byHand;
        for (const auto& h : seed.hand) {
            const int lane = laneOf(h.part);
            if (h.bar >= seed.loopBars || lane < 0 || !(st.lanes >> lane & 1)) continue;
            if (lane < 3 && !seed.parts[size_t(lane)]) continue;
            if (h.part == Part::Kick ? !seed.kick.on : lane >= 3 && !seed.voices[size_t(lane - 3)].on) continue;
            const double from = h.bar * snap.beatsPerBar, to = from + snap.beatsPerBar;
            snap.notes.erase(std::remove_if(snap.notes.begin(), snap.notes.end(), [&](const PlayNote& n) { return n.part == h.part && n.startBeat >= from - 1e-6 && n.startBeat < to - 1e-6; }), snap.notes.end());
            for (const auto& n : h.notes) {
                const int pitch = h.part == Part::Kick ? (isDrumNote(n.pitch) ? n.pitch : kKickNote) : n.pitch + handKey(snap.arrangement.keyPc) + 12 * stageOctave(st, lane);
                if (pitch < 0 || pitch > 127) continue;
                byHand.push_back({pitch, from + n.at, n.length, std::clamp(int(std::lround(double(n.velocity) * 127.0 * velScale)), 1, 127), h.part});
            }
        }
        // What the tracks were given separately has to agree now. Seeds of version 1 stay as they were.
        if (as.stable) accord::settle(snap.notes, snap.arrangement, byHand);
        if (seed.kick.on && (st.lanes >> laneOf(Part::Kick) & 1)) {
            const double loud = 0.75 + 0.25 * double(st.velocity);
            if (st.drums & 1)
                for (int b = 0; b < int(std::lround(loopLen)); ++b)
                    snap.notes.push_back({kKickNote, double(b), 0.25, std::clamp(int((b % snap.beatsPerBar == 0 ? 112.0 : 106.0) * loud), 1, 127), Part::Kick});
            auto set = seed.drums;
            for (size_t i = 0; i < set.size(); ++i) set[i].on = set[i].on && (st.drums >> (i + 1) & 1);
            // Only what really plays in this stage makes room for the drums.
            std::vector<NoteEvent> heard;
            for (const auto& n : written) if (st.lanes >> laneOf(n.part) & 1) heard.push_back(n);
            for (const auto& n : drums::grow(snap.arrangement, heard, set, density, seed.randomSeed)) {
                const double at = n.startBeat + swingShift(n.startBeat, swing);
                if (at < loopLen) snap.notes.push_back({n.pitch, at, n.lengthBeats, std::clamp(int(std::lround(double(n.velocity) * loud)), 1, 127), Part::Kick});
            }
        }
        for (const auto& h : seed.hand)
            if (h.part == Part::Kick)
                snap.notes.erase(std::remove_if(snap.notes.begin(), snap.notes.end(), [&](const PlayNote& n) { return n.part == h.part && int(n.startBeat / snap.beatsPerBar + 1e-6) == h.bar; }), snap.notes.end());
        snap.notes.insert(snap.notes.end(), byHand.begin(), byHand.end());
    }
    std::stable_sort(snap.notes.begin(), snap.notes.end(),
                     [](const PlayNote& a, const PlayNote& b) { return a.startBeat < b.startBeat; });
    return snap;
}

// Plays a snapshot in a loop. Feed it consecutive beat ranges; it emits note-on
// and note-off events with their absolute beat position, in time order per call
// (offs before ons at the same position). Real-time safe.
class Sequencer {
public:
    struct Event {
        double beat;   // absolute (host PPQ or internal clock)
        int pitch;
        int velocity;  // 0 for note-off
        Part part;
        bool on;
    };

    static constexpr int kMaxActive = 512;

    // Emits note-offs for every sounding note at `beat`.
    template <class Emit>
    void allNotesOff(double beat, Emit&& emit) {
        for (int i = 0; i < numActive_; ++i)
            emit(Event{beat, active_[size_t(i)].pitch, 0, active_[size_t(i)].part, false});
        numActive_ = 0;
        expectedNext_ = -1.0;
    }

    int activeCount() const { return numActive_; }

    // Plays [beatStart, beatEnd). A jump in the clock (seek, loop in the DAW)
    // ends all sounding notes first.
    template <class Emit>
    void process(double beatStart, double beatEnd, const PlaySnapshot& snap, Emit&& emit) {
        if (beatEnd <= beatStart) return;
        if (expectedNext_ >= 0.0 && std::abs(beatStart - expectedNext_) > 1e-3) allNotesOff(beatStart, emit);
        expectedNext_ = beatEnd;

        const double len = snap.loopLengthBeats;
        const double from = std::max(0.0, beatStart);
        if (len <= 0.0 || snap.notes.empty() || beatEnd <= from) {
            releaseEndingBefore(beatEnd, emit);
            return;
        }

        double loopStart = std::floor(from / len) * len;
        for (; loopStart < beatEnd; loopStart += len) {
            const double a = std::max(from, loopStart) - loopStart;
            const double b = std::min(beatEnd, loopStart + len) - loopStart;
            auto it = std::lower_bound(snap.notes.begin(), snap.notes.end(), a,
                                       [](const PlayNote& n, double v) { return n.startBeat < v; });
            for (; it != snap.notes.end() && it->startBeat < b; ++it) {
                const double at = loopStart + it->startBeat;
                releaseEndingBefore(at + 1e-9, emit);  // keep time order
                startNote(at, *it, emit);
            }
        }
        releaseEndingBefore(beatEnd, emit);
    }

private:
    struct Active {
        int pitch;
        Part part;
        double endBeat;
    };

    template <class Emit>
    void releaseEndingBefore(double beat, Emit&& emit) {
        // Release in time order (small list, simple selection).
        for (;;) {
            int best = -1;
            for (int i = 0; i < numActive_; ++i)
                if (active_[size_t(i)].endBeat < beat && (best < 0 || active_[size_t(i)].endBeat < active_[size_t(best)].endBeat))
                    best = i;
            if (best < 0) return;
            const Active a = active_[size_t(best)];
            emit(Event{a.endBeat, a.pitch, 0, a.part, false});
            removeAt(best);
        }
    }

    template <class Emit>
    void startNote(double at, const PlayNote& n, Emit&& emit) {
        // Same pitch on the same layer still sounding: end it first (retrigger).
        for (int i = 0; i < numActive_; ++i) {
            if (active_[size_t(i)].pitch == n.pitch && active_[size_t(i)].part == n.part) {
                emit(Event{at, n.pitch, 0, n.part, false});
                removeAt(i);
                break;
            }
        }
        if (numActive_ >= kMaxActive) {  // steal the oldest
            emit(Event{at, active_[0].pitch, 0, active_[0].part, false});
            removeAt(0);
        }
        emit(Event{at, n.pitch, n.velocity, n.part, true});
        active_[size_t(numActive_++)] = Active{n.pitch, n.part, at + n.lengthBeats};
    }

    void removeAt(int i) {
        for (int k = i; k + 1 < numActive_; ++k) active_[size_t(k)] = active_[size_t(k) + 1];
        --numActive_;
    }

    std::array<Active, kMaxActive> active_{};
    int numActive_ = 0;
    double expectedNext_ = -1.0;
};

}  // namespace keimling
