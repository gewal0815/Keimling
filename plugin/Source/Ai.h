// Proposals from a language model over OpenRouter, checked by our own rules and by Jev.
// The model only decides (chords by name, settings from fixed lists); the notes are
// built here. Everything runs on its own thread, the audio thread never waits for it.
#pragma once

#include "Grow.h"

#include <juce_core/juce_core.h>
#include <keimling/Check.h>
#include <keimling/Form.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace ai {

struct Model { const char* id; const char* name; const char* effort; };  // effort nullptr = as the model likes
const std::vector<Model>& models();

// The key of this computer. Windows encrypts it for the user account, macOS keeps it in
// the keychain. It is never part of a project, a preset, a log or an answer to the page.
namespace key {
    bool present();
    juce::String load();
    bool save (const juce::String&);   // empty = remove
    void forget();                     // look again next time
}

struct Settings { bool on = true; juce::String model; };
Settings loadSettings();
void saveSettings (const Settings&);
juce::File folder();                                   // tests point it elsewhere
void setFolder (const juce::File&);

struct Reply { int status = 0; juce::String body; };  // status 0 = no connection
// Sends one request; body empty = GET. Tests replace it.
using Transport = std::function<Reply (const juce::String& url, const juce::String& key, const juce::String& body,
                                       int timeoutMs, const std::function<bool()>& cancelled)>;
void setTransport (Transport);

struct Scene;                                          // what the layers sound like now, AiEar.h
struct Player;                                         // how a whole song is played, AiEar.h

// One bar to think about: other chords for it, or other pitches for some of its notes.
struct BarTask
{
    bool on = false;
    juce::String style;                                // "EDM", "Techno" ...
    std::vector<std::pair<int, keimling::Chord>> before, now, after;   // place in sixteenths, chord
    struct Note { int pitch; double at, length; };
    std::vector<Note> notes;                           // empty: the chords are asked for
    juce::String part;                                 // whose notes, in English
    juce::String others;                               // what the other parts play in this bar
};
struct BarIdea
{
    juce::String name;
    std::vector<keimling::FixedChord> chords;          // of the whole bar
    std::vector<int> pitches;                          // one for each note of the task
    double jev = -1.0;
};

// New lines for whole parts, written against everything that already plays.
struct PartTask
{
    std::vector<int> lanes;                            // 0 bass, 2 arpeggio, 3 harmony, 4 melody, 5 second arpeggio
    juce::String around;                               // what the other tracks of the song play, as text
    juce::String style;
};

struct Request
{
    keimling::Seed seed;
    bool everything = false;     // also density and sounds ("Gene würfeln")
    bool turnsOnly = false;      // the chords on the one stay, only the changes inside the bars are new
    // The whole song: the model sees what is there, says what it lacks, sets who plays in which phase and
    // may add tracks. Then the lines are written against the new chords, in the same question.
    bool song = false;
    int mayPlay = 0x3ff;         // elements (Form.h) it may use; what another track plays already is left out
    bool mayTime = false;        // also how long the phases last
    juce::String hint;           // why the round before was refused
    uint64_t dice = 0;
    juce::String key, model;
    std::shared_ptr<const Scene> scene;   // for new sounds: "everything" or "listen"
    std::shared_ptr<const Player> player; // set: the finished song is listened to and mended
    bool listen = false;         // the AI listens and only the sounds change
    BarTask bar;
    PartTask parts;              // lanes empty = no such task
};

struct Result
{
    bool ok = false;
    keimling::Seed seed;
    juce::String note;           // for the user, in German
    double judge = 0.0, jev = 0.0;
    std::array<juce::String, 3> heard, issue;   // after listening: per layer
    bool mended = false;         // sounds, levels or notes were changed after listening
    std::vector<keimling::Line> lines;   // for a PartTask, one for each lane
    std::vector<BarIdea> ideas;  // for a BarTask, the best first
    juce::String check;          // what the song had and what it lacked, in German
    juce::StringArray log;       // what became of each proposal (for tests)
};

// The pieces, open for tests.
juce::var answerOf (const Reply&);                     // the JSON the model wrote, void if there is none
juce::String requestBody (const Request&, int direction);
bool applyProposal (const juce::var& proposal, const Request&, keimling::Seed& out, std::array<km::Character, 3>& sounds, juce::String& why);
juce::String jevBody (const keimling::Seed&, bool song = false);
juce::String barBody (const Request&, int direction);
std::vector<BarIdea> barIdeas (const juce::var& answer, const Request&);   // only what is usable
juce::String partsBody (const Request&, int direction);
bool partLines (const juce::var& answer, const Request&, std::vector<keimling::Line>&, juce::String& why);
juce::String partsJev (const Request&, const std::vector<keimling::Line>&);   // no lines: as the parts play now
// Notes as text for a model: "bar 1: A2 on 1 for 0.5, ...". Pitch, start and length in beats.
struct TextNote { int pitch; double at, length; };
juce::String notesText (std::vector<TextNote>, int bars, bool flat, int mostPerBar = 12);
double jevScore (const juce::var& answer);             // 0..1, below 0 = no usable answer
constexpr double kJevAccept = 0.4;                     // good enough in any case
constexpr double kJevEar = 0.35;                       // an analysis: true ones reached 0.30 to 0.90, false ones hardly 0.28
constexpr int kRounds = 3;                             // so often the model may try until Jev accepts
constexpr double kJevFloor = 0.2;                      // below this never; between, it must beat our own variation

// One question at a time. Message thread, except run().
class Job : private juce::Thread
{
public:
    Job();
    ~Job() override;
    void start (Request);
    void check (const juce::String& key);              // is the key valid?
    void stop();                                       // returns at once, a late answer is dropped
    bool busy() const { return busy_.load(); }
    bool listening() const { return busy_.load() && listening_.load(); }   // to the finished song
    bool take (Result&);                               // true once per finished question
private:
    void run() override;
    Result compose();
    Result composeBar();
    Result composeParts();
    bool findLines (Request, Result&);
    void writeSong (Result&);                          // the lines for a new song
    void hear (Result&);                               // play the finished song to a model that listens, mend it
    Result listen();
    Result checkKey();
    std::vector<Reply> askAll (const juce::StringArray& urls, const juce::StringArray& bodies, int timeoutMs);
    Request req_;
    bool checking_ = false;
    std::atomic<bool> busy_ { false }, done_ { false }, listening_ { false };
    Result result_;
};

} // namespace ai
