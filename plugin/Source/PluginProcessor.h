// Keimling processor: the chord engine plays the gene synth.
//
// A slot ("Keimling") = harmony seed (24 genes, 5 stages, keimling::Seed) plus
// its sound (km::Seed, stored inside the harmony seed as "sound").
//
// Threads:
// - Message thread owns the slot bank and the sound seed. Edits lock bankMutex_
//   and mark slots dirty; a 30 Hz timer rebuilds the LiveSlot of dirty slots.
// - Every gene is also a host parameter (see Params.h). The timer carries host
//   changes into the active slot and slot changes back to the parameters. The
//   audio thread reads sound genes straight from the parameters.
// - Audio thread: picks slot and stage by song position, plays the notes with
//   the Sequencer into bass, pad, arp, the added voices and the kick, and live
//   notes into a synth of their own.
//   It never locks a mutex or allocates (only an offline bounce may rebuild there).
#pragma once

#include "AiEar.h"
#include "Ideas.h"
#include "Kick.h"
#include "Params.h"
#include "SoundSeed.h"
#include "Synth.h"
#include "song/Grow.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <keimling/Check.h>
#include <keimling/Sequencer.h>
#include <keimling/seed/SeedBank.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

class KeimlingProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    KeimlingProcessor();
    ~KeimlingProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Keimling"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // ---- UI commands (message thread), see docs/plugin.md ----
    juce::var command(const juce::String& name, const juce::var& args);
    juce::var stateVar() const;          // sound seed
    juce::var harmonyVar() const;        // active slot, stages, performance controls
    juce::var positionVar() const;       // small, sent ~15x per second
    juce::var branchesVar() const;
    juce::var defsVar() const;
    int stateVersion() const { return version.load(); }
    int harmonyVersion() const { return harmonyVersion_.load(); }

    void syncNow() { timerCallback(); }  // carries out what the timer would do next (tests)

    juce::AudioProcessorValueTreeState params;

    // ---- For the arrangement that hosts this Keimling on a track ----
    // Track mode (not saved): while the song plays the own loop is silent, only incoming notes play. Channel 1 is
    // the bass, 2 the pad, 3 the arpeggio, 12 to 15 harmony, melody, second arpeggio and kick when they
    // are switched on, every other channel the live sound.
    void setTrackMode(bool on);
    bool trackMode() const { return trackMode_.load(); }
    struct TrackNote { int part, pitch; double start, length; int velocity; };
    // What the own loop plays in [from, from + beats) of the song, phases included.
    // Starts count from `from`. Transpose is not included, it acts while playing.
    std::vector<TrackNote> trackNotes(double beats, double from = 0.0) const;
    double naturalBeats() const;         // one pass: all phases, or the loop of the chosen phase
    // The clip that is linked to this Keimling, for display only (not saved). `part`
    // is -1 for notes without a part. beats = 0: no clip, the page shows its own loop.
    void showTrackNotes(std::vector<TrackNote> notes, double beats, std::vector<int> editedBars, double startBeat = 0.0);
    std::function<void()> onSendToTrack; // button "In die Spur": write the whole chord set into the clip
    std::function<void()> onTransport;   // space bar in the UI: start or stop the song
    // Message thread, shortly after an edit in the UI that changes the notes.
    std::function<void()> onChordsEdited;
    // The song around this track. `onAround`: what the other tracks play over the first bars of the
    // own run, as text for the language model. `onJoin`: take over chords and phases of the song.
    std::function<juce::String()> onAround;
    std::function<int()> onTaken;    // lanes that other Keimling tracks of the song play already, a bit for each
    std::function<bool()> onJoin;
    std::function<void()> onFitClip;             // make the clip as long as all phases
    std::function<void(double)> onLocate;        // move the song to this beat of the own run
    keimling::Seed harmonySeed() const { return activeSeed(); }
    int lanesInUse() const;                      // bit per lane that is switched on
    // Chords, key, loop and phases of `song`. A fresh track also gets the parts that are still missing there.
    void joinSong(const keimling::Seed& song, bool fresh, int lanesTaken);
    bool adaptParts();                           // the AI writes the added parts to fit; false: no key

private:
    using HSeed = keimling::Seed;

    // ---- Sound seed ----
    void changed();                      // sound seed -> audio thread and parameters
    void pushHistory() { history.push(seed); }
    int selBranch() const;
    float selGrowth() const;
    void setSelection(int branch, float t);
    juce::var soundCommand(const juce::String& name, const juce::var& a, bool& handled);

    // ---- Harmony / slots ----
    juce::var songCommand(const juce::String& name, const juce::var& a, bool& handled);
    juce::var harmonyCommand(const juce::String& name, const juce::var& a, bool& handled);
    juce::var chordsVar(int stage) const;
    juce::var notesVar(int stage, double from, double to) const;
    juce::var choicesVar(int stage, int bar, int pos, const juce::var& draft = {}) const;
    juce::var exportMidi(int stage);
    juce::var clipChordsVar() const;
    juce::var clipNotesVar(double from, double to) const;
    void timerCallback() override;
    void markHarmonyDirty() { ++harmonyVersion_; harmonyDirty_.store(true); }
    void rebuildSlot(int slot);
    void edited() { ++editCount_; edited_ = true; editTime_ = juce::Time::getMillisecondCounter(); }
    uint64_t noteFingerprint() const;
    void evenOutBranches();              // branches about as loud as their seed
    void mutateOnLoop(int loops);
    int activeSlot() const;
    void setActiveSlot(int slot);
    void switchSlot(int slot);
    void storeSoundInSlot(int slot);     // km seed -> slot (bankMutex_ held)
    void loadSoundFromSlot(int slot);    // slot -> km seed (bankMutex_ held)
    void soundReplaced();                // after loadSoundFromSlot: garden, history, parameters

    // ---- Parameters <-> active slot ----
    void setParam(const juce::String& id, float value);
    void pushSoundGenes();
    void pushHarmony();                  // genome and phase -> parameters
    bool pullSoundGenes();
    bool pullHarmony();                  // also called by an offline bounce
    void gesture(juce::RangedAudioParameter*, bool begin);

    // ---- Undo for harmony ----
    struct HEdit { HSeed seed; bool withSound = false; };
    struct HHistory { std::deque<HEdit> undo, redo; juce::String lastTag; juce::uint32 lastTime = 0; };
    void remember(const juce::String& tag, bool withSound = false);
    bool undoHarmony(bool redo);
    juce::var editHarmony(const juce::String& tag, const std::function<void(HSeed&)>& fn);  // one undo step

    // ---- A song on the branches (song/, docs/song-seed.md). Message thread. ----
    juce::var songVar() const;
    void takeSong();                     // an import has finished: plant it
    void plantSong(const song::SongPtr&);
    std::shared_ptr<const km::Body> bodyFor(const song::SongPtr&, const juce::String& snippet, int branch, juce::uint32 branchSeed);
    song::Import import_;
    int importSeen_ = 0;
    std::unique_ptr<juce::FileChooser> chooser_;
    struct Heard { juce::String key; std::shared_ptr<const km::Body> body; };
    std::vector<Heard> bodies_;          // guarded by buildMutex_; held until nobody else does, so nothing is freed on the audio thread
    juce::String storedSong_;            // song part of the sound seed as the slot knows it
    juce::String songPart() const;
    static bool parseBranch(const std::string& s, int& branch, float& growth);   // "ast:<1..7>:<0..1>"
    std::array<std::string, 3> keepSnippets(const std::array<std::string, 3>& now, std::array<std::string, 3> next) const;

    // ---- Proposals from a language model (Ai.h). Message thread; the audio never waits for it. ----
    juce::var aiVar() const;
    juce::var aiSettings(const juce::var& a);
    bool askAi(bool everything, bool turnsOnly = false);  // false: not possible, do it here
    bool askEar(const std::array<bool, 3>& layers);   // the AI listens and makes new sounds
    bool askParts(std::vector<int> lanes);            // new lines for these lanes, against all that plays
    void growHere(const std::array<bool, 3>& layers);
    std::shared_ptr<ai::Player> player() const;                                 // how a whole song sounds here
    std::shared_ptr<ai::Scene> scene(const std::array<bool, 3>& layers) const;  // what plays now
    void takeAi();                       // an answer has arrived
    void localVariation(bool everything);
    juce::var recipeCommand(const juce::String& name, const juce::var& a, bool& handled);  // what "Neue Variation" follows
    juce::var recipesVar() const;
    // ---- Phases, added voices, kick, single bars and notes (NodeCommands.cpp) ----
    juce::var nodeCommand(const juce::String& name, const juce::var& a, bool& handled);
    juce::var nodeVar(const HSeed& s, int stage, int bar) const;           // a bar between its neighbours
    void applyDraft(HSeed& s, int stage, int bar, const juce::var& draft) const;
    // Chooses chords. The others in their bars stay, unless these are to be the whole bar;
    // notes written by hand follow their new chord.
    static void setChords(HSeed& s, int stage, const std::vector<keimling::FixedChord>& chords, bool wholeBar = false);
    keimling::PlaySnapshot playing(const HSeed& s, int stage) const;
    void audition(const HSeed& s, int stage, int bar);
    void stopAudition();
    HSeed activeSeed() const { std::lock_guard<std::mutex> lock(bankMutex_); return bank_.seed(bank_.activeSlot()); }
    juce::var nodeIdeas_;                // what the AI proposed for a bar
    int nodeIdeasId_ = 0;
    juce::String growVoice(int lane, const HSeed& s);
    // Chords that differ from what was saved or loaded: the page asks where to keep them.
    uint64_t chordMark(int slot) const;
    void settle(int slot);
    std::array<uint64_t, keimling::kNumSeedSlots> settled_{}, later_{};
    juce::String openedRecipe_;          // the file that was opened last, for the page
    void tell(const juce::String& text) { aiNote_ = text; ++aiNoteId_; ++harmonyVersion_; }
    uint64_t dice() { return (uint64_t(uint32_t(rng_.nextInt())) << 32) | uint64_t(uint32_t(rng_.nextInt())); }
    ai::Job ai_;
    struct Asked { bool open = false, everything = false, listen = false, turns = false, node = false; std::array<bool, 3> layers{}; int slot = 0, edit = 0; std::vector<int> parts{}; };
    Asked asked_;
    bool hearing_ = false;                 // as the UI knows it
    std::atomic<int> editCount_{0};                  // what the user changed; an answer to an older state is dropped
    std::atomic<float> songBpm_{120.0f};
    juce::String aiNote_;
    juce::var aiReport_;                             // the last sound analysis, for the page
    int aiNoteId_ = 0;

    km::Seed seed = km::makeInitSeed();
    km::Branches branches = km::makeBranches(seed.branchSeed);
    km::History history;
    km::SeedLibrary library{km::SeedLibrary::defaultFolder()};
    bool dirty = false;
    std::atomic<int> version{1};

    // ---- Macros: each knob moves any number of genes ----
    struct MacroTarget { int gene = -1; float depth = 0.0f; };
    static constexpr int kMacroTargets = 12;
    using MacroMap = std::array<std::array<MacroTarget, kMacroTargets>, km::numMacros>;
    void resetMacros();

    struct Shared {
        std::array<bool, km::NG> locks{};
        km::Branches br{};
        MacroMap macros{};
    };
    juce::SpinLock sharedLock;
    Shared shared;
    std::atomic<int> sharedVersion{1};
    std::array<juce::String, km::numMacros> macroNames_;

    // ---- Slots ----
    // A synth, its mixer bus, TrackNote::part and MIDI channel - 1 share one number:
    // 0..2 bass, pad, arp; 3 live notes; 4..10 branches with a snippet; 11..13 harmony,
    // melody, second arpeggio; 14 the kick (a sample player instead of a synth).
    static constexpr int kLayers = 3;
    static constexpr int kSynths = kLayers + 1;
    static constexpr int kAst = km::numBranches;
    static constexpr int kAstPart = 4;
    static constexpr int kExtra = int(keimling::Part::Harmony);
    static constexpr int kVoices = kExtra + keimling::kNumVoices;
    static constexpr int kKick = int(keimling::Part::Kick);
    static constexpr int kBuses = kKick + 1;
    static constexpr int kLanes = keimling::kNumLanes;
    static_assert(kAstPart + kAst == kExtra && kKick == kVoices && kBuses == keimling::kNumParts);
    static bool isAst(size_t s) { return s >= size_t(kAstPart) && s < size_t(kExtra); }
    static int laneOf(size_t part) { return keimling::laneOf(keimling::Part(part)); }
    // Lanes 0..5: which kind of sound suits (0 bass, 1 pad, 2 arpeggio).
    static int kindOf(int lane) { return lane < 3 ? lane : lane == 3 ? 1 : 2; }
    // Everything the audio thread needs from one slot. Immutable once built.
    struct LiveSlot {
        std::array<keimling::PlaySnapshot, keimling::kNumStages> stage;
        keimling::PhasePath path;
        std::array<float, 3> trim{1.0f, 1.0f, 1.0f};
        km::Genome genes{};                          // own sound (the active slot uses the parameters)
        std::array<bool, kVoices> hasSound{};        // layer has its own sound ...
        std::array<km::Genome, kVoices> sound{};     // ... this one
        struct OnBranch { int branch = -1; float growth = 0.0f; };
        std::array<OnBranch, kVoices> onBranch{};    // ... or grows on a branch of the plant
        std::array<km::Grown, kVoices> grown{};      // ... or has grown out of the DNA and follows it
        struct Extra { bool on = false; float level = 0.0f; };
        std::array<Extra, keimling::kNumVoices> extra{};
        struct { bool on = false; float tune = 0.0f, decay = 1.0f, room = 0.0f; } kick;
        // Kick, hat, shaker, clap (keimling::drumOf + 1)
        struct Drum { float level = 0.0f; const km::KickSample* sample = nullptr; };
        std::array<Drum, keimling::kNumDrums + 1> drums;
        std::array<std::array<int8_t, 6>, 12> keyChord{};  // one-finger chords, -1 = unused
        song::SongPtr song;                          // null: a plant without a song
        km::Branches branches{};
        std::array<bool, km::NG> locks{};
        struct OnAst { std::shared_ptr<const km::Body> body; float t = 0, level = 0; bool on = false; };
        std::array<OnAst, kAst> ast{};
        std::array<std::array<keimling::PlaySnapshot, kAst>, keimling::kNumStages> astNotes;
    };
    using LivePtr = std::shared_ptr<const LiveSlot>;

    mutable std::mutex bankMutex_;
    keimling::SeedBank bank_;
    std::array<HHistory, keimling::kNumSeedSlots> hHistory_;
    juce::Random rng_;
    int soundSlot_ = 0;                  // slot whose sound is in `seed`
    std::atomic<int> boundSlot_{0};      // slot the gene parameters stand for, -1 while switching

    std::array<LivePtr, keimling::kNumSeedSlots> live_;
    std::mutex buildMutex_;              // guards retired_
    std::vector<LivePtr> retired_;
    std::atomic<bool> harmonyDirty_{true};
    std::atomic<int> harmonyVersion_{1}, chordsVersion_{1};
    std::atomic<bool> trackMode_{false}, hostPlaying_{false};
    bool edited_ = false;                // the UI changed something, onChordsEdited may be due
    juce::uint32 editTime_ = 0;
    struct Clip { std::vector<TrackNote> notes; double beats = 0.0, start = 0.0; std::vector<int> edited; int version = 0; };
    Clip clip_;                          // message thread
    std::array<std::atomic<float>, kVoices> branchGain_{};      // see evenOutBranches
    std::array<km::Genome, kVoices + 1> gainFor_{};
    std::array<const km::Body*, kVoices + 1> gainBody_{};
    std::array<float, kVoices + 1> gainDb_{}, gainCross_{};
    juce::uint32 gainTime_ = 0;
    uint64_t knownNotes_ = 0;            // fingerprint the host knows

    // ---- Parameters ----
    struct Bound { juce::RangedAudioParameter* p = nullptr; std::atomic<float>* raw = nullptr; float last = 0.0f; };
    std::array<Bound, km::NG> geneP_;
    std::array<Bound, km::numHarmonyGenes> harmP_;
    Bound phaseP_;
    std::vector<Bound> watched_;         // shown in the harmony view, only watched for changes
    std::vector<std::pair<juce::RangedAudioParameter*, juce::uint32>> openGestures_;

    std::atomic<float>*pBranch = nullptr, *pGrowth = nullptr, *pPlay = nullptr, *pTempo = nullptr, *pSlot = nullptr,
                      *pTranspose = nullptr, *pDensity = nullptr, *pReverb = nullptr, *pRevSize = nullptr, *pKeys = nullptr,
                      *pBend = nullptr, *pCross = nullptr, *pLvlAst = nullptr;
    std::array<std::atomic<float>*, kSynths> pLevel{};
    std::array<std::atomic<float>*, km::numMacros> pMacro{};
    std::array<std::atomic<float>*, kLanes> pMute{}, pSolo{};
    bool laneAudible(int lane) const;

    // ---- Audio thread ----
    void updatePatches(const LiveSlot&, int slot, int stage, double bpm);
    void handleLive(const juce::MidiMessage&, int at, const LiveSlot*);
    Shared audioCopy;
    int audioSeen = 0;
    std::array<float, km::NG + km::numMacros + 6> patchKey_{};  // everything the patches depend on
    const LiveSlot* patchSlot_ = nullptr;
    km::Synth synths_[kVoices];
    std::array<keimling::Sequencer, kAst> astSeq_;
    std::array<std::array<int8_t, 128>, kAst> astSounding_{};
    km::Synth preview_;                          // a snippet as it is, for the overview
    std::shared_ptr<const km::Body> previewBody_;            // written by the message thread under previewLock_
    float previewCross_ = 0.0f;
    juce::SpinLock previewLock_;
    std::atomic<int> previewId_{0};
    int previewSeen_ = 0, previewLeft_ = 0;
    juce::AudioBuffer<float> layerBuf_;
    std::array<float, kBuses> level_{};
    std::array<km::KickPlayer, keimling::kNumDrums + 1> drums_;
    std::array<float, keimling::kNumDrums + 1> drumLevel_{};
    std::vector<float> drumBuf_, duck_;   // duck_: how far the kick pushes the others back, 0..1
    float duckNow_ = 0.0f, duckTo_ = 0.0f;
    int duckHold_ = 0;
    void renderDrums(const LiveSlot*, int n, double bpm, bool& heard, bool& ducks);
    juce::Reverb reverb_;
    int reverbTail_ = 0;
    juce::MidiMessageCollector uiNotes;
    juce::MidiBuffer generated_, live_in_, midiOut_;
    std::array<std::array<bool, 128>, kLanes> outOn_{};        // layer notes the MIDI output holds
    keimling::Sequencer sequencer_;
    std::array<std::array<int8_t, 128>, kBuses> sounding_{};   // written pitch -> transposed pitch
    struct Held { std::array<int8_t, 6> notes{-1, -1, -1, -1, -1, -1}; bool out = false; };
    std::array<Held, 128> held_{};
    std::array<std::array<int8_t, 128>, kBuses> trackOn_{};    // track notes: written pitch -> played pitch
    bool wasTrack_ = false;
    std::array<int, 128> liveRef_{};
    double sampleRate_ = 44100.0;
    double internalBeat_ = 0.0;
    double playedTo_ = 0.0;              // audio thread: up to here the sequencer has played
    bool wasPlaying_ = false;
    int64_t lastLoop_ = -1;

    std::atomic<int> pendingLoops_{0};
    std::atomic<double> loopBeat_{0.0}, songBeat_{0.0};
    std::atomic<int> playStage_{0}, playBar_{0}, playStep_{0};
    // ---- Listening to one bar between its neighbours, once (NodeCommands.cpp) ----
    using Snap = std::shared_ptr<const keimling::PlaySnapshot>;
    Snap audition_;                      // written by the message thread, atomically
    std::deque<Snap> auditions_;         // message thread: keeps the last ones alive for the audio thread
    std::atomic<int> auditionId_{0};
    std::atomic<double> auditionBeat_{-1.0};   // -1 = none
    int auditionSeen_ = 0;               // audio thread from here
    Snap auditionNow_;
    double auditionAt_ = 0.0;
    keimling::Sequencer auditionSeq_;
    std::atomic<double> seekTo_{-1.0};         // the own loop goes on from here
    std::atomic<bool> running_{false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeimlingProcessor)
};
