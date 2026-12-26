#include "Song.h"
#include "Gentle.h"
#include "Split.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>

namespace song
{
using juce::File;
using juce::String;
using juce::var;

static const char* const keys[numRoles] = { "bass", "akkorde", "pad", "lead", "stimme", "silben", "harmonie" };
static const char* const names[numRoles] = { "Bass", "Akkorde", "Pad", "Lead", "Stimme", "Silben", "Harmonie" };
const char* roleKey (int r) { return keys[(size_t) juce::jlimit (0, numRoles - 1, r)]; }
const char* roleName (int r) { return names[(size_t) juce::jlimit (0, numRoles - 1, r)]; }

const Snippet* Song::find (const String& id) const
{
    for (auto& s : snippets) if (s.id == id) return &s;
    return nullptr;
}

const Snippet* Song::best (int role) const
{
    static const int near[numRoles][numRoles] = {
        { Bass, Chords, Harmony, Pad, Lead, Voice, Syllable }, { Chords, Pad, Harmony, Lead, Bass, Voice, Syllable }, { Pad, Harmony, Chords, Lead, Bass, Voice, Syllable },
        { Lead, Chords, Syllable, Pad, Harmony, Voice, Bass }, { Voice, Syllable, Lead, Harmony, Chords, Pad, Bass }, { Syllable, Voice, Lead, Chords, Harmony, Pad, Bass },
        { Harmony, Pad, Chords, Lead, Voice, Bass, Syllable } };
    for (const int r : near[juce::jlimit (0, numRoles - 1, role)])
        for (auto& s : snippets) if (s.role == r) return &s;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------
File songFolder()
{
    const auto env = juce::SystemStats::getEnvironmentVariable ("KEIMLING_LIEDER", {});     // for tests
    return env.isNotEmpty() ? File (env)
                            : File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Keimling").getChildFile ("Lieder");
}

static bool validId (const String& u) { return u.length() == 36 && u.containsOnly ("0123456789abcdef-"); }

template <class C> static var listOf (const C& c, double digits)
{
    juce::Array<var> a;
    for (const auto v : c) a.add (std::round (double (v) * digits) / digits);
    return a;
}

bool save (const Song& s)
{
    if (! validId (s.uuid)) return false;
    const auto dir = songFolder().getChildFile (s.uuid);
    if (! dir.createDirectory()) return false;
    juce::FlacAudioFormat flac;
    juce::Array<var> list;
    for (auto& x : s.snippets)
    {
        const auto f = dir.getChildFile (x.id + ".flac");
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
        if (out == nullptr) return false;
        auto w = flac.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (kRate).withNumChannels (2).withBitsPerSample (24));
        const float* ch[2] = { x.audio.l.data(), x.audio.r.data() };
        if (w == nullptr || ! w->writeFromFloatArrays (ch, 2, int (x.audio.size()))) return false;
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", x.id);
        o->setProperty ("role", roleKey (x.role));
        o->setProperty ("note", x.note);
        o->setProperty ("root", x.root);
        o->setProperty ("tonal", x.tonal);
        o->setProperty ("poly", x.poly);
        o->setProperty ("quality", x.quality);
        o->setProperty ("loopA", x.loopA);
        o->setProperty ("loopB", x.loopB);
        o->setProperty ("chroma", listOf (x.chroma, 1000));
        o->setProperty ("wave", listOf (x.wave, 100));
        list.add (var (o));
    }
    auto* o = new juce::DynamicObject();
    const var root (o);
    o->setProperty ("format", "keimling-song");
    o->setProperty ("version", 1);
    o->setProperty ("uuid", s.uuid);
    o->setProperty ("name", s.name);
    o->setProperty ("bpm", s.bpm);
    auto* g = new juce::DynamicObject();
    for (int r = 0; r < numRoles; ++r)
    {
        auto* q = new juce::DynamicObject();
        q->setProperty ("chance", listOf (s.groove[(size_t) r].chance, 1000));
        q->setProperty ("force", listOf (s.groove[(size_t) r].force, 1000));
        q->setProperty ("length", s.groove[(size_t) r].length);
        g->setProperty (roleKey (r), var (q));
    }
    o->setProperty ("groove", var (g));
    o->setProperty ("snippets", list);
    return dir.getChildFile ("song.json").replaceWithText (juce::JSON::toString (root));
}

static std::shared_ptr<Song> read (const File& dir, bool audio)
{
    const auto v = juce::JSON::parse (dir.getChildFile ("song.json"));
    if (v["format"].toString() != "keimling-song") return nullptr;
    auto s = std::make_shared<Song>();
    s->uuid = dir.getFileName();
    s->name = v["name"].toString();
    s->bpm = juce::jlimit (40.0, 240.0, double (v["bpm"]));
    auto fill = [] (auto& to, const var& from) { if (auto* a = from.getArray()) for (int i = 0; i < std::min (int (to.size()), a->size()); ++i) to[(size_t) i] = juce::jlimit (0.0f, 1.0f, float (double ((*a)[i]))); };
    for (int r = 0; r < numRoles; ++r)
    {
        const auto q = v["groove"][roleKey (r)];
        auto& g = s->groove[(size_t) r];
        fill (g.chance, q["chance"]);
        fill (g.force, q["force"]);
        g.length = juce::jlimit (0.5f, 64.0f, float (double (q["length"])));
    }
    juce::FlacAudioFormat flac;
    if (auto* a = v["snippets"].getArray())
        for (auto& q : *a)
        {
            Snippet x;
            x.id = File::createLegalFileName (q["id"].toString());
            const auto role = q["role"].toString();
            x.role = -1;
            for (int r = 0; r < numRoles; ++r) if (role == keys[r]) x.role = r;
            if (x.id.isEmpty() || x.role < 0) continue;
            x.note = q["note"].toString().substring (0, 8);
            x.root = juce::jlimit (12.0f, 110.0f, float (double (q["root"])));
            x.tonal = bool (q["tonal"]);
            x.poly = bool (q["poly"]);
            x.quality = juce::jlimit (0.0f, 1.0f, float (double (q["quality"])));
            fill (x.chroma, q["chroma"]);
            x.wave.resize (48);
            fill (x.wave, q["wave"]);
            if (audio)
            {
                std::unique_ptr<juce::AudioFormatReader> in (flac.createReaderFor (dir.getChildFile (x.id + ".flac").createInputStream().release(), true));
                if (in == nullptr || in->lengthInSamples < 64 || in->lengthInSamples > kRate * 60) continue;
                juce::AudioBuffer<float> b (2, int (in->lengthInSamples));
                in->read (&b, 0, b.getNumSamples(), 0, true, true);
                x.audio.l.assign (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
                x.audio.r.assign (b.getReadPointer (1), b.getReadPointer (1) + b.getNumSamples());
                x.loopA = int (q["loopA"]);
                x.loopB = int (q["loopB"]);
                if (x.loopA < 0 || x.loopB < x.loopA + 64 || x.loopB > b.getNumSamples()) x.loopA = x.loopB = -1;
            }
            s->snippets.push_back (std::move (x));
        }
    return s;
}

SongPtr load (const String& uuid)
{
    if (! validId (uuid)) return nullptr;
    static std::mutex m;
    static std::map<String, std::weak_ptr<const Song>> known;
    const std::lock_guard<std::mutex> g (m);
    auto& k = known[uuid];
    if (auto s = k.lock()) return s;
    SongPtr s = read (songFolder().getChildFile (uuid), true);
    if (s != nullptr && s->snippets.empty()) s = nullptr;
    k = s;
    return s;
}

std::vector<Entry> list()
{
    std::vector<Entry> out;
    for (auto& d : songFolder().findChildFiles (File::findDirectories, false))
        if (validId (d.getFileName()))
            if (const auto f = d.getChildFile ("song.json"); f.existsAsFile())
                if (const auto s = read (d, false)) out.push_back ({ s->uuid, s->name, f.getLastModificationTime().toMilliseconds(), int (s->snippets.size()) });
    std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.time > b.time; });
    return out;
}

bool remove (const String& uuid) { return validId (uuid) && songFolder().getChildFile (uuid).deleteRecursively(); }

// ---------------------------------------------------------------------------
// Import
// ---------------------------------------------------------------------------
bool readAudio (const File& f, Stereo& x, String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> in (formats.createReaderFor (f));
    if (in == nullptr || in->sampleRate < 8000 || in->numChannels < 1)
    {
        error = String::fromUTF8 ("„") + f.getFileName() + String::fromUTF8 ("“ lässt sich nicht lesen. Es gehen WAV, MP3, FLAC, AIFF und OGG.");
        return false;
    }
    const auto n = std::min (in->lengthInSamples, juce::int64 (in->sampleRate * 300.0));     // the first five minutes
    juce::AudioBuffer<float> b (2, int (n));
    in->read (&b, 0, int (n), 0, true, true);
    auto take = [&] (int c) { Mono y (b.getReadPointer (c), b.getReadPointer (c) + n); for (auto& v : y) if (! std::isfinite (v)) v = 0; return resample (y, in->sampleRate, kRate); };
    x.l = take (0);
    x.r = take (in->numChannels > 1 ? 1 : 0);
    return true;
}

int roleOfFile (const String& name)
{
    const auto n = name.toLowerCase();
    auto any = [&] (std::initializer_list<const char*> w) { for (auto* x : w) if (n.contains (x)) return true; return false; };
    if (any ({ "kick", "snare", "hihat", "hi-hat", "tom", "drum", "perc", "clap", "schlag", "beat", "cymbal" })) return -2;
    if (any ({ "bass", "808" })) return Bass;
    if (any ({ "vocal", "vox", "voice", "stimme", "gesang", "acapella" })) return Voice;
    if (any ({ "lead", "arp", "melod", "pluck" })) return Lead;
    if (any ({ "pad", "string", "atmo" })) return Pad;
    if (any ({ "chord", "akkord", "piano", "klavier", "key", "guitar", "gitarre", "stab" })) return Chords;
    if (any ({ "other", "synth", "rest", "harmon", "music", "instr" })) return Harmony;
    return -1;
}

Import::State Import::state() const { const std::lock_guard<std::mutex> g (m); return s; }
void Import::set (const std::function<void (State&)>& f) { const std::lock_guard<std::mutex> g (m); f (s); }

void Import::cancel()
{
    stop = true;
    if (thread.joinable()) thread.join();
}

void Import::start (juce::Array<File> files, bool here)
{
    cancel();
    stop = false;
    set ([] (State& x) { x.busy = true; x.what = "read"; x.part = 0; x.error = {}; x.uuid = {}; });
    thread = std::thread ([this, files, program = here ? File() : helper()]
    {
        juce::Thread::setCurrentThreadName ("Keimling Lied");
        gentleThread();
        String error;
        try { if (! program.existsAsFile() || ! runOutside (program, files)) run (files); }
        catch (const Cancelled&) {}
        catch (const std::bad_alloc&) { error = String::fromUTF8 ("Der Arbeitsspeicher reicht nicht. Schließe andere Programme und versuche es noch einmal."); }
        catch (const std::exception& e) { error = String::fromUTF8 (e.what()); }
        set ([&] (State& x) { x.busy = false; x.error = error; ++x.count; });
    });
}

// False: the program could not be started, nothing has happened yet.
bool Import::runOutside (const File& program, const juce::Array<File>& files)
{
    juce::StringArray command { program.getFullPathName(), kHelperFlag };
    for (const auto& f : files) command.add (f.getFullPathName());
    juce::ChildProcess child;
    if (! child.start (command, juce::ChildProcess::wantStdOut)) return false;
    struct Kill { juce::ChildProcess& c; ~Kill() { if (c.isRunning()) { c.kill(); c.waitForProcessToFinish (2000); } } } kill { child };
    juce::MemoryOutputStream line;
    bool any = false;
    for (char c; ! stop && child.readProcessOutput (&c, 1) == 1;)
    {
        if (c != '\n') { line.writeByte (c); continue; }
        const auto text = line.toUTF8();
        line.reset();
        if (! text.startsWith ("lied:")) continue;
        any = true;
        const auto kind = text.substring (5).upToFirstOccurrenceOf (":", false, false), rest = text.substring (6 + kind.length());
        if (kind == "part")
            set ([&] (State& x) { x.what = rest.upToFirstOccurrenceOf (":", false, false); x.part = rest.fromFirstOccurrenceOf (":", false, false).getFloatValue(); });
        else if (kind == "error") throw std::runtime_error (rest.toStdString());
        else { set ([&] (State& x) { x.uuid = rest; }); child.waitForProcessToFinish (5000); return true; }
    }
    if (stop) throw Cancelled();
    if (! any) return false;
    throw std::runtime_error ("Die Trennung ist abgebrochen. Vielleicht reicht der Arbeitsspeicher nicht. Schließe andere Programme und versuche es noch einmal.");
}

void Import::run (const juce::Array<File>& files)
{
    const Progress progress = [this] (const char* what, float part)
    {
        if (stop) throw Cancelled();
        set ([&] (State& x) { x.what = what; x.part = part; });
    };
    auto fail = [] (const String& t) { throw std::runtime_error (t.toStdString()); };
    if (files.isEmpty()) fail ("Keine Datei gewählt.");
    String error;
    Tracks tr;
    auto add = [] (Stereo& to, const Stereo& x)
    {
        for (const auto c : { &Stereo::l, &Stereo::r })
        {
            if ((to.*c).size() < (x.*c).size()) (to.*c).resize ((x.*c).size());
            for (size_t i = 0; i < (x.*c).size(); ++i) (to.*c)[i] += (x.*c)[i];
        }
    };
    std::unique_ptr<Nets> nets;
    auto needNets = [&] { if (! nets) { Nets::fetch (progress); nets = std::make_unique<Nets>(); } return std::ref (*nets); };
    Stereo open;                                    // synths that still have to be split
    const bool stems = files.size() > 1;
    if (! stems)
    {
        Stereo x;
        if (! readAudio (files[0], x, error)) fail (error);
        if (x.size() < size_t (kRate) * 8) fail (String::fromUTF8 ("Das Lied ist zu kurz, es braucht mindestens 8 Sekunden."));
        auto s = needNets().get().separate (x, progress);
        tr.bass = std::move (s.bass);
        tr.drums = std::move (s.drums);
        tr.voice = std::move (s.voice);
        open = std::move (s.rest);
    }
    else
    {
        int known = 0;
        for (int i = 0; i < files.size(); ++i)
        {
            progress ("read", float (i) / float (files.size()));
            const int role = roleOfFile (files[i].getFileNameWithoutExtension());
            if (role == -1) continue;
            Stereo x;
            if (! readAudio (files[i], x, error)) fail (error);
            ++known;
            add (role == -2 ? tr.drums : role == Bass ? tr.bass : role == Voice ? tr.voice : role == Pad ? tr.pad : role == Chords ? tr.chords : role == Lead ? tr.lead : open, x);
        }
        if (known == 0) fail (String::fromUTF8 ("Die Dateinamen sagen nicht, welche Spur welche ist. Gib ihnen Namen wie Bass, Drums, Vocals, Pad, Lead."));
    }
    size_t len = 0;
    for (auto* x : { &tr.bass, &tr.drums, &tr.voice, &tr.pad, &tr.chords, &tr.lead, &open }) len = std::max (len, x->size());
    if (len < size_t (kRate) * 4) fail (String::fromUTF8 ("Die Spuren sind zu kurz."));
    for (auto* x : { &tr.bass, &tr.drums, &tr.voice, &tr.pad, &tr.chords, &tr.lead }) { x->l.resize (len); x->r.resize (len); }
    if (open.size() > 0)
    {
        open.l.resize (len); open.r.resize (len);
        if (stems && ! Nets::ready() && (rms (tr.chords.l.data(), len) > 0 || rms (tr.pad.l.data(), len) > 0)) add (tr.chords, open);
        else
        {
            Grid g = findGrid (tr.drums, open);
            auto y = splitSynths (open, 60.0 / g.bpm, needNets(), progress);
            add (tr.pad, y.pad); add (tr.chords, y.chords); add (tr.lead, y.lead);
        }
    }
    for (auto* x : { &tr.pad, &tr.chords, &tr.lead }) add (tr.rest, *x);
    nets.reset();
    auto made = makeSnippets (tr, progress);
    if (made.snippets.empty()) fail (String::fromUTF8 ("In dem Lied war außer Schlagzeug nichts zu finden."));
    made.uuid = juce::Uuid().toDashedString().toLowerCase();
    made.name = (stems ? files[0].getParentDirectory().getFileName() : files[0].getFileNameWithoutExtension()).substring (0, 80);
    progress ("save", 0.5f);
    if (! save (made)) { remove (made.uuid); fail (String::fromUTF8 ("Die Snippets lassen sich nicht speichern.")); }
    set ([&] (State& x) { x.uuid = made.uuid; });
}
} // namespace song
