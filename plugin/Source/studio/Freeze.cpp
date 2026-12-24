// Spuren einfrieren: die Spur wird mit Instrument und Inserts in eine Datei gerechnet. Danach spielt nur noch
// die Datei; das Plugin wird entladen und kostet weder Rechenzeit noch Speicher. Fader, Pan, Sends und Ausgang bleiben.
#include "StudioProcessor.h"
#include <algorithm>
#include <cmath>

using namespace st;

namespace
{
constexpr int kBlock = 256;
constexpr double kPreRoll = 0.5;          // Sekunden Stille vorweg: Regler und Plugins kommen zur Ruhe
constexpr double kMaxTail = 12;           // so lange darf eine Spur nach dem letzten Clip ausklingen
constexpr double kSliceMs = 11;           // Rechenzeit je Timer-Schritt; die Oberfläche bleibt bedienbar
constexpr const char* kFailed = "Einfrieren: ";
}

// Eigener, stiller Rechner mit einer Kopie der Spur und allem, was sie steuert (MIDI-Quelle, Sidechain)
struct StudioProcessor::FreezeJob
{
    juce::String id;
    std::unique_ptr<StudioProcessor> p;
    std::string file;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    juce::AudioBuffer<float> buf { 2, kBlock };
    juce::int64 pre = 0, body = 0, tail = 0, pos = 0, written = 0, quiet = 0;
    double sr = 44100;
    bool started = false;
};

bool StudioProcessor::freezable (const Track& t) const
{
    if (! canFreezeHere() || isBus (t.inst) || ! t.frozen.empty() || t.clips.empty()) return false;
    // Wer anderen Spuren Noten liefert, muss weiterlaufen
    return std::none_of (proj.tracks.begin(), proj.tracks.end(), [&] (const Track& o) { return o.midiSrc == t.id; });
}

// Solange gerechnet wird und danach ist die Spur gesperrt, sonst passt die Datei nicht mehr zu ihr
bool StudioProcessor::frozenOrBusy (const juce::String& id) const
{
    const int i = trackIndex (id);
    if (i < 0) return false;
    return ! proj.tracks[(size_t) i].frozen.empty() || (freezing && feeds (proj, id.toStdString(), freezing->id.toStdString()));
}

bool StudioProcessor::freeze (const juce::String& id, bool on)
{
    auto* t = track (id);
    if (! t) return false;
    if (! on)
    {
        freezeQueue.erase (std::remove (freezeQueue.begin(), freezeQueue.end(), id), freezeQueue.end());
        if (freezing && freezing->id == id) { cancelFreeze(); return true; }
        if (t->frozen.empty()) return false;
        edit(); t->frozen.clear(); changed();
        return true;
    }
    if (! freezable (*t)) return false;
    if ((freezing && freezing->id == id) || std::find (freezeQueue.begin(), freezeQueue.end(), id) != freezeQueue.end()) return true;
    freezeQueue.push_back (id);
    return true;
}

void StudioProcessor::cancelFreeze()
{
    if (! freezing) return;
    const auto f = audioFile (freezing->file);
    freezing.reset();
    f.deleteFile();                       // selbst angelegt und noch von niemandem benutzt
    ++ver;
}

void StudioProcessor::startFreeze (const juce::String& id)
{
    const int at = trackIndex (id);
    if (at < 0 || ! freezable (proj.tracks[(size_t) at])) return;
    for (size_t i = 0; i < proj.tracks.size(); ++i)
        if (feeds (proj, proj.tracks[i].id, id.toStdString()))
        {
            captureTrack (i);
            if (i >= rts.size()) continue;
            if (auto* x = rts[i]->proc()) host.closeEditor (x);
            for (auto& f : rts[i]->fx) if (f->plug) host.closeEditor (f->plug.get());
        }

    auto job = std::make_shared<FreezeJob>();
    job->id = id; job->sr = eng.sampleRate();
    job->p = std::make_unique<StudioProcessor>();
    auto& q = *job->p;
    q.stopTimer();                        // läuft nur, wenn freezeStep() ihn anstößt
    q.setNonRealtime (true); q.host.offline = true;       // Sampler laden dann fehlende Stücke, statt Noten auszulassen
    Project copy = proj;
    copy.busA.fx.clear(); copy.busB.fx.clear(); copy.master.fx.clear();
    copy.loop = false; copy.metronome = false; copy.maps.clear();
    copy.tracks.erase (std::remove_if (copy.tracks.begin(), copy.tracks.end(), [&] (const Track& o) { return ! feeds (proj, o.id, id.toStdString()); }), copy.tracks.end());
    double end = 0;
    for (auto& o : copy.tracks)
    {
        o.solo = o.arm = o.monitor = false;
        const bool target = juce::String (o.id) == id;
        const bool plays = target || std::any_of (copy.tracks.begin(), copy.tracks.end(), [&] (const Track& x) { return x.midiSrc == o.id; });
        if (plays) for (auto& c : o.clips) if (! c.mute) end = std::max (end, c.start + c.len);
        if (! target) continue;
        o.mute = false; o.pan = 0; o.vol = (float) std::cbrt (0.5); o.sendA = o.sendB = 0; o.sends.clear(); o.out.clear();
        const std::string base = "t:" + o.id + ".";
        copy.autom.erase (std::remove_if (copy.autom.begin(), copy.autom.end(), [&] (const AutoLane& l)
                          { return l.target == base + "vol" || l.target == base + "pan" || l.target.rfind (base + "send", 0) == 0; }), copy.autom.end());
    }
    if (end <= 0) { lastError = juce::String (kFailed) + juce::String::fromUTF8 ("Die Spur hat keine hörbaren Clips"); return; }

    q.prepareToPlay (job->sr, kBlock);
    q.proj = std::move (copy);
    ++host.busy;                          // auch dieses Laden kann das laufende Audio stören
    q.sync();
    --host.busy;
    if (q.lastError.isNotEmpty()) { lastError = kFailed + q.lastError; return; }       // ein Plugin fehlt: lieber nichts als eine stille Datei
    job->file = newAudioName();
    job->writer = wavWriter (audioFile (job->file), job->sr, 2, true);
    if (! job->writer) { lastError = juce::String (kFailed) + "Datei kann nicht geschrieben werden"; return; }
    job->pre = (juce::int64) (kPreRoll * job->sr);
    job->body = (juce::int64) std::ceil (end * 60 / proj.bpm * job->sr);
    job->tail = (juce::int64) (kMaxTail * job->sr);
    freezing = std::move (job);
    ++ver;
}

// Aus dem Timer: ein Stück weiterrechnen
void StudioProcessor::freezeStep()
{
    if (! freezing)
    {
        if (freezeQueue.empty()) return;
        const auto id = freezeQueue.front(); freezeQueue.erase (freezeQueue.begin());
        startFreeze (id);
        return;
    }
    auto& j = *freezing; auto& q = *j.p;
    if (j.sr != eng.sampleRate() || trackIndex (j.id) < 0) { cancelFreeze(); return; }
    auto* r = q.rtFor (j.id);
    juce::MidiBuffer midi;
    const auto until = juce::Time::getMillisecondCounterHiRes() + kSliceMs;
    bool finished = false;
    do
    {
        if (! j.started && j.pos >= j.pre)
        {
            j.started = true; j.pos = 0;
            q.eng.seekTo.store (0); q.eng.playing.store (true);
        }
        q.playAutomation();
        q.processBlock (j.buf, midi);
        j.pos += kBlock;
        if (! j.started) continue;
        // direkt an der Spur abgenommen, vor dem Master: nichts wird begrenzt
        const float* ch[2] = { r->oL.data(), r->oR.data() };
        if (! j.writer->writeFromFloatArrays (ch, 2, kBlock)) { lastError = juce::String (kFailed) + "Die Festplatte ist voll oder nicht erreichbar"; cancelFreeze(); return; }
        j.written += kBlock;
        float pk = 0;
        for (int c = 0; c < 2; ++c) for (int i = 0; i < kBlock; ++i) pk = std::max (pk, std::abs (ch[c][i]));
        j.quiet = pk < 1e-5f ? j.quiet + kBlock : 0;
        finished = j.pos >= j.body && (j.quiet > (juce::int64) j.sr || j.pos >= j.body + j.tail);
    }
    while (! finished && juce::Time::getMillisecondCounterHiRes() < until);
    if (! finished) return;

    const auto id = j.id; const auto file = j.file; const double secs = (double) j.written / j.sr;
    j.writer.reset();
    freezing.reset();
    edit();
    if (auto* t = track (id)) { t->frozen = file; t->frozenLen = secs; t->arm = false; }
    changed();
}

juce::String StudioProcessor::freezeId() const { return freezing ? freezing->id : freezeQueue.empty() ? juce::String() : freezeQueue.front(); }

double StudioProcessor::freezeProgress() const
{
    if (! freezing || ! freezing->started) return 0;
    return juce::jlimit (0.0, 1.0, (double) freezing->pos / (double) std::max<juce::int64> (1, freezing->body));
}

// Befehle, die am Klang oder an den Clips einer gesperrten Spur etwas ändern würden
bool StudioProcessor::blockedByFreeze (const juce::String& name, const juce::var& a) const
{
    static const std::set<juce::String> names { "addClip", "clip", "delClip", "dupClip", "splitClip", "clipOps", "notes", "quantize", "keimWrite", "keimParts", "chords", "setInstrument",
                                                "preset", "gene", "setGenes", "addFx", "delFx", "moveFx", "fxBypass", "fxParam", "fxKey", "openFx", "openView", "openPlugin", "pluginParam",
                                                "importAudio", "chooseAudio", "audioUp" };
    const bool part = name == "track" && (! a["drum"].isVoid() || ! a["midiSrc"].isVoid() || ! a["input"].isVoid() || ! a["inStereo"].isVoid());
    if (! names.count (name) && ! part) return false;
    auto locked = [this] (const juce::var& id) { return id.toString().isNotEmpty() && frozenOrBusy (id.toString()); };
    if (auto* ops = a["ops"].getArray())
        for (auto& op : *ops) if (locked (op["track"]) || locked (op["toTrack"])) return true;
    const auto target = a["target"].toString();
    return locked (a["id"]) || locked (a["track"]) || locked (a["midiSrc"]) || (target.startsWith ("t:") && locked (target.substring (2)));
}
