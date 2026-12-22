// Proposals from a language model over OpenRouter, checked by our own rules and by Jev.
// The model only decides (chords by name, settings from fixed lists); the notes are
// built here. Everything runs on its own thread, the audio thread never waits for it.
#pragma once

#include <juce_core/juce_core.h>
#include <keimling/Check.h>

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

struct Request
{
    keimling::Seed seed;
    bool everything = false;     // also density and sounds ("Gene würfeln")
    uint64_t dice = 0;
    juce::String key, model;
};

struct Result
{
    bool ok = false;
    keimling::Seed seed;
    juce::String note;           // for the user, in German
    double judge = 0.0, jev = 0.0;
    juce::StringArray log;       // what became of each proposal (for tests)
};

// The pieces, open for tests.
juce::String requestBody (const Request&, int direction);
bool applyProposal (const juce::var& proposal, const Request&, keimling::Seed& out, juce::String& why);
juce::String jevBody (const keimling::Seed&);
double jevScore (const juce::var& answer);             // 0..1, below 0 = no usable answer
constexpr double kJevAccept = 0.4;                     // good enough in any case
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
    bool take (Result&);                               // true once per finished question
private:
    void run() override;
    Result compose();
    Result checkKey();
    std::vector<Reply> askAll (const juce::StringArray& urls, const juce::StringArray& bodies, int timeoutMs);
    Request req_;
    bool checking_ = false;
    std::atomic<bool> busy_ { false }, done_ { false };
    Result result_;
};

} // namespace ai
