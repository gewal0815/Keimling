#include <set>
#include "StudioProcessor.h"
#include "../Presets.h"
#include "../PluginProcessor.h"
#include "../Ai.h"
#include <keimling/Arranger.h>
#include <keimling/Listen.h>
#include <keimling/Phases.h>
#include <keimling/seed/Seed.h>
#include <algorithm>
#include <deque>
#include <cmath>

using namespace st;
using juce::var;

namespace
{
var obj() { return var (new juce::DynamicObject()); }
void set (var& o, const char* k, const var& v) { o.getDynamicObject()->setProperty (k, v); }
juce::String S (const var& v) { return v.toString(); }
double D (const var& v, double def = 0) { return v.isVoid() ? def : (double) v; }
float lerpParam (const FxParam& p, float v)
{
    v = juce::jlimit (0.0f, 1.0f, v);
    if (p.choices) return std::round (p.min + v * (p.max - p.min));
    if (p.log && p.min > 0) return p.min * std::pow (p.max / p.min, v);
    return p.min + v * (p.max - p.min);
}
const int kColours = 12;
} // namespace

static Clip cutClip (Clip& c, double beat, double bpm);

static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    for (int i = 0; i < numMacros; ++i)
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "macro" + juce::String (i + 1), 1 },
                                                            "Makro " + juce::String (i + 1), juce::NormalisableRange<float> (0, 1), 0.0f));
    return l;
}

StudioProcessor::StudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "STUDIO", makeLayout())
{
    for (int i = 0; i < numMacros; ++i) macroParams[(size_t) i] = params.getRawParameterValue ("macro" + juce::String (i + 1));
    onSubRemoved = [this] (juce::AudioProcessor* p) { host.closeEditor (p); };
    addDemoContent();
    sync();
    startTimerHz (60);
}

StudioProcessor::~StudioProcessor()
{
    stopTimer();
    host.closeAll();
    eng.publish (nullptr);         // danach läuft kein Audio mehr: der Host ruft processBlock nicht mehr auf
    trashList.clear();
}

bool StudioProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    auto o = l.getMainOutputChannelSet();
    return o == juce::AudioChannelSet::stereo() || o == juce::AudioChannelSet::mono();
}

void StudioProcessor::prepareToPlay (double sr, int block)
{
    const juce::ScopedLock l (prepareLock);
    if (sr != lastSr && ! recorders.empty()) { eng.recording.store (false); eng.playing.store (false); }      // Aufnahme behält ihre Samplerate: hier endet sie
    lastSr = sr; lastBlock = block; prepared = true;
    uiMidi.reset (sr);
    // In einer DAW verteilt die DAW selbst auf die Kerne; eigene Threads nur in der App
    if (wrapperType == wrapperType_Standalone) eng.setThreads (Engine::defaultThreads());
    eng.prepare (sr, block);
    pool.setRate (sr);
    for (auto& r : rts) r->prepare (sr, eng.blockSize());
    perf.load.store (0);
    for (auto* c : { &eng.busA, &eng.busB, &eng.master }) for (auto& f : c->fx) f->prepare (sr, eng.blockSize());
}

void StudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const auto t0 = juce::Time::getHighResolutionTicks();
    for (int i = 0; i < numMacros; ++i)
    {
        const float v = macroParams[(size_t) i]->load();
        if (v != macroLast[(size_t) i]) { macroLast[(size_t) i] = v; eng.push ({ Engine::Macro, i, 0, 0, v }); }
    }
    uiMidi.removeNextBlockOfMessages (midi, buffer.getNumSamples());
    eng.offline.store (isNonRealtime(), std::memory_order_relaxed);
    eng.process (buffer, midi, getPlayHead());
    midi.clear();

    const double budget = buffer.getNumSamples() / std::max (1.0, getSampleRate());
    const auto used = (float) (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) / std::max (1e-6, budget));
    perf.load.store (perf.load.load() + (used - perf.load.load()) * 0.05f);
}

int StudioProcessor::pluginLatency() const
{
    auto chain = [] (const ChannelRT& c) { int n = 0; for (auto& f : c.fx) if (f->plug && ! f->bypass.load()) n += f->plug->getLatencySamples(); return n; };
    int most = 0;
    for (size_t i = 0; i < rts.size(); ++i)
    {
        int n = rts[i]->proc() ? rts[i]->proc()->getLatencySamples() : 0;
        for (int k = (int) i; k >= 0 && eng.graph() && k < (int) eng.graph()->nodes.size(); k = eng.graph()->nodes[(size_t) k].out) n += chain (*eng.graph()->nodes[(size_t) k].t);     // samt Gruppen
        most = std::max (most, n);
    }
    return most + chain (eng.master);
}

void StudioProcessor::emptyTrash()
{
    trashList.erase (std::remove_if (trashList.begin(), trashList.end(), [this] (const Trash& t) { return eng.released (t.old.stamp); }), trashList.end());
}

// ======================================================================
// Modell -> Laufzeit
// ======================================================================
namespace
{
std::unique_ptr<FxRT> makeFxRT (const FxSlot& s, PluginHost& host, juce::AudioPlayHead* head, double sr, int block, juce::String& err)
{
    auto r = std::make_unique<FxRT>();
    r->kind = s.kind;
    if (s.kind == "plugin")
    {
        r->pluginXml = s.pluginXml;
        r->plug = host.create (s.pluginXml, sr, block, err);
        if (r->plug) host.restoreState (*r->plug, s.pluginState.str());
        if (r->plug) r->plug->setPlayHead (head);       // Tempo und Position für Delays, LFOs, Sequenzer
    }
    else r->fx = createFx (s.kind);
    r->prepare (sr, block);
    return r;
}

bool sameFx (const FxRT& r, const FxSlot& s) { return r.kind == s.kind && r.pluginXml == (s.kind == "plugin" ? s.pluginXml : std::string()); }

// Plan für eine Insert-Kette: vorhandene Effekte weiterverwenden, fehlende neu anlegen (ohne Sperre)
struct FxPlan { std::vector<int> reuse; std::vector<std::unique_ptr<FxRT>> fresh; };
FxPlan planFx (const ChannelRT& c, const std::vector<FxSlot>& want, PluginHost& host, juce::AudioPlayHead* head, double sr, int block, juce::String& err)
{
    FxPlan p;
    std::vector<bool> used (c.fx.size(), false);
    for (auto& s : want)
    {
        int found = -1;
        for (size_t j = 0; j < c.fx.size(); ++j)
            if (! used[j] && sameFx (*c.fx[j], s)) { found = (int) j; used[j] = true; break; }
        p.reuse.push_back (found);
        p.fresh.push_back (found < 0 ? makeFxRT (s, host, head, sr, block, err) : nullptr);
    }
    return p;
}
// neue Kette zusammensetzen, Reste in den Abfall
void applyFx (ChannelRT& c, FxPlan& p, std::vector<std::unique_ptr<FxRT>>& trash)
{
    std::vector<std::unique_ptr<FxRT>> next;
    for (size_t i = 0; i < p.reuse.size(); ++i)
        next.push_back (p.reuse[i] >= 0 ? std::move (c.fx[(size_t) p.reuse[i]]) : std::move (p.fresh[i]));
    for (auto& f : c.fx) if (f) trash.push_back (std::move (f));
    c.fx = std::move (next);
}
void setFxValues (ChannelRT& c, const std::vector<FxSlot>& want)
{
    for (size_t i = 0; i < want.size() && i < c.fx.size(); ++i)
    {
        c.fx[i]->bypass.store (want[i].bypass);
        if (auto* f = c.fx[i]->fx.get())
            for (size_t k = 0; k < want[i].params.size() && k < (size_t) maxFxParams; ++k) f->p[k].store (want[i].params[k]);
    }
}
size_t clipSig (const Track& t)
{
    size_t h = t.clips.size();
    auto mix = [&h] (double x) { h ^= std::hash<double>{} (x) + 0x9e3779b9 + (h << 6) + (h >> 2); };
    for (auto& c : t.clips)
    {
        mix (c.start); mix (c.len); mix (c.mute ? 1 : 0);
        for (auto& n : c.notes) { mix (n.t); mix (n.len); mix (n.pitch); mix (n.vel); mix (n.ch); }
        for (auto& x : c.ctl) { mix (x.t); mix (x.num); mix (x.val); }
        if (c.isAudio()) { h ^= std::hash<std::string>{} (c.file) + (h << 6); for (double x : { c.offset, c.fadeIn, c.fadeOut, (double) c.gain }) mix (x); }
    }
    return h;
}
} // namespace

void StudioProcessor::sync()
{
    const juce::ScopedLock guard (prepareLock);
    const double sr = eng.sampleRate();
    const int block = eng.blockSize();
    juce::String err;

    // 1) Laufzeitobjekte zuordnen oder neu anlegen
    std::map<std::string, std::unique_ptr<TrackRT>> old;
    for (auto& r : rts) old[r->id] = std::move (r);
    rts.clear();
    std::vector<std::unique_ptr<TrackRT>> next;
    std::vector<std::string> fresh;                  // Keimling-Spuren, die gerade dazugekommen sind
    std::vector<FxPlan> plans;
    // Eingefrorene Spuren spielen ihre Datei; Fader, Sends und Ausgang kommen weiter aus dem Projekt
    std::deque<Track> frozen;
    std::vector<const Track*> played;
    for (auto& t : proj.tracks)
        if (t.frozen.empty()) played.push_back (&t);
        else { frozen.push_back (t.played (proj.bpm)); played.push_back (&frozen.back()); }
    for (auto* pt : played)
    {
        const Track& t = *pt;
        std::unique_ptr<TrackRT> r;
        auto it = old.find (t.id);
        const std::string px = t.inst == Inst::Plugin ? t.pluginXml : std::string();
        if (it != old.end() && it->second->inst == t.inst && it->second->pluginXml == px)
        { r = std::move (it->second); old.erase (it); }
        else
        {
            r = std::make_unique<TrackRT>();
            r->id = t.id; r->inst = t.inst; r->pluginXml = px;
            if (t.inst == Inst::Plugin && ! px.empty())
            {
                r->plug = host.create (px, sr, block, err);
                if (r->plug) host.restoreState (*r->plug, t.pluginState.str());
                if (r->plug) r->plug->setPlayHead (&eng.playHead);
                else if (err.isEmpty()) err = "Plugin konnte nicht geladen werden: " + juce::String (t.pluginName);
            }
            if (t.inst == Inst::Keimling)
            {
                auto k = std::make_unique<KeimlingProcessor>();
                k->setPlayHead (&eng.playHead);
                k->setPlayConfigDetails (0, 2, sr, block);
                k->setNonRealtime (host.offline);
                if (! t.keimState.empty())
                {
                    juce::MemoryBlock mb;
                    if (mb.fromBase64Encoding (t.keimState.str())) k->setStateInformation (mb.getData(), (int) mb.getSize());
                }
                else
                {
                    auto nm = obj(); set (nm, "k", "name"); set (nm, "v", juce::String (t.name)); k->command ("h.set", nm);     // im Fenster steht, zu welcher Spur er gehört
                    fresh.push_back (t.id);                          // hört sich gleich in das Stück ein
                }
                k->setTrackMode (true);                              // es klingt nur, was in den Clips der Spur steht
                k->onChordsEdited = [this, id = juce::String (t.id)] { chordsEdited (id); };
                k->onSendToTrack = [this, id = juce::String (t.id)] { editTag = {}; chordsEdited (id, true); };
                k->onAround = [this, id = juce::String (t.id)] { return aroundKeimling (id); };
                k->onTaken = [this, id = juce::String (t.id)]
                {
                    int bits = 0;
                    for (auto& o : proj.tracks) if (juce::String (o.id) != id) if (auto* other = keimling (juce::String (o.id))) bits |= other->lanesInUse();
                    return bits;
                };
                k->onJoin = [this, id = juce::String (t.id)] { auto* me = keimling (id); return me && joinKeimling (id, *me, false); };
                k->onFitClip = [this, id = juce::String (t.id)] { fitKeimClip (id); };
                k->onLocate = [this, id = juce::String (t.id)] (double beat) { locateKeimling (id, beat); };
                k->onTransport = [this] { eng.playing.store (! eng.playing.load()); };
                r->sub = std::move (k);
            }
            r->prepare (sr, block);
        }
        plans.push_back (planFx (*r, t.fx, host, &eng.playHead, sr, block, err));
        next.push_back (std::move (r));
    }
    FxPlan pa = planFx (eng.busA, proj.busA.fx, host, &eng.playHead, sr, block, err);
    FxPlan pb = planFx (eng.busB, proj.busB.fx, host, &eng.playHead, sr, block, err);
    FxPlan pm = planFx (eng.master, proj.master.fx, host, &eng.playHead, sr, block, err);

    for (size_t i = 0; i < next.size(); ++i)
        if (auto* k = dynamic_cast<KeimlingProcessor*> (next[i]->sub.get()))
        {
            if (std::find (fresh.begin(), fresh.end(), next[i]->id) != fresh.end())
                joinKeimling (juce::String (next[i]->id), *k, true, &next);
            fillKeimling (proj.tracks[i], *k);
            if (proj.tracks[i].keimState.empty()) captureKeimling (proj.tracks[i], *k);
        }

    std::vector<std::shared_ptr<const EventList>> events;
    std::vector<bool> evChanged;
    for (auto* pt : played)
    {
        const Track& t = *pt;
        const size_t sg = clipSig (t) ^ (t.inst == Inst::Audio ? std::hash<double>{} (proj.bpm) : 0);
        const bool ch = clipSigs[t.id] != sg;
        clipSigs[t.id] = sg;
        evChanged.push_back (ch);
        events.push_back (ch ? buildEvents (t) : nullptr);
    }

    // 2) neuen Graph bauen und in einem Schritt einsetzen; der Audio-Thread läuft ungestört weiter
    Trash trash;
    auto g = std::make_unique<Graph>();
    auto inserts = [this] (ChannelRT& c, const std::vector<FxSlot>& slots)
    {
        std::vector<Graph::Insert> v;
        for (size_t k = 0; k < c.fx.size(); ++k) v.push_back ({ c.fx[k].get(), k < slots.size() && ! slots[k].key.empty() ? trackIndex (juce::String (slots[k].key)) : -1 });
        return v;
    };
    for (size_t i = 0; i < next.size(); ++i)
    {
        auto& r = *next[i]; const Track& t = *played[i];
        applyFx (r, plans[i], trash.fx);
        if (evChanged[i] || ! r.events) r.events = events[i] ? events[i] : buildEvents (t);
        if (evChanged[i] || (r.inst == Inst::Audio && ! r.audio)) r.audio = pool.plan (t, proj.bpm);
        if (r.inst == Inst::Synth) r.setPatch (t.genes);
        setFxValues (r, t.fx);
        Graph::Node nd;
        nd.t = &r; nd.fx = inserts (r, t.fx); nd.events = r.events; nd.audio = r.audio;
        nd.src = t.midiSrc.empty() || t.midiSrc == t.id ? -1 : trackIndex (juce::String (t.midiSrc));
        nd.out = proj.tracks[i].out.empty() ? -1 : trackIndex (juce::String (proj.tracks[i].out));
        std::vector<std::shared_ptr<SendRT>> sends;
        for (auto& x : proj.tracks[i].sends)
        {
            std::shared_ptr<SendRT> q;
            for (auto& o : r.sends) if (o->to == x.to) q = o;
            if (! q) { q = std::make_shared<SendRT>(); q->to = x.to; }
            q->level.store (x.level);
            sends.push_back (q);
            nd.sends.push_back ({ q, trackIndex (juce::String (x.to)) });
        }
        r.sends = std::move (sends);
        g->nodes.push_back (std::move (nd));
    }
    applyFx (eng.busA, pa, trash.fx); applyFx (eng.busB, pb, trash.fx); applyFx (eng.master, pm, trash.fx);
    setFxValues (eng.busA, proj.busA.fx); setFxValues (eng.busB, proj.busB.fx); setFxValues (eng.master, proj.master.fx);
    g->fxA = inserts (eng.busA, proj.busA.fx); g->fxB = inserts (eng.busB, proj.busB.fx); g->fxM = inserts (eng.master, proj.master.fx);
    g->finish();
    rts = std::move (next);

    // 3) entfernte Plugins: Fenster schließen; freigegeben wird, sobald der Audio-Thread fertig ist
    for (auto& f : trash.fx) if (f->plug) host.closeEditor (f->plug.get());
    for (auto& o : old)
    {
        if (! o.second) continue;
        if (o.second->plug) host.closeEditor (o.second->plug.get());
        if (o.second->sub && onSubRemoved) onSubRemoved (o.second->sub.get());
        trash.tracks.push_back (std::move (o.second));
    }
    if (eng.graph() == nullptr || ! eng.graph()->same (*g))
    {
        trash.old = eng.publish (std::move (g));
        trashList.push_back (std::move (trash));
    }
    emptyTrash();
    std::vector<std::shared_ptr<const AudioPlan>> plansNow;
    for (auto& r : rts) plansNow.push_back (r->audio);
    pool.setPlans (std::move (plansNow));

    // 4) Werte (atomar)
    for (size_t i = 0; i < rts.size(); ++i)
    {
        auto& t = proj.tracks[i]; auto& r = *rts[i];
        r.vol.store (t.vol); r.pan.store (t.pan); r.sendA.store (t.sendA); r.sendB.store (t.sendB);
        r.mute.store (t.mute); r.solo.store (t.solo); r.midiCh.store (t.midiCh); r.arm.store (t.arm);
        r.input.store (t.input); r.inStereo.store (t.inStereo); r.monitor.store (t.monitor && t.frozen.empty());
        for (int k = 0; k < Drums::NumParams; ++k) r.drums.p[(size_t) k].store (t.drum[(size_t) k]);
    }
    eng.busA.vol.store (proj.busA.vol); eng.busB.vol.store (proj.busB.vol); eng.master.vol.store (proj.master.vol);
    if (! eng.hostDriving.load()) eng.bpm.store (proj.bpm);
    eng.loopStart.store (proj.loopStart); eng.loopEnd.store (proj.loopEnd); eng.loopOn.store (proj.loop);
    eng.metronome.store (proj.metronome);
    proj.sel = juce::jlimit (0, std::max (0, (int) proj.tracks.size() - 1), proj.sel);
    eng.sel.store (proj.tracks.empty() ? -1 : proj.sel);
    rebuildCcMap();
    if (err.isNotEmpty()) lastError = err;
}

// ======================================================================
// Keimling und seine Clips
// ======================================================================
KeimlingProcessor* StudioProcessor::keimling (const juce::String& id)
{
    auto* r = rtFor (id);
    return r ? dynamic_cast<KeimlingProcessor*> (r->sub.get()) : nullptr;
}

// Keimling-Clips, die noch nicht (oder nach dem Verlängern nicht ganz) gefüllt sind, aus dem Instrument füllen
void StudioProcessor::fillKeimling (Track& t, KeimlingProcessor& k)
{
    // Nach dem Laden: damit der Clip mitwächst, wenn später eine Phase dazukommt
    keimLen.try_emplace (juce::String (t.id), k.naturalBeats());
    for (auto& c : t.clips)
    {
        if (! c.gen) continue;
        if (c.len <= 0) c.len = juce::jlimit (4.0, maxKeimBeats, k.naturalBeats());
        if (c.genLen >= c.len - 1e-6) continue;
        for (auto& n : k.trackNotes (c.genPos + c.len))
        {
            const double at = n.start - c.genPos;
            if (at < c.genLen - 1e-6 || at < 0 || at >= c.len - 1e-6 || c.isHand (at)) continue;
            c.notes.push_back ({ at, std::max (0.01, n.length), n.pitch, (float) n.velocity / 127.0f, n.part + 1 });
        }
        c.genLen = c.len;
        keimLen[juce::String (t.id)] = k.naturalBeats();
    }
}

// In einer Keimling-Ansicht wurden Akkorde geändert: die Noten dieser Spur (und nur dieser) neu schreiben
static size_t noteSum (const KeimlingProcessor& k)
{
    size_t h = 17;
    auto mix = [&h] (double v) { h = h * 1000003u ^ std::hash<double>{} (v); };
    mix (k.naturalBeats());
    for (auto& n : k.trackNotes (k.naturalBeats())) { mix (n.part * 128 + n.pitch); mix (n.start); mix (n.length); mix (n.velocity); }
    return h;
}

// Den Stand des Keimlings zu den Noten der Spur merken: Undo stellt beides zusammen wieder her
void StudioProcessor::captureKeimling (Track& t, KeimlingProcessor& k)
{
    juce::MemoryBlock mb; k.getStateInformation (mb);
    t.keimState = mb.toBase64Encoding().toStdString();
    const juce::String id (t.id);
    keimNotes[id] = noteSum (k);
    keimSeen[id] = { k.stateVersion(), k.harmonyVersion(), 0 };
}

// Klangänderungen im Keimling-Fenster nachführen, damit ein späteres Undo der Akkorde den Klang nicht mit zurückdreht
void StudioProcessor::watchKeimlinge()
{
    const auto now = juce::Time::getMillisecondCounter();
    for (auto& t : proj.tracks)
    {
        if (t.inst != Inst::Keimling) continue;
        auto* k = keimling (juce::String (t.id)); if (! k) continue;
        auto& s = keimSeen[juce::String (t.id)];
        if (k->stateVersion() == s.sound && k->harmonyVersion() == s.harmony) { s.since = 0; continue; }
        if (s.since == 0) { s.since = std::max (1u, now); continue; }
        if (now - s.since < 1000) continue;
        if (noteSum (*k) == keimNotes[juce::String (t.id)]) captureKeimling (t, *k);     // andere Noten meldet chordsEdited
        else s.since = now;
    }
}

// Nach einer Bearbeitung in der Spur: Takte, die nicht mehr dem Keimling entsprechen, gehören jetzt dem Benutzer.
// Wer die alten Noten wiederherstellt, gibt den Takt an den Keimling zurück.
void StudioProcessor::markHand (Track& t, Clip& c)
{
    auto* k = keimling (juce::String (t.id));
    if (! c.gen || ! k) return;
    struct N { double t, len; int pitch, ch; float vel; };
    std::map<int, std::vector<N>> want, have;
    auto cut = [&c] (double at, double len) { return std::min (len, c.len - at); };
    for (auto& n : k->trackNotes (c.genPos + c.len))
        if (const double at = n.start - c.genPos; at > -1e-6 && at < c.len - 1e-6) want[c.barOf (at)].push_back ({ at, cut (at, std::max (0.01, n.length)), n.pitch, n.part + 1, (float) n.velocity / 127.0f });
    for (auto& n : c.notes)
        if (n.t > -1e-6 && n.t < c.len - 1e-6) have[c.barOf (n.t)].push_back ({ n.t, cut (n.t, n.len), n.pitch, n.ch, n.vel });
    auto same = [] (std::vector<N>& a, std::vector<N>& b)
    {
        if (a.size() != b.size()) return false;
        std::vector<bool> used (b.size());
        for (auto& x : a)
        {
            size_t i = 0;
            for (; i < b.size(); ++i)
                if (! used[i] && x.pitch == b[i].pitch && x.ch == b[i].ch && std::abs (x.t - b[i].t) < 1e-3 && std::abs (x.len - b[i].len) < 1e-3 && std::abs (x.vel - b[i].vel) < 0.005f) break;
            if (i == b.size()) return false;
            used[i] = true;
        }
        return true;
    };
    const int first = c.barOf (0), last = c.barOf (std::max (0.0, c.len - 1e-3));
    c.hand.erase (std::remove_if (c.hand.begin(), c.hand.end(), [&] (int b) { return b >= first && b <= last; }), c.hand.end());
    for (int b = first; b <= last; ++b) if (! same (want[b], have[b])) c.hand.push_back (b);
}

// Noten der Spur im Keimling-Fenster zeigen, auch von Hand bearbeitete. Jede Stelle seines Ablaufs kommt aus dem ersten Clip, der sie enthält.
void StudioProcessor::showInKeimlinge()
{
    if (keimShownVer == ver.load()) return;
    keimShownVer = ver.load();
    for (auto& t : proj.tracks)
    {
        if (t.inst != Inst::Keimling) continue;
        const juce::String id (t.id);
        auto* k = keimling (id); if (! k) continue;
        std::vector<const Clip*> cs;
        for (auto& c : t.clips) if (c.gen && ! c.mute) cs.push_back (&c);
        std::stable_sort (cs.begin(), cs.end(), [] (auto* a, auto* b) { return a->start < b->start; });
        std::vector<KeimlingProcessor::TrackNote> notes; std::vector<int> hand; std::vector<const Clip*> done;
        double beats = 0; size_t h = 17;
        auto mix = [&h] (double v) { h = h * 1000003u ^ std::hash<double>{} (v); };
        for (auto* c : cs)
        {
            auto covered = [&] (double at) { return std::any_of (done.begin(), done.end(), [at] (auto* d) { return at >= d->genPos - 1e-6 && at < d->genPos + d->len - 1e-6; }); };
            for (auto& n : c->notes)
            {
                const double at = c->genPos + n.t;
                if (n.t < -1e-6 || n.t >= c->len - 1e-6 || covered (at)) continue;
                notes.push_back ({ n.ch >= 1 && keimling::laneOf (keimling::Part (n.ch - 1)) >= 0 ? n.ch - 1 : -1, n.pitch, at, n.len, juce::roundToInt (n.vel * 127) });
                mix (n.pitch * 16 + n.ch); mix (at); mix (n.len); mix (n.vel);
            }
            for (int b : c->hand) if (! covered (b * 4.0) && std::find (hand.begin(), hand.end(), b) == hand.end()) { hand.push_back (b); mix (b); }
            beats = std::max (beats, c->genPos + c->len);
            done.push_back (c);
        }
        const double start = cs.empty() ? 0 : cs[0]->start - cs[0]->genPos;
        mix (beats); mix (start);
        auto& s = keimShown[id];
        if (s.first == k && s.second == h) continue;
        s = { k, h };
        std::sort (notes.begin(), notes.end(), [] (auto& a, auto& b) { return a.start < b.start; });
        k->showTrackNotes (std::move (notes), beats, std::move (hand), start);
    }
}

void StudioProcessor::chordsEdited (const juce::String& id, bool everything)
{
    auto* t = track (id); auto* k = keimling (id);
    if (! t || ! k || exporting) return;
    if (auto it = keimNotes.find (id); ! everything && it != keimNotes.end() && it->second == noteSum (*k)) return;      // steht schon so in der Spur
    const auto now = juce::Time::getMillisecondCounter();
    if (editTag != id || now - editTime > 1000) edit();              // eine Reglerbewegung = ein Undo-Schritt
    editTag = id; editTime = now;
    const double len = juce::jlimit (4.0, maxKeimBeats, k->naturalBeats()), before = keimLen.count (id) ? keimLen[id] : len;
    int gens = 0; for (auto& c : t->clips) gens += c.gen;
    if (gens == 0)
    {
        double at = 0;
        for (auto& c : t->clips) at = std::max (at, c.start + c.len);
        Clip c; c.id = newId().toStdString(); c.name = t->name; c.gen = true; c.len = 0; c.start = at;
        t->clips.push_back (std::move (c));
    }
    for (auto& c : t->clips)
    {
        if (! c.gen) continue;
        // Ein unveränderter Clip über einen ganzen Durchgang wächst und schrumpft mit
        if (gens == 1 && c.genPos == 0 && std::abs (c.len - before) < 1e-6) c.len = len;
        if (everything) c.hand.clear();
        c.notes.erase (std::remove_if (c.notes.begin(), c.notes.end(), [&c] (const Note& n) { return ! c.isHand (n.t); }), c.notes.end());
        c.genLen = 0;
    }
    keimLen[id] = len;
    captureKeimling (*t, *k);
    t->keimRev = ++keimRevs;
    changed();
}

// Der letzte Keimling-Clip der Spur wird so lang, dass jede Phase vorkommt.
void StudioProcessor::fitKeimClip (const juce::String& id)
{
    auto* t = track (id); auto* k = keimling (id);
    if (! t || ! k) return;
    Clip* last = nullptr;
    for (auto& c : t->clips) if (c.gen && (! last || c.genPos + c.len > last->genPos + last->len)) last = &c;
    const double len = juce::jlimit (4.0, maxKeimBeats, k->naturalBeats());
    if (! last || last->genPos + last->len >= len - 1e-6) return;
    edit();
    const double was = last->start + last->len;
    last->len = len - last->genPos;
    if (proj.loop && proj.loopEnd <= was + 1e-6) proj.loopEnd = last->start + last->len;       // sonst bliebe die Wiedergabe vor den neuen Phasen
    fillKeimling (*t, *k);
    keimLen[id] = len;
    t->keimRev = ++keimRevs;
    changed();
}

// Stelle im Ablauf des Keimlings -> Stelle im Song
void StudioProcessor::locateKeimling (const juce::String& id, double beat)
{
    auto* t = track (id);
    if (! t) return;
    const Clip* at = nullptr;
    for (auto& c : t->clips) if (c.gen && ! c.mute && beat >= c.genPos - 1e-6 && beat < c.genPos + c.len - 1e-6 && (! at || c.start < at->start)) at = &c;
    if (at) eng.seekTo.store (std::max (0.0, at->start + beat - at->genPos));
}

// Was die anderen Spuren spielen, als Text für die KI: acht Takte, und zwar die mit den meisten Noten. Ohne Spurnamen.
juce::String StudioProcessor::aroundKeimling (const juce::String& id)
{
    auto* t = track (id); auto* k = keimling (id);
    if (! t || ! k) return {};
    double from = 0, end = 0;
    for (auto& c : t->clips) if (c.gen) { from = std::max (0.0, c.start - c.genPos); break; }
    struct Part { juce::String name; std::vector<ai::TextNote> notes; };
    std::vector<Part> parts;
    static const char* const lanes[] = { "bass", "chords", "arpeggio", "counter voice", "melody", "second arpeggio" };
    for (auto& o : proj.tracks)
    {
        if (juce::String (o.id) == id || o.mute || o.inst == Inst::Audio || isBus (o.inst)) continue;
        std::map<int, std::vector<ai::TextNote>> by;
        for (auto& c : o.clips)
            if (! c.mute && ! c.isAudio())
                for (auto& n : c.notes)
                    if (n.t >= 0 && n.t < c.len)
                    {
                        const int lane = o.inst == Inst::Keimling && n.ch >= 1 ? keimling::laneOf (keimling::Part (n.ch - 1)) : -1;
                        if (lane == 6) continue;
                        by[lane].push_back ({ n.pitch, c.start + n.t - from, n.len });
                        end = std::max (end, c.start + n.t - from);
                    }
        for (auto& [lane, notes] : by) parts.push_back ({ o.inst == Inst::Drums ? juce::String ("drums (MIDI notes)") : lane >= 0 ? juce::String (lanes[lane]) : juce::String ("instrument"), std::move (notes) });
    }
    const double step = std::max (1, k->harmonySeed().loopBars) * 4.0;      // sonst passten die Akkorde nicht zu den Takten
    double best = 0; size_t most = 0;
    for (double w = 0; w <= end; w += step)
    {
        size_t n = 0;
        for (auto& p : parts) for (auto& x : p.notes) n += x.at >= w && x.at < w + 32;
        if (n > most) { most = n; best = w; }
    }
    juce::String text;
    for (size_t i = 0; i < parts.size() && i < 10; ++i)
    {
        auto& p = parts[i];
        for (auto& x : p.notes) x.at -= best;
        const auto line = ai::notesText (std::move (p.notes), 8, false, p.name.startsWith ("drums") ? 8 : 12);
        if (line.isNotEmpty()) text << (text.isEmpty() ? "" : "\n") << p.name << ": " << line;
    }
    return text;
}

// Ein Keimling übernimmt Tonart, Akkorde und Phasen des Stücks. Eine neue Spur spielt dazu, was noch fehlt.
bool StudioProcessor::joinKeimling (const juce::String& id, KeimlingProcessor& me, bool fresh, const std::vector<std::unique_ptr<TrackRT>>* list)
{
    KeimlingProcessor* first = nullptr;
    int taken = 0;
    auto live = [&] (const std::string& tid) -> KeimlingProcessor*
    {
        for (auto& r : list ? *list : rts) if (r && r->id == tid) return dynamic_cast<KeimlingProcessor*> (r->sub.get());
        return nullptr;
    };
    const Clip* where = nullptr;
    std::vector<keimling::HeardNote> heard;
    for (auto& t : proj.tracks)
    {
        if (juce::String (t.id) == id) continue;
        if (t.inst == Inst::Keimling)
        {
            auto* k = live (t.id);
            if (! k) continue;
            taken |= k->lanesInUse();
            if (first) continue;
            first = k;
            for (auto& c : t.clips) if (c.gen && (! where || c.start < where->start)) where = &c;
        }
        else if (t.inst != Inst::Drums && t.inst != Inst::Audio && ! isBus (t.inst))
            for (auto& c : t.clips)
                if (! c.mute && ! c.isAudio())
                    for (auto& n : c.notes) if (n.t >= 0 && n.t < c.len) heard.push_back ({ n.pitch, c.start + n.t, n.len });
    }
    if (first) me.joinSong (first->harmonySeed(), fresh, taken);
    else
    {
        auto s = me.harmonySeed();
        if (! keimling::hearHarmony (heard, s)) return false;               // nichts da, woran er sich anlehnen könnte
        for (auto& n : heard) if (n.pitch < 48) { taken |= 1; break; }      // einen Bass gibt es schon
        me.joinSong (s, fresh, fresh ? taken | 8 | 16 | 32 : 0);
    }
    if (auto* t = track (id); fresh && t && where && t->clips.size() == 1 && t->clips[0].notes.empty()) t->clips[0].start = std::max (0.0, where->start - where->genPos);
    return true;
}

void StudioProcessor::rebuildCcMap()
{
    targetTable.clear();
    for (auto& c : eng.ccMap) c.store (-1);
    for (auto& m : proj.maps)
    {
        if (m.ch < 1 || m.ch > 16 || m.cc < 0 || m.cc > 127) continue;
        targetTable.push_back (m.target);
        eng.ccMap[(size_t) ((m.ch - 1) * 128 + m.cc)].store ((int16_t) (targetTable.size() - 1));
    }
}

// ======================================================================
// Zustand, Undo
// ======================================================================
void StudioProcessor::captureTrack (size_t i)
{
    if (i < rts.size() && i < proj.tracks.size())
    {
        if (rts[i]->plug) proj.tracks[i].pluginState = PluginHost::stateOf (*rts[i]->plug).toStdString();
        if (rts[i]->sub)
        {
            juce::MemoryBlock mb; rts[i]->sub->getStateInformation (mb);
            proj.tracks[i].keimState = mb.toBase64Encoding().toStdString();
        }
        for (size_t k = 0; k < rts[i]->fx.size() && k < proj.tracks[i].fx.size(); ++k)
            if (rts[i]->fx[k]->plug) proj.tracks[i].fx[k].pluginState = PluginHost::stateOf (*rts[i]->fx[k]->plug).toStdString();
    }
}

void StudioProcessor::captureStates()
{
    for (size_t i = 0; i < proj.tracks.size(); ++i) captureTrack (i);
    auto bus = [] (ChannelRT& c, st::Bus& b)
    {
        for (size_t k = 0; k < c.fx.size() && k < b.fx.size(); ++k)
            if (c.fx[k]->plug) b.fx[k].pluginState = PluginHost::stateOf (*c.fx[k]->plug).toStdString();
    };
    bus (eng.busA, proj.busA); bus (eng.busB, proj.busB); bus (eng.master, proj.master);
}

juce::var StudioProcessor::projectVar() { return toVar (proj); }

bool StudioProcessor::applyProjectVar (const juce::var& v)
{
    Project p;
    if (! fromVar (v, p)) return false;
    std::set<std::string> had;
    for (auto& r : rts) had.insert (r->id);
    for (auto& t : p.tracks) if (! t.frozen.empty() && (! canFreezeHere() || ! audioFile (t.frozen).existsAsFile())) t.frozen.clear();      // Datei fehlt oder das Tempo kommt von der DAW: die Spur spielt wieder selbst
    freezeQueue.clear(); cancelFreeze();
    proj = std::move (p); proj.load = ++loads;
    autoApplied.clear(); autoTouch.clear();
    changed();
    // Weiterverwendete Instrumente und Effekte behalten sonst ihren jetzigen Klang statt des gespeicherten
    for (size_t i = 0; i < rts.size() && i < proj.tracks.size(); ++i)
    {
        if (! had.count (proj.tracks[i].id)) continue;
        auto& t = proj.tracks[i]; auto& r = *rts[i];
        if (r.plug) host.restoreState (*r.plug, t.pluginState.str());
        if (r.sub && ! t.keimState.empty())
        {
            juce::MemoryBlock mb;
            if (mb.fromBase64Encoding (t.keimState.str())) r.sub->setStateInformation (mb.getData(), (int) mb.getSize());
        }
        for (size_t k = 0; k < r.fx.size() && k < t.fx.size(); ++k)
            if (r.fx[k]->plug) host.restoreState (*r.fx[k]->plug, t.fx[k].pluginState.str());
    }
    return true;
}

void StudioProcessor::pushUndo()
{
    editTag = {};
    undoStack.push_back (proj);
    if (undoStack.size() > 100) undoStack.erase (undoStack.begin());
    redoStack.clear();
}

void StudioProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (juce::MessageManager::getInstance()->isThisTheMessageThread()) captureStates();
    juce::MemoryOutputStream out (dest, false);
    out.writeString (juce::JSON::toString (toVar (proj), true));
}

void StudioProcessor::setStateInformation (const void* data, int size)
{
    juce::MemoryInputStream in (data, (size_t) size, false);
    auto json = in.readString();
    if (juce::JSON::parse (json)["format"].toString() != "keimling-studio")
    {
        // Projekt aus der Zeit vor dem Arrangement: als Keimling-Spur übernehmen
        Project p = makeDefaultProject();
        auto t = makeTrack (Inst::Keimling, "Keimling", 4);
        t.keimState = juce::MemoryBlock (data, (size_t) size).toBase64Encoding().toStdString();
        p.tracks.push_back (t);
        json = juce::JSON::toString (toVar (p));
    }
    if (juce::MessageManager::getInstance()->isThisTheMessageThread())
    {
        applyProjectVar (juce::JSON::parse (json));
        undoStack.clear(); redoStack.clear();
    }
    else pendingState = json;   // Plugins müssen auf dem Message-Thread geladen werden
}

juce::File StudioProcessor::projectDir() const
{
    auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Keimling").getChildFile ("Projekte");
    d.createDirectory();
    return d;
}

// ======================================================================
// Hilfen
// ======================================================================
Track* StudioProcessor::track (const var& id)
{
    for (auto& t : proj.tracks) if (t.id == id.toString().toStdString()) return &t;
    return nullptr;
}
int StudioProcessor::trackIndex (const juce::String& id) const
{
    for (size_t i = 0; i < proj.tracks.size(); ++i) if (proj.tracks[i].id == id.toStdString()) return (int) i;
    return -1;
}
Clip* StudioProcessor::clip (Track& t, const var& id)
{
    for (auto& c : t.clips) if (c.id == id.toString().toStdString()) return &c;
    return nullptr;
}
TrackRT* StudioProcessor::rtFor (const juce::String& id)
{
    const int i = trackIndex (id);
    return i >= 0 && i < (int) rts.size() ? rts[(size_t) i].get() : nullptr;
}
std::vector<FxSlot>* StudioProcessor::fxList (const juce::String& target)
{
    if (target == "a") return &proj.busA.fx;
    if (target == "b") return &proj.busB.fx;
    if (target == "m") return &proj.master.fx;
    if (target.startsWith ("t:")) if (auto* t = track (target.substring (2))) return &t->fx;
    return nullptr;
}
// Neuer Insert: eingebauter Effekt oder fremdes Plugin
bool StudioProcessor::slotFor (const juce::String& kind, const juce::String& pluginId, FxSlot& s)
{
    if (kind != "plugin")
    {
        if (! findFxType (kind.toStdString())) return false;
        s = makeFx (kind.toStdString());
        return true;
    }
    s.kind = "plugin";
    s.pluginXml = host.descriptionXml (pluginId).toStdString();
    if (s.pluginXml.empty()) return false;
    if (auto x = juce::parseXML (s.pluginXml)) { juce::PluginDescription d; d.loadFromXml (*x); s.pluginName = d.name.toStdString(); }
    return true;
}
juce::AudioPluginInstance* StudioProcessor::fxPlugin (const juce::String& target, int slot)
{
    ChannelRT* c = target == "a" ? &eng.busA : target == "b" ? &eng.busB : target == "m" ? &eng.master
                 : target.startsWith ("t:") ? (ChannelRT*) rtFor (target.substring (2)) : nullptr;
    if (! c || slot < 0 || slot >= (int) c->fx.size()) return nullptr;
    return c->fx[(size_t) slot]->plug.get();
}

// Prozessor, dessen Parameter angesprochen werden: Instrument einer Spur oder Plugin in einem Insert
juce::AudioProcessor* StudioProcessor::paramOwner (const juce::var& a)
{
    if (! a["slot"].isVoid()) return fxPlugin (a["target"].toString(), (int) a["slot"]);
    auto* r = rtFor (a["id"].toString());
    return r ? r->proc() : nullptr;
}

// Automation aufnehmen: während der Aufnahme jede Reglerbewegung als Punkt speichern
void StudioProcessor::recordAuto (const juce::String& addr, float v)
{
    if (! writingAuto()) { autoApplied.erase (addr); return; }      // von Hand bewegt: Kurve beim nächsten Abspielen neu anwenden
    if (addr.startsWith ("tr.") || addr.endsWith (".mute") || addr.endsWith (".solo") || addr.endsWith (".arm") || addr.endsWith (".byp")) return;
    const double b = eng.position.load();
    AutoLane* lane = nullptr;
    for (auto& l : proj.autom) if (l.target == addr.toStdString()) lane = &l;
    if (! lane) { proj.autom.push_back ({ addr.toStdString(), true, {} }); lane = &proj.autom.back(); }
    auto it = autoTouch.find (addr);
    const double from = it != autoTouch.end() && it->second <= b ? it->second : b - 1e-6;
    // überschreiben, was zwischen der letzten und dieser Position lag
    auto& pts = lane->pts;
    pts.erase (std::remove_if (pts.begin(), pts.end(), [&] (const std::pair<double, float>& x) { return x.first > from && x.first <= b; }), pts.end());
    pts.push_back ({ b, v });
    std::sort (pts.begin(), pts.end());
    autoTouch[addr] = b;
    autoApplied[addr] = v;
}

// Reglerbewegungen in den Fenstern von Keimling und fremden Plugins als Automation übernehmen
void StudioProcessor::readTaps()
{
    auto drain = [this] (std::unique_ptr<ParamTap>& tap, juce::AudioProcessor* p, const juce::String& base)
    {
        if (! p) return;
        if (! tap) { tap = std::make_unique<ParamTap> (*p); return; }
        for (auto& e : tap->take())
        {
            const auto addr = base + "pp." + juce::String (e.param);
            if (e.kind == ParamTap::Begin) { heldParams.insert (addr); if (writingAuto()) edit(); }
            else if (e.kind == ParamTap::End) heldParams.erase (addr);
            else recordAuto (addr, e.value);
        }
    };
    auto fx = [&] (ChannelRT& c, const juce::String& target)
    { for (size_t k = 0; k < c.fx.size(); ++k) drain (c.fx[k]->tap, c.fx[k]->plug.get(), target + ".fx" + juce::String ((int) k) + "."); };
    for (auto& r : rts) { const auto t = "t:" + juce::String (r->id); drain (r->tap, r->proc(), t + "."); fx (*r, t); }
    fx (eng.busA, "a"); fx (eng.busB, "b"); fx (eng.master, "m");
}

void StudioProcessor::playAutomation()
{
    if (! (eng.playing.load() || eng.hostDriving.load())) return;
    const double b = eng.position.load();
    const bool rec = writingAuto();
    for (auto& l : proj.autom)
    {
        if (! l.on || l.pts.empty()) continue;
        const juce::String addr (l.target);
        if (heldParams.count (addr) || (rec && autoTouch.count (addr))) continue;      // wird gerade bewegt oder aufgenommen
        float v = l.pts.front().second;
        if (b >= l.pts.back().first) v = l.pts.back().second;
        else if (b > l.pts.front().first)
        {
            auto hi = std::upper_bound (l.pts.begin(), l.pts.end(), b, [] (double x, const std::pair<double, float>& p) { return x < p.first; });
            auto lo = hi - 1;
            const double f = (b - lo->first) / std::max (1e-9, hi->first - lo->first);
            v = (float) (lo->second + (hi->second - lo->second) * f);
        }
        auto it = autoApplied.find (addr);
        if (it == autoApplied.end() || std::abs (it->second - v) > 0.0015f)
        {
            autoApplied[addr] = v;
            applyTarget (addr, v, true);
        }
    }
}

// Ziel-Adressen für MIDI-Lernen und Makros, Wert 0..1
bool StudioProcessor::applyTarget (const juce::String& addr, float v, bool fromAuto)
{
    v = juce::jlimit (0.0f, 1.0f, v);
    if (! fromAuto) recordAuto (addr, v);
    const float prev = ccLast.count (addr) ? ccLast[addr] : 0.0f;
    ccLast[addr] = v;
    const bool rising = prev < 0.5f && v >= 0.5f;
    auto note = [&] (float shown) { changedVals[addr] = shown; };

    if (addr.startsWith ("tr."))
    {
        if (! rising) return false;
        if (addr == "tr.play") eng.playing.store (! eng.playing.load());
        else if (addr == "tr.stop") { eng.playing.store (false); eng.seekTo.store (proj.loop ? proj.loopStart : 0); }
        else if (addr == "tr.rec") eng.recording.store (! eng.recording.load());
        else if (addr == "tr.loop") { proj.loop = ! proj.loop; eng.loopOn.store (proj.loop); ++ver; }
        else if (addr == "tr.metro") { proj.metronome = ! proj.metronome; eng.metronome.store (proj.metronome); ++ver; }
        else if (addr == "tr.next" || addr == "tr.prev")
        {
            if (proj.tracks.empty()) return false;
            proj.sel = juce::jlimit (0, (int) proj.tracks.size() - 1, proj.sel + (addr == "tr.next" ? 1 : -1));
            eng.sel.store (proj.sel); ++ver;
        }
        return true;
    }

    // Kanal bestimmen
    ChannelRT* ch = nullptr; st::Bus* bus = nullptr; Track* t = nullptr;
    juce::String rest;
    if (addr.startsWith ("t:"))
    {
        const auto id = addr.substring (2).upToFirstOccurrenceOf (".", false, false);
        t = track (id); ch = rtFor (id);
        rest = addr.fromFirstOccurrenceOf (".", false, false);
    }
    else
    {
        const auto b = addr.upToFirstOccurrenceOf (".", false, false);
        if (b == "a") { bus = &proj.busA; ch = &eng.busA; }
        else if (b == "b") { bus = &proj.busB; ch = &eng.busB; }
        else if (b == "m") { bus = &proj.master; ch = &eng.master; }
        rest = addr.fromFirstOccurrenceOf (".", false, false);
    }
    if (! ch) return false;

    if (rest == "vol") { if (t) t->vol = v; else bus->vol = v; ch->vol.store (v); note (v); return true; }
    if (t && rest == "pan") { t->pan = v * 2 - 1; ch->pan.store (t->pan); note (t->pan); return true; }
    if (t && rest == "sendA") { t->sendA = v; ch->sendA.store (v); note (v); return true; }
    if (t && rest == "sendB") { t->sendB = v; ch->sendB.store (v); note (v); return true; }
    if (t && rest.startsWith ("send."))
    {
        const auto to = rest.substring (5).toStdString();
        for (auto& x : t->sends) if (x.to == to) x.level = v;
        for (auto& x : static_cast<TrackRT*> (ch)->sends) if (x->to == to) { x->level.store (v); note (v); return true; }
        return false;
    }
    if (t && (rest == "mute" || rest == "solo" || rest == "arm"))
    {
        if (! rising) return false;
        bool& f = rest == "mute" ? t->mute : rest == "solo" ? t->solo : t->arm;
        f = ! f;
        (rest == "mute" ? ch->mute : rest == "solo" ? ch->solo : static_cast<TrackRT*> (ch)->arm).store (f);
        ++ver; return true;
    }
    if (t && ! t->frozen.empty() && (rest.startsWith ("gene.") || rest.startsWith ("drum.") || rest.startsWith ("fx"))) return false;      // steckt schon in der Datei
    if (t && rest.startsWith ("gene."))
    {
        const auto key = rest.substring (5);
        for (int i = 0; i < km::NG; ++i)
            if (key == km::geneDefs()[(size_t) i].key)
            {
                t->genes[(size_t) i] = v;
                auto* r = static_cast<TrackRT*> (ch);
                r->setPatch (t->genes);
                note (v); return true;
            }
        return false;
    }
    if (rest.startsWith ("pp.") || rest.contains (".pp."))
    {
        juce::AudioProcessor* p = nullptr;
        if (rest.startsWith ("pp.")) p = t ? static_cast<TrackRT*> (ch)->proc() : nullptr;
        else
        {
            const int slot = rest.substring (2).upToFirstOccurrenceOf (".", false, false).getIntValue();
            if (slot >= 0 && slot < (int) ch->fx.size()) p = ch->fx[(size_t) slot]->plug.get();
        }
        const int k = rest.fromLastOccurrenceOf (".", false, false).getIntValue();
        if (! p) return false;
        auto& ps = p->getParameters();
        if (k < 0 || k >= ps.size()) return false;
        ps[k]->setValueNotifyingHost (v);
        note (v); return true;
    }
    if (t && rest.startsWith ("drum."))
    {
        const int k = rest.substring (5).getIntValue();
        if (k < 0 || k >= Drums::NumParams) return false;
        t->drum[(size_t) k] = v; static_cast<TrackRT*> (ch)->drums.p[(size_t) k].store (v); note (v); return true;
    }
    if (rest.startsWith ("fx"))
    {
        const int slot = rest.substring (2).upToFirstOccurrenceOf (".", false, false).getIntValue();
        const auto what = rest.fromFirstOccurrenceOf (".", false, false);
        auto& list = t ? t->fx : bus->fx;
        if (slot < 0 || slot >= (int) list.size() || slot >= (int) ch->fx.size()) return false;
        auto& s = list[(size_t) slot];
        if (what == "byp") { if (! rising) return false; s.bypass = ! s.bypass; ch->fx[(size_t) slot]->bypass.store (s.bypass); ++ver; return true; }
        if (what.startsWith ("p"))
        {
            const int k = what.substring (1).getIntValue();
            const auto* type = findFxType (s.kind);
            if (! type || k < 0 || k >= (int) type->params.size()) return false;
            const float real = lerpParam (type->params[(size_t) k], v);
            s.params[(size_t) k] = real;
            if (auto* f = ch->fx[(size_t) slot]->fx.get()) f->p[(size_t) k].store (real);
            note (real); return true;
        }
    }
    return false;
}

// ======================================================================
// Aufnahme
// ======================================================================
// Für jede aufnahmebereite Audio-Spur eine Datei öffnen (vor dem Start, damit kein Anfang fehlt)
void StudioProcessor::startRecorders()
{
    if (! audioStatus || recClosing) return;             // Eingänge gibt es nur in der App
    for (size_t i = 0; i < rts.size() && i < proj.tracks.size(); ++i)
    {
        auto& t = proj.tracks[i]; auto& r = *rts[i];
        if (t.inst != Inst::Audio || ! t.arm || r.rec.load() != nullptr) continue;
        auto rec = pool.startRecording (t.id, t.inStereo ? 2 : 1, eng.sampleRate());
        if (! rec) { lastError = "Aufnahme: Datei kann nicht geschrieben werden"; continue; }
        recorders.push_back (rec);
        r.rec.store (rec.get());
    }
}

void StudioProcessor::stopRecorders()
{
    for (auto& r : rts) r->rec.store (nullptr);
    recStamp = eng.cycleStamp();
    recClosing = true;                                   // schließen, sobald der Audio-Thread sie nicht mehr benutzt
}

void StudioProcessor::finishRecording()
{
    autoTouch.clear();
    auto recs = std::move (recorders); recorders.clear();
    for (auto& r : recs) pool.finish (*r);
    recs.erase (std::remove_if (recs.begin(), recs.end(), [] (auto& r) { return r->frames == 0 || r->marks.empty(); }), recs.end());
    if (recBuf.empty() && recs.empty()) return;
    edit();
    const int late = inputDelay ? inputDelay() : 0;
    for (auto& r : recs)
    {
        if (r->lost.load()) lastError = "Aufnahme: Die Festplatte war zu langsam, es fehlen Teile";
        auto* t = track (juce::String (r->track));
        if (! t) continue;
        // Jeder Durchgang des Cycles wird ein Clip; hörbar bleibt der letzte vollständige
        std::vector<Clip> takes; double longest = 0;
        for (size_t k = 0; k < r->marks.size(); ++k)
        {
            const auto from = r->marks[k].frame + late, to = std::min (r->frames, k + 1 < r->marks.size() ? r->marks[k + 1].frame + late : r->frames);
            const double secs = (double) (to - from) / r->rate;
            if (secs < 0.05) continue;
            Clip c; c.id = newId().toStdString(); c.file = r->name; c.fileLen = (double) r->frames / r->rate;
            c.name = r->marks.size() > 1 ? "Take " + std::to_string (takes.size() + 1) : t->name;
            c.start = r->marks[k].beat; c.len = secs * proj.bpm / 60; c.offset = (double) from / r->rate; c.mute = true;
            longest = std::max (longest, c.len);
            takes.push_back (std::move (c));
        }
        if (takes.empty()) continue;
        size_t best = takes.size() - 1;
        while (best > 0 && takes[best].len < longest * 0.98) --best;
        takes[best].mute = false;
        std::rotate (takes.begin() + (long) best, takes.begin() + (long) best + 1, takes.end());      // der hörbare liegt oben
        for (auto& c : takes) t->clips.push_back (std::move (c));
    }
    const double now = eng.position.load();
    for (auto& [id, rec] : recBuf)
    {
        auto* t = track (juce::String (id));
        if (! t || (rec.notes.empty() && rec.ctl.empty())) continue;
        double lo = 1e9, hi = 0;
        for (auto& n : rec.notes)
        {
            if (n.off < 0) n.off = std::max (n.on + 0.25, now);
            if (n.off < n.on) n.off = n.on + 0.25;    // Cycle-Sprung während der Note
            lo = std::min (lo, n.on); hi = std::max (hi, n.off);
        }
        for (auto& c : rec.ctl) { lo = std::min (lo, c.beat); hi = std::max (hi, c.beat + 0.01); }
        Clip c;
        c.id = newId().toStdString(); c.name = "Aufnahme";
        c.start = std::floor (lo / 4) * 4; c.len = std::max (4.0, std::ceil (hi / 4) * 4 - c.start);
        for (auto& n : rec.notes) c.notes.push_back ({ n.on - c.start, n.off - n.on, n.pitch, n.vel });
        for (auto& x : rec.ctl) c.ctl.push_back ({ x.beat - c.start, x.num, x.val });
        t->clips.push_back (std::move (c));
    }
    recBuf.clear();
    changed();
}

void StudioProcessor::finishExport()
{
    if (exportWait > 0)
    {
        if (++exportWait < 5 || (exportWait < 300 && ! pool.ready (exportFrom, std::max (1.0, eng.bpm.load())))) return;
        exportWait = 0;
        eng.capture.store (true);
        eng.playing.store (true);
        return;
    }
    float l[8192], r[8192];
    for (int got; (got = eng.readExport (l, r, 8192)) > 0;)
        if (exportWriter) { const float* ch[2] = { l, r }; exportWriter->writeFromFloatArrays (ch, 2, got); }
    if (eng.exportDone.load() || ! eng.capture.load())
    {
        exportWriter.reset();
        exporting = false;
        eng.exportDone.store (false);
        proj.loop = exportLoopWas; eng.loopOn.store (proj.loop);
        ++ver;
    }
}

// ======================================================================
// Timer: Nachrichten aus dem Audio-Thread
// ======================================================================
void StudioProcessor::timerCallback()
{
    if (pendingState.isNotEmpty())
    {
        auto s = pendingState; pendingState = {};
        applyProjectVar (juce::JSON::parse (s));
    }
    host.scanStep();
    for (auto& r : rts) if (r && r->synth.lacking()) r->synth.provide();   // echo, chorus, string or recording that a sound needs for the first time
    watchKeimlinge();
    showInKeimlinge();
    emptyTrash();
    freezeStep();

    Engine::Msg m;
    int guard = 0;
    while (guard++ < 2000 && eng.pop (m))
    {
        switch (m.type)
        {
            case Engine::CC:
                if (m.a >= 0 && m.a < (int) targetTable.size()) applyTarget (targetTable[(size_t) m.a], m.v);
                break;
            case Engine::Macro:
                if (m.a >= 0 && m.a < numMacros && ! proj.macros[(size_t) m.a].empty())
                    applyTarget (juce::String (proj.macros[(size_t) m.a]), m.v);
                break;
            case Engine::Learn:
                if (learnTarget.isNotEmpty())
                {
                    const auto tgt = learnTarget.toStdString();
                    proj.maps.erase (std::remove_if (proj.maps.begin(), proj.maps.end(), [&] (const MidiMap& x)
                                     { return x.target == tgt || (x.ch == m.a && x.cc == m.b); }), proj.maps.end());
                    proj.maps.push_back ({ m.a, m.b, tgt });
                    learnTarget = {};
                    rebuildCcMap();
                    ++ver;
                }
                break;
            case Engine::Program:
                if (m.a >= 0 && m.a < (int) proj.tracks.size())
                {
                    auto& t = proj.tracks[(size_t) m.a];
                    const auto& ps = km::factoryPresets();
                    if (t.inst == Inst::Synth && t.frozen.empty() && m.b < (int) ps.size())
                    {
                        t.genes = ps[(size_t) m.b].genes; t.preset = ps[(size_t) m.b].name;
                        rts[(size_t) m.a]->setPatch (t.genes);
                        ++ver;
                    }
                }
                break;
            case Engine::RecNote:
                if (m.a >= 0 && m.a < (int) proj.tracks.size())
                {
                    auto& list = recBuf[proj.tracks[(size_t) m.a].id].notes;
                    if (m.v > 0) list.push_back ({ m.beat, -1, m.b, m.v });
                    else
                        for (auto it = list.rbegin(); it != list.rend(); ++it)
                            if (it->pitch == m.b && it->off < 0) { it->off = m.beat; break; }
                }
                break;
            case Engine::RecCtl:
                if (m.a >= 0 && m.a < (int) proj.tracks.size())
                    recBuf[proj.tracks[(size_t) m.a].id].ctl.push_back ({ m.beat, m.b, m.v });
                break;
            default: ++ver; break;
        }
    }

    const bool recActive = eng.recording.load() && (eng.playing.load() || eng.hostDriving.load());
    if (eng.recording.load()) startRecorders();
    if (! recClosing && ((recWasActive && ! recActive) || (! eng.recording.load() && ! recorders.empty()))) stopRecorders();
    if (recClosing && eng.released (recStamp)) { recClosing = false; finishRecording(); }
    pool.deliver();
    if (recWasActive && ! recActive) eng.recording.store (false);      // Stopp beendet auch die Aufnahme
    recWasActive = recActive;
    const bool writing = writingAuto();
    if (autoWasWriting && ! writing) autoTouch.clear();
    autoWasWriting = writing;
    readTaps();
    playAutomation();
    if (exporting) finishExport();
}

juce::var StudioProcessor::tickVar()
{
    auto o = obj();
    set (o, "v", ver.load());
    set (o, "b", std::round (eng.position.load() * 1000.0) / 1000.0);
    set (o, "p", eng.playing.load() || eng.hostDriving.load());
    set (o, "r", eng.recording.load());
    set (o, "h", eng.hostDriving.load());
    set (o, "w", autoWrite);
    {
        // offene Fenster: Spur-ID (Instrument) oder "<Ziel>.fx<Platz>" (Insert), für die leuchtenden e-Knöpfe
        juce::Array<var> open;
        auto fxOpen = [&] (ChannelRT& c, const juce::String& tgt)
        { for (size_t k = 0; k < c.fx.size(); ++k) if (host.isEditorOpen (c.fx[k]->plug.get())) open.add (tgt + ".fx" + juce::String ((int) k)); };
        for (auto& r : rts) { if (host.isEditorOpen (r->proc())) open.add (juce::String (r->id)); fxOpen (*r, "t:" + juce::String (r->id)); }
        fxOpen (eng.busA, "a"); fxOpen (eng.busB, "b"); fxOpen (eng.master, "m");
        set (o, "open", open);
    }
    set (o, "bpm", std::round (eng.bpm.load() * 100.0) / 100.0);
    auto mtr = [] (ChannelRT& c)
    {
        juce::Array<var> a { std::round (meterDb (c.peakL.exchange (0)) * 10) / 10, std::round (meterDb (c.peakR.exchange (0)) * 10) / 10 };
        return var (a);
    };
    juce::Array<var> ms;
    for (auto& r : rts)
    {
        // aufnahmebereite Audio-Spuren zeigen mindestens den Eingangspegel
        const float in = r->inPeak.exchange (0);
        if (r->arm.load() && in > 0) for (auto* pk : { &r->peakL, &r->peakR }) pk->store (std::max (pk->load(), in));
        ms.add (mtr (*r));
    }
    set (o, "m", ms);
    set (o, "ma", mtr (eng.busA)); set (o, "mb", mtr (eng.busB)); set (o, "mm", mtr (eng.master));
    set (o, "learn", learnTarget);
    auto sc = obj(); set (sc, "on", host.isScanning()); set (sc, "prog", host.scanProgress()); set (sc, "cur", host.scanCurrent());
    set (o, "scan", sc);
    if (audioStatus) set (o, "au", audioStatus());
    if (const int n = pool.pendingImports(); n > 0) set (o, "imp", n);
    if (! changedVals.empty())
    {
        auto cv = obj();
        for (auto& [k, x] : changedVals) set (cv, k.toRawUTF8(), x);
        set (o, "vals", cv);
        changedVals.clear();
    }
    if (freezing || ! freezeQueue.empty())
    {
        auto z = obj(); set (z, "id", freezeId()); set (z, "prog", std::round (freezeProgress() * 1000) / 1000);
        set (o, "fz", z);
    }
    if (lastError.isNotEmpty()) { set (o, "err", lastError); lastError = {}; }
    if (exporting || exportFile != juce::File())
    {
        auto ex = obj();
        set (ex, "on", exporting);
        set (ex, "prog", exportTo > exportFrom ? juce::jlimit (0.0, 1.0, (eng.position.load() - exportFrom) / (exportTo - exportFrom)) : 0.0);
        set (ex, "file", exportFile.getFullPathName());
        set (o, "export", ex);
    }
    return o;
}

// ======================================================================
// Akkord-Generator und Startinhalt
// ======================================================================
void StudioProcessor::generateChords (const juce::var& a)
{
    keimling::Genome g {};
    juce::Random r;
    for (auto& x : g) x = r.nextFloat();
    auto mid = [] (int i, int n) { return ((float) i + 0.5f) / (float) n; };
    g[keimling::gene::Key] = mid (juce::jlimit (0, 11, (int) D (a["key"], 0)), 12);
    g[keimling::gene::Scale] = mid (juce::jlimit (0, 6, (int) D (a["scale"], 0)), 7);
    if (! a["complexity"].isVoid()) g[keimling::gene::Complexity] = (float) D (a["complexity"]);
    if (! a["energy"].isVoid()) g[keimling::gene::EnergyCurve] = (float) D (a["energy"]);
    keimling::ArrangerSettings s;
    s.bars = juce::jlimit (1, 128, (int) D (a["bars"], 8));
    s.seed = (uint64_t) (a["seed"].isVoid() ? r.nextInt64() : (juce::int64) a["seed"]);
    // Jede der drei Spuren soll etwas spielen: ganz seltene Ebenen gäben manchmal einen leeren Clip.
    for (const int i : { keimling::gene::PadPresence, keimling::gene::ArpPresence }) g[(size_t) i] = 0.4f + 0.6f * g[(size_t) i];
    auto arr = keimling::Arranger::generate (g, s);
    for (int tries = 0; tries < 20; ++tries)
    {
        std::array<bool, 3> has {};
        for (auto& n : arr.notes) has[(size_t) n.part] = true;
        if (has[0] && has[1] && has[2]) break;
        g[keimling::gene::ArpPresence] = g[keimling::gene::PadPresence] = 1.0f;
        ++s.seed;
        arr = keimling::Arranger::generate (g, s);
    }
    const double start = std::max (0.0, D (a["start"], 0));
    const double len = arr.loopLengthBeats();

    const char* names[3] = { "Bass", "Akkorde", "Arpeggio" };
    const char* presets[3] = { "Zupf-Bass", "Warmes Pad", "Arp-Pluck" };
    const int colours[3] = { 2, 5, 8 };
    for (int part = 0; part < 3; ++part)
    {
        Track* t = nullptr;
        for (auto& x : proj.tracks) if (x.name == names[part] && x.inst == Inst::Synth && ! frozenOrBusy (juce::String (x.id))) t = &x;
        if (! t && (int) proj.tracks.size() < maxTracks)
        {
            auto nt = makeTrack (Inst::Synth, names[part], colours[part]);
            for (auto& p : km::factoryPresets()) if (p.name == presets[part]) { nt.genes = p.genes; nt.preset = p.name; }
            if (part == 1) nt.sendA = 0.45f;
            if (part == 2) { nt.sendB = 0.4f; nt.vol = 0.65f; }
            proj.tracks.push_back (nt);
            t = &proj.tracks.back();
        }
        if (! t) continue;
        // vorhandene Clips im Bereich ersetzen
        t->clips.erase (std::remove_if (t->clips.begin(), t->clips.end(), [&] (const Clip& c)
                        { return c.start < start + len && c.start + c.len > start; }), t->clips.end());
        Clip c; c.id = newId().toStdString(); c.start = start; c.len = len;
        c.name = arr.chords.empty() ? "Akkorde" : arr.chords.front().chord.name() + " …";
        for (auto& n : arr.notes)
            if ((int) n.part == part) c.notes.push_back ({ n.startBeat, n.lengthBeats, n.pitch, n.velocity / 127.0f });
        t->clips.push_back (std::move (c));
    }
}

// Akkorde als einen Clip in eine Spur schreiben. {track, parts: "all"|"chords"|"bass"|"arp", key, scale, bars, ...}
// Eine Keimling-Spur würfelt in ihrem eigenen Instrument, damit Ansicht und Clip dasselbe zeigen.
juce::var StudioProcessor::trackChords (const juce::var& a)
{
    const auto id = S (a["track"]);
    auto* t = track (id);
    if (! t || t->inst == Inst::Drums || t->inst == Inst::Audio || isBus (t->inst)) return false;
    if (auto* k = keimling (id))
    {
        captureTrack ((size_t) trackIndex (id));
        edit(); editTag = id; editTime = juce::Time::getMillisecondCounter();     // alles Folgende ist ein Undo-Schritt
        auto h = [k] (const char* key, const var& v) { auto o = obj(); set (o, "k", key); set (o, "v", v); k->command ("h.set", o); };
        if (! a["key"].isVoid()) h ("key", a["key"]);
        if (! a["scale"].isVoid()) h ("scale", a["scale"]);
        if (! a["bars"].isVoid()) h ("loopBars", a["bars"]);
        k->command ("h.variation", {});
        chordsEdited (id);
        auto o = obj(); set (o, "v", ver.load()); return o;
    }
    keimling::Genome g {};
    juce::Random r;
    for (auto& x : g) x = r.nextFloat();
    auto mid = [] (int i, int n) { return ((float) i + 0.5f) / (float) n; };
    g[keimling::gene::Key] = mid (juce::jlimit (0, 11, (int) D (a["key"], 9)), 12);
    g[keimling::gene::Scale] = mid (juce::jlimit (0, 6, (int) D (a["scale"], 1)), 7);
    if (! a["complexity"].isVoid()) g[keimling::gene::Complexity] = (float) D (a["complexity"]);
    if (! a["energy"].isVoid()) g[keimling::gene::EnergyCurve] = (float) D (a["energy"]);
    keimling::ArrangerSettings s;
    s.bars = juce::jlimit (1, 128, (int) D (a["bars"], 8));
    s.seed = (uint64_t) r.nextInt64();
    const auto arr = keimling::Arranger::generate (g, s);
    const auto parts = S (a["parts"]);
    const int only = parts == "bass" ? 0 : parts == "chords" ? 1 : parts == "arp" ? 2 : -1;
    Clip c; c.id = newId().toStdString(); c.start = std::max (0.0, D (a["start"], 0)); c.len = arr.loopLengthBeats();
    c.name = arr.chords.empty() ? "Akkorde" : arr.chords.front().chord.name() + " …";
    if (only != 1 && only >= 0)
        for (auto& n : arr.notes) { if ((int) n.part == only) c.notes.push_back ({ n.startBeat, n.lengthBeats, n.pitch, n.velocity / 127.0f }); }
    else
    {
        // Akkorde vollständig aushalten, nicht nur wo das Pad gerade spielt
        for (size_t i = 0; i < arr.chords.size(); ++i)
        {
            const auto& ch = arr.chords[i];
            const double end = i + 1 < arr.chords.size() ? arr.chords[i + 1].startBeat : c.len;
            for (auto p : ch.chord.notes) c.notes.push_back ({ ch.startBeat, std::max (0.25, end - ch.startBeat), (int) p, 0.7f });
        }
        if (only < 0) for (auto& n : arr.notes) if ((int) n.part != 1) c.notes.push_back ({ n.startBeat, n.lengthBeats, n.pitch, n.velocity / 127.0f });
    }
    edit();
    // Ersetzt, was im Bereich liegt; angeschnittene Clips behalten den Rest
    const double end = c.start + c.len;
    std::vector<Clip> keep;
    for (auto& o : t->clips)
    {
        if (o.start >= end || o.start + o.len <= c.start) { keep.push_back (o); continue; }
        Clip left = o;
        if (left.start + left.len > end + 0.01) { auto right = cutClip (left, std::max (end, left.start), proj.bpm); if (right.len > 0.01) keep.push_back (std::move (right)); }
        if (o.start < c.start - 0.01) { cutClip (left, c.start, proj.bpm); keep.push_back (std::move (left)); }
    }
    keep.push_back (std::move (c));
    t->clips = std::move (keep);
    changed();
    auto o = obj(); set (o, "v", ver.load()); return o;
}

void StudioProcessor::addDemoContent()
{
    proj.name = "Neues Projekt";
    proj.bpm = 110; proj.loopStart = 0; proj.loopEnd = 32;
    const int bars = (int) keimling::phasePath (keimling::makeBaseSeed()).bars();       // ein ganzer Durchgang: Keimen bis Welken
    proj.loopEnd = bars * 4;
    auto drums = makeTrack (Inst::Drums, "Drums", 0);
    Clip c; c.id = newId().toStdString(); c.name = "Beat"; c.start = 0; c.len = bars * 4;
    for (int bar = 0; bar < bars; ++bar)
        for (int s16 = 0; s16 < 16; ++s16)
        {
            const double t = bar * 4 + s16 * 0.25;
            if (s16 == 0 || s16 == 8 || (s16 == 10 && bar % 2)) c.notes.push_back ({ t, 0.25, 36, 0.95f });
            if (s16 == 4 || s16 == 12) c.notes.push_back ({ t, 0.25, 38, 0.85f });
            if (s16 % 2 == 0) c.notes.push_back ({ t, 0.25, 42, s16 % 4 == 0 ? 0.6f : 0.4f });
        }
    drums.clips.push_back (c);
    drums.sendA = 0.1f;
    auto keim = makeTrack (Inst::Keimling, "Keimling", 4);
    keim.sendA = 0.25f;
    Clip k; k.id = newId().toStdString(); k.name = "Keimling"; k.gen = true; k.len = bars * 4;       // alle Phasen, wird beim Laden des Instruments gefüllt
    keim.clips.push_back (k);
    proj.tracks.push_back (keim);      // Keimling spielt im Takt des Arrangements
    proj.tracks.push_back (drums);
    proj.sel = 0;
}

// ======================================================================
// Clips bearbeiten (mehrere auf einmal, ein Undo-Schritt)
// ======================================================================
static Clip cutClip (Clip& c, double beat, double bpm)       // kürzt c und gibt den rechten Teil zurück
{
    const double at = beat - c.start;
    Clip b = c; b.id = newId().toStdString(); b.start = beat; b.len = c.len - at; b.notes.clear(); b.ctl.clear();
    std::vector<Note> keep; std::vector<CtlEv> keepCtl;
    for (auto& n : c.notes)
        if (n.t < at) keep.push_back ({ n.t, std::min (n.len, at - n.t), n.pitch, n.vel, n.ch });
        else b.notes.push_back ({ n.t - at, n.len, n.pitch, n.vel, n.ch });
    for (auto& x : c.ctl) if (x.t < at) keepCtl.push_back (x); else b.ctl.push_back ({ x.t - at, x.num, x.val });
    c.notes = std::move (keep); c.ctl = std::move (keepCtl); c.len = at;
    if (c.gen) { b.genPos += at; b.genLen = std::max (0.0, c.genLen - at); c.genLen = std::min (c.genLen, at); }
    if (c.isAudio()) { b.offset += at * 60 / bpm; c.fadeOut = 0; b.fadeIn = 0; }
    return b;
}

juce::var StudioProcessor::clipOps (const juce::var& a)
{
    auto* ops = a["ops"].getArray();
    if (! ops || ops->isEmpty()) return false;
    edit();
    juce::Array<var> ids;            // neue Clips als "Spur/Clip", damit die Oberfläche sie auswählen kann
    auto add = [&ids] (Track& t, Clip c)
    {
        c.id = newId().toStdString();
        ids.add (juce::String (t.id) + "/" + juce::String (c.id));
        t.clips.push_back (std::move (c));
    };
    for (auto& op : *ops)
    {
        const auto kind = S (op["op"]);
        auto* t = track (op["track"]); if (! t) continue;
        Track* dest = op["toTrack"].isVoid() ? t : track (op["toTrack"]);
        if (! dest) dest = t;
        if (kind == "add")
        {
            Clip c;
            if (! clipFromVar (op["data"], c)) continue;
            if (! t->takes (c)) continue;
            if (! op["start"].isVoid()) c.start = std::max (0.0, D (op["start"]));
            add (*t, std::move (c));
            continue;
        }
        if (kind == "glue")
        {
            // ausgewählte Clips einer Spur zu einem verbinden
            std::vector<Clip> parts;
            if (auto* list = op["clips"].getArray()) for (auto& id : *list) if (auto* c = clip (*t, id)) parts.push_back (*c);
            if (parts.size() < 2) continue;
            std::sort (parts.begin(), parts.end(), [] (const Clip& x, const Clip& y) { return x.start < y.start; });
            Clip g = parts.front(); g.notes.clear(); g.ctl.clear();
            if (t->inst == Inst::Audio)
            {
                // Audio: nur Teile, die in Datei und Zeit aneinander anschließen
                bool fits = true;
                for (size_t k = 1; k < parts.size() && fits; ++k)
                {
                    const auto& x = parts[k - 1]; const auto& y = parts[k];
                    fits = x.file == y.file && std::abs (x.start + x.len - y.start) < 0.001 && std::abs (x.offset + x.len * 60 / proj.bpm - y.offset) < 0.001;
                }
                if (! fits) continue;
                g.fadeOut = parts.back().fadeOut;
            }
            for (auto& c : parts)
            {
                const double d = c.start - g.start;
                // was in einem Teil verborgen war, bleibt weg, statt im verbundenen Clip hörbar zu werden
                for (auto& n : c.notes) if (n.t >= 0 && n.t < c.len) g.notes.push_back ({ n.t + d, std::min (n.len, c.len - n.t), n.pitch, n.vel, n.ch });
                for (auto& x : c.ctl) if (x.t >= 0 && x.t < c.len) g.ctl.push_back ({ x.t + d, x.num, x.val });
                g.len = std::max (g.len, d + c.len);
                for (int b : c.hand) if (std::find (g.hand.begin(), g.hand.end(), b) == g.hand.end()) g.hand.push_back (b);
                g.gen = g.gen && c.gen && std::abs (c.genPos - g.genPos - d) < 1e-3;      // nur was zusammengehört, folgt weiter dem Keimling
            }
            g.genLen = g.len;
            t->clips.erase (std::remove_if (t->clips.begin(), t->clips.end(), [&] (const Clip& c)
                            { return std::any_of (parts.begin(), parts.end(), [&] (const Clip& x) { return x.id == c.id; }); }), t->clips.end());
            add (*t, std::move (g));
            continue;
        }
        auto* c = clip (*t, op["clip"]); if (! c) continue;
        if (! dest->takes (*c)) dest = t;        // Audio-Clips nur auf Audio-Spuren und umgekehrt
        if (kind == "del") t->clips.erase (t->clips.begin() + (c - t->clips.data()));
        else if (kind == "dup")
        {
            Clip d = *c;
            d.start = op["start"].isVoid() ? c->start + c->len : std::max (0.0, D (op["start"]));
            add (*dest, std::move (d));
        }
        else if (kind == "split")
        {
            const double at = D (op["at"]);
            if (at > c->start + 0.01 && at < c->start + c->len - 0.01) add (*t, cutClip (*c, at, proj.bpm));
        }
        else if (kind == "set")
        {
            if (! op["trimTo"].isVoid())         // linker Rand: Inhalt bleibt an seinem Platz in der Zeit
            {
                const double first = c->isAudio() ? std::max (0.0, c->start - c->offset * proj.bpm / 60) : 0.0;      // nicht vor den Anfang der Datei
                const double s = std::max (first, std::min (c->start + c->len - 0.0625, D (op["trimTo"]))), d = c->start - s;
                if (c->isAudio()) c->offset = std::max (0.0, c->offset - d * 60 / proj.bpm);
                for (auto& n : c->notes) n.t += d;
                for (auto& x : c->ctl) x.t += d;
                if (c->gen)
                {
                    // davor neu aufgedeckt: aus dem Keimling holen, soweit es dort etwas gibt
                    if (d > 0 && c->genPos > 0 && c->notes.end() == std::find_if (c->notes.begin(), c->notes.end(), [] (const Note& n) { return n.t < 0; }))
                        if (auto* k = keimling (juce::String (t->id)))
                            for (auto& n : k->trackNotes (c->genPos))
                                if (const double at = n.start - (c->genPos - d); at >= 0 && at < d - 1e-6) c->notes.push_back ({ at, n.length, n.pitch, (float) n.velocity / 127.0f, n.part + 1 });
                    c->genPos -= d; c->genLen += d;
                }
                c->start = s; c->len += d;
            }
            if (! op["start"].isVoid()) c->start = std::max (0.0, D (op["start"]));
            if (! op["len"].isVoid()) c->len = std::max (0.0625, D (op["len"]));
            if (! op["mute"].isVoid()) c->mute = (bool) op["mute"];
            if (! op["colour"].isVoid()) c->colour = (int) op["colour"];
            if (c->isAudio())
            {
                if (c->fileLen > 0) c->len = std::max (0.0625, std::min (c->len, (c->fileLen - c->offset) * proj.bpm / 60));
                const double secs = c->len * 60 / proj.bpm;
                if (! op["gain"].isVoid()) c->gain = juce::jlimit (0.0f, 8.0f, (float) D (op["gain"]));
                if (! op["fadeIn"].isVoid()) c->fadeIn = D (op["fadeIn"]);
                if (! op["fadeOut"].isVoid()) c->fadeOut = D (op["fadeOut"]);
                c->fadeIn = juce::jlimit (0.0, secs, c->fadeIn); c->fadeOut = juce::jlimit (0.0, secs - c->fadeIn, c->fadeOut);
            }
            if ((bool) op["top"]) { std::rotate (t->clips.begin() + (c - t->clips.data()), t->clips.begin() + (c - t->clips.data()) + 1, t->clips.end()); c = &t->clips.back(); }
            if (dest != t && dest->inst != Inst::Keimling) c->gen = false;
            if (dest != t) { Clip moved = *c; t->clips.erase (t->clips.begin() + (c - t->clips.data())); dest->clips.push_back (std::move (moved)); }
        }
    }
    changed();
    auto o = obj(); set (o, "v", ver.load()); set (o, "ids", ids);
    return o;
}

// Datei im Hintergrund übernehmen; danach liegt sie als Clip auf der Audio-Spur oder auf einer neuen
void StudioProcessor::importAudio (const juce::File& f, const juce::String& title, bool deleteAfter, const juce::String& trackId, double start)
{
    pool.import (f, title, deleteAfter, [this, trackId, start] (const AudioPool::Imported& r)
    {
        const auto name = juce::String (r.title).substring (0, 60).toStdString();
        if (! r.ok) { lastError = juce::String (name) + ": " + juce::String (r.error); return; }
        auto* t = track (trackId);
        const bool fresh = t == nullptr || t->inst != Inst::Audio;
        if (fresh && (int) proj.tracks.size() >= maxTracks) { lastError = "Mehr als 64 Spuren sind nicht möglich"; return; }
        edit();
        if (fresh)
        {
            proj.tracks.push_back (makeTrack (Inst::Audio, name, (int) proj.tracks.size() % kColours));
            t = &proj.tracks.back();
            proj.sel = (int) proj.tracks.size() - 1;
        }
        Clip c; c.id = newId().toStdString(); c.name = name; c.file = r.name; c.fileLen = r.seconds;
        c.start = std::max (0.0, start); c.len = std::max (0.0625, r.seconds * proj.bpm / 60);
        t->clips.push_back (std::move (c));
        changed();
    });
}

// Adressen "<Ziel>.fx<n>..." anpassen, wenn Inserts verschoben oder entfernt werden (-1 = entfällt)
void StudioProcessor::remapFx (const juce::String& target, const std::function<int (int)>& newSlot)
{
    const auto base = target + ".fx";
    auto fix = [&] (std::string& addr)
    {
        const juce::String s (addr);
        if (! s.startsWith (base)) return true;
        const auto rest = s.substring (base.length());
        const int to = newSlot (rest.upToFirstOccurrenceOf (".", false, false).getIntValue());
        if (to < 0) return false;
        addr = (base + juce::String (to) + "." + rest.fromFirstOccurrenceOf (".", false, false)).toStdString();
        return true;
    };
    proj.autom.erase (std::remove_if (proj.autom.begin(), proj.autom.end(), [&] (AutoLane& l) { return ! fix (l.target); }), proj.autom.end());
    proj.maps.erase (std::remove_if (proj.maps.begin(), proj.maps.end(), [&] (MidiMap& m) { return ! fix (m.target); }), proj.maps.end());
    for (auto& m : proj.macros) if (! m.empty() && ! fix (m)) m.clear();
    autoApplied.clear();
}

// Automation, MIDI-Zuordnungen und Makros verwerfen, deren Ziel mit prefix beginnt
void StudioProcessor::dropTargets (const juce::String& prefix)
{
    const auto pre = prefix.toStdString();
    auto hit = [&] (const std::string& s) { return s.rfind (pre, 0) == 0; };
    proj.autom.erase (std::remove_if (proj.autom.begin(), proj.autom.end(), [&] (const AutoLane& l) { return hit (l.target); }), proj.autom.end());
    proj.maps.erase (std::remove_if (proj.maps.begin(), proj.maps.end(), [&] (const MidiMap& m) { return hit (m.target); }), proj.maps.end());
    for (auto& m : proj.macros) if (hit (m)) m.clear();
}

// ======================================================================
// Befehle der Oberfläche
// ======================================================================
juce::var StudioProcessor::meta()
{
    auto o = obj();
    juce::Array<var> fx;
    for (auto& t : fxTypes())
    {
        auto fo = obj(); set (fo, "id", t.id); set (fo, "name", juce::String::fromUTF8 (t.name));
        juce::Array<var> ps;
        for (auto& p : t.params)
        {
            auto po = obj();
            set (po, "key", p.key); set (po, "name", juce::String::fromUTF8 (p.name)); set (po, "min", p.min); set (po, "max", p.max);
            set (po, "def", p.def); set (po, "unit", p.unit); set (po, "log", p.log);
            if (p.choices) set (po, "choices", juce::String::fromUTF8 (p.choices));
            ps.add (po);
        }
        set (fo, "params", ps);
        fx.add (fo);
    }
    set (o, "fx", fx);
    juce::Array<var> pr;
    for (auto& p : km::factoryPresets()) { auto po = obj(); set (po, "name", juce::String::fromUTF8 (p.name.c_str())); set (po, "cat", juce::String::fromUTF8 (p.category.c_str())); pr.add (po); }
    set (o, "presets", pr);
    juce::Array<var> dp; for (int i = 0; i < Drums::NumParams; ++i) dp.add (juce::String::fromUTF8 (Drums::paramName (i)));
    set (o, "drum", dp);
    juce::Array<var> genes;
    for (auto& d : km::geneDefs())
    {
        auto x = obj();
        set (x, "key", d.key); set (x, "name", juce::String::fromUTF8 (d.name)); set (x, "group", d.group); set (x, "init", d.init);
        set (x, "map", (int) d.map); set (x, "a", d.a); set (x, "b", d.b); set (x, "unit", d.unit);
        genes.add (x);
    }
    set (o, "genes", genes);
    set (o, "standalone", juce::JUCEApplicationBase::isStandaloneApp()); set (o, "freeze", canFreezeHere());
    return o;
}

juce::var StudioProcessor::command (const juce::String& name, const juce::var& a)
{
    auto okv = [this] { auto o = obj(); set (o, "v", ver.load()); return o; };
    auto done = [&] { changed(); return okv(); };

    // ---- lesen ----
    if (name == "meta") return meta();
    if (name == "project") { auto v = toVar (proj, false); set (v, "v", ver.load()); set (v, "load", proj.load); set (v, "undo", (int) undoStack.size()); set (v, "redo", (int) redoStack.size()); return v; }
    if (name == "tick") return tickVar();
    if (name == "view") { proj.view = a["view"]; return true; }       // die Oberfläche merkt sich Zoom und Ausschnitt im Projekt
    if (name == "plugins") return host.listVar();

    if (blockedByFreeze (name, a)) return false;
    if (name == "freeze") return freeze (S (a["id"]), (bool) a["on"]) ? okv() : var (false);
    if (freezing && (name == "undo" || name == "redo" || name == "new" || (name == "transport" && ! a["bpm"].isVoid()))) cancelFreeze();

    // ---- Datei ----
    if (name == "new") { freezeQueue.clear(); edit(); host.closeAll(); proj = makeDefaultProject(); proj.load = ++loads; if ((bool) a["demo"]) addDemoContent(); return done(); }
    if (name == "rename") { edit(); proj.name = S (a["name"]).substring (0, 80).toStdString(); return done(); }
    if (name == "save")
    {
        captureStates();
        if ((bool) a["asNew"]) { proj.uuid = juce::Uuid().toDashedString().toStdString(); if (S (a["name"]).isNotEmpty()) proj.name = S (a["name"]).toStdString(); }
        if (proj.uuid.empty()) proj.uuid = juce::Uuid().toDashedString().toStdString();
        const bool ok = projectDir().getChildFile (juce::String (proj.uuid) + ".json").replaceWithText (juce::JSON::toString (toVar (proj)));
        ++ver;
        auto o = okv(); set (o, "saved", ok); set (o, "uuid", juce::String (proj.uuid)); return o;
    }
    if (name == "list")
    {
        juce::Array<var> out;
        for (auto& f : projectDir().findChildFiles (juce::File::findFiles, false, "*.json"))
        {
            auto v = juce::JSON::parse (f);
            if (v["format"].toString() != "keimling-studio") continue;
            auto o = obj(); set (o, "uuid", v["uuid"]); set (o, "name", v["name"]); set (o, "modified", f.getLastModificationTime().toMilliseconds());
            set (o, "tracks", v["tracks"].size());
            out.add (o);
        }
        std::sort (out.begin(), out.end(), [] (const var& x, const var& y) { return (juce::int64) x["modified"] > (juce::int64) y["modified"]; });
        return out;
    }
    if (name == "load" || name == "import")
    {
        var v;
        if (name == "load")
        {
            const auto u = S (a["uuid"]).trim();
            if (u.length() != 36 || ! u.containsOnly ("0123456789abcdefABCDEF-")) return false;
            v = juce::JSON::parse (projectDir().getChildFile (u.toLowerCase() + ".json"));
        }
        else v = juce::JSON::parse (S (a["json"]));
        edit();
        host.closeAll();
        if (! applyProjectVar (v)) { undoStack.pop_back(); return false; }
        return okv();
    }
    if (name == "delete")
    {
        const auto u = S (a["uuid"]).trim();
        if (u.length() != 36 || ! u.containsOnly ("0123456789abcdefABCDEF-")) return false;
        return projectDir().getChildFile (u.toLowerCase() + ".json").deleteFile();
    }
    if (name == "export") { captureStates(); return juce::JSON::toString (toVar (proj)); }
    if (name == "undo" || name == "redo")
    {
        auto& from = name == "undo" ? undoStack : redoStack;
        auto& to = name == "undo" ? redoStack : undoStack;
        if (from.empty()) return okv();
        std::map<std::string, int> revs;
        for (size_t i = 0; i < proj.tracks.size(); ++i)
            if (proj.tracks[i].inst == Inst::Keimling) { captureTrack (i); revs[proj.tracks[i].id] = proj.tracks[i].keimRev; }
        to.push_back (std::move (proj));
        proj = std::move (from.back());
        from.pop_back();
        // Cycle, Klick, Raster und Ansicht sind keine Bearbeitung: sie bleiben, wie sie gerade sind
        const auto& now = to.back();
        if (now.load == proj.load)
        {
            proj.loop = now.loop; proj.loopStart = now.loopStart; proj.loopEnd = now.loopEnd;
            proj.metronome = now.metronome; proj.snap = now.snap; proj.bars = std::max (proj.bars, now.bars); proj.view = now.view;
        }
        for (auto& t : proj.tracks)         // Akkorde geändert: der Keimling geht mit zurück, sonst zeigt sein Fenster etwas anderes als die Spur
        {
            auto it = revs.find (t.id);
            auto* k = t.inst == Inst::Keimling && it != revs.end() && it->second != t.keimRev ? keimling (juce::String (t.id)) : nullptr;
            juce::MemoryBlock mb;
            if (k && mb.fromBase64Encoding (t.keimState.str())) { k->setStateInformation (mb.getData(), (int) mb.getSize()); captureKeimling (t, *k); }
        }
        editTag = {};
        return done();
    }

    // ---- Spielen von der Oberfläche (geht an die gewählte Spur) ----
    if (name == "noteOn" || name == "noteOff")
    {
        const int nn = juce::jlimit (0, 127, (int) a["n"]);
        auto m = name == "noteOn" ? juce::MidiMessage::noteOn (1, nn, (float) juce::jlimit (0.05, 1.0, D (a["v"], 0.8)))
                                  : juce::MidiMessage::noteOff (1, nn);
        m.setTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001);
        uiMidi.addMessageToQueue (m);
        return true;
    }

    // ---- Transport ----
    if (name == "play") { eng.playing.store (! eng.playing.load()); return okv(); }
    if (name == "stop")
    {
        if (! eng.playing.load()) eng.seekTo.store (eng.position.load() > proj.loopStart + 0.01 ? proj.loopStart : 0.0);
        eng.playing.store (false);
        return okv();
    }
    if (name == "rec")
    {
        const bool on = ! eng.recording.load();
        if (on && ! proj.tracks.empty() && std::none_of (proj.tracks.begin(), proj.tracks.end(), [] (const Track& t) { return t.arm; }))
        { auto& t = proj.tracks[(size_t) proj.sel]; t.arm = ! isBus (t.inst); changed(); }        // nichts aufnahmebereit: die gewählte Spur nehmen
        if (on) startRecorders();
        eng.recording.store (on);
        if (on) eng.playing.store (true);
        return okv();
    }
    if (name == "seek") { eng.seekTo.store (std::max (0.0, D (a["beat"]))); return okv(); }
    if (name == "transport")
    {
        if (! a["bpm"].isVoid())
        {
            edit();
            const double was = proj.bpm;
            proj.bpm = juce::jlimit (20.0, 300.0, D (a["bpm"]));
            if (proj.bpm != was) for (auto& t : proj.tracks) t.frozen.clear();        // die Datei hat das alte Tempo
            // Audio behält sein Tempo: der Clip dauert gleich lang, also mehr oder weniger Takte
            for (auto& t : proj.tracks) for (auto& c : t.clips) if (c.isAudio()) c.len *= proj.bpm / was;
        }
        if (! a["loop"].isVoid()) proj.loop = (bool) a["loop"];
        if (! a["loopStart"].isVoid()) proj.loopStart = std::max (0.0, D (a["loopStart"]));
        if (! a["loopEnd"].isVoid()) proj.loopEnd = std::max (proj.loopStart + 0.25, D (a["loopEnd"]));
        if (! a["metronome"].isVoid()) proj.metronome = (bool) a["metronome"];
        if (! a["snap"].isVoid()) proj.snap = juce::jlimit (0.0625, 16.0, D (a["snap"]));
        if (! a["bars"].isVoid()) proj.bars = juce::jlimit (4, 512, (int) D (a["bars"]));
        return done();
    }

    // ---- Marker ----
    if (name == "marker")         // {[id], name, start, end, del}: ohne id ein neuer
    {
        const auto id = S (a["id"]).toStdString();
        auto it = std::find_if (proj.markers.begin(), proj.markers.end(), [&] (const Marker& m) { return m.id == id; });
        if (! id.empty() && it == proj.markers.end()) return false;
        if (id.empty() && proj.markers.size() >= 500) return false;
        edit();
        Marker m;
        if (id.empty()) { m.id = newId().toStdString(); m.name = "Marker " + std::to_string (proj.markers.size() + 1); }
        else { m = *it; proj.markers.erase (it); }
        const auto mid = m.id;
        if (! (bool) a["del"])
        {
            if (! a["name"].isVoid()) m.name = S (a["name"]).trim().substring (0, 60).toStdString();
            const double span = m.end - m.start;
            if (! a["start"].isVoid()) { m.start = std::max (0.0, D (a["start"])); if (span > 0) m.end = m.start + span; }
            if (! a["end"].isVoid()) m.end = D (a["end"]);
            if (m.end <= m.start) m.end = -1;
            proj.markers.insert (std::upper_bound (proj.markers.begin(), proj.markers.end(), m, [] (auto& x, auto& y) { return x.start < y.start; }), m);
        }
        changed();
        auto o = okv(); set (o, "id", juce::String (mid)); return o;
    }

    // ---- MIDI-Dateien ----
    if (name == "importMidi")     // {track, start} und data (Base64) mit name, oder path; ohne beides fragt ein Dateidialog
    {
        const auto id = S (a["track"]); const double start = std::max (0.0, D (a["start"]));
        if (! a["data"].isVoid())
        {
            juce::MemoryOutputStream mo;
            if (! juce::Base64::convertFromBase64 (mo, S (a["data"]))) return false;
            juce::MemoryInputStream in (mo.getData(), mo.getDataSize(), false);
            return importMidi (in, S (a["name"]).upToLastOccurrenceOf (".", false, false), id, start) ? okv() : var (false);
        }
        auto open = [this, id, start] (const juce::File& f)
        {
            juce::FileInputStream in (f);
            return in.openedOk() && importMidi (in, f.getFileNameWithoutExtension(), id, start);
        };
        if (S (a["path"]).isNotEmpty()) return open (juce::File (S (a["path"]))) ? okv() : var (false);
        chooser = std::make_unique<juce::FileChooser> ("MIDI-Datei importieren", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.mid;*.midi");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [open] (const juce::FileChooser& c) { if (c.getResult() != juce::File()) open (c.getResult()); });
        return true;
    }
    if (name == "exportMidi")     // {[track], [path]}: ohne path fragt ein Dateidialog
    {
        const auto id = S (a["track"]);
        if (S (a["path"]).isNotEmpty()) return exportMidi (juce::File (S (a["path"])), id) ? okv() : var (false);
        const auto* t = id.isEmpty() ? nullptr : track (id);
        const auto file = juce::File::createLegalFileName (juce::String (proj.name) + (t ? " - " + juce::String (t->name) : juce::String())) + ".mid";
        using F = juce::FileBrowserComponent;
        chooser = std::make_unique<juce::FileChooser> ("Als MIDI-Datei speichern", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (file), "*.mid");
        chooser->launchAsync (F::saveMode | F::canSelectFiles | F::warnAboutOverwriting, [this, id] (const juce::FileChooser& c)
                              { if (c.getResult() != juce::File()) exportMidi (c.getResult().withFileExtension ("mid"), id); });
        return true;
    }

    // ---- Spuren ----
    if (name == "addTrack")
    {
        if ((int) proj.tracks.size() >= maxTracks) return false;
        edit();
        const auto kind = S (a["inst"]);
        const Inst inst = kind == "drums" ? Inst::Drums : kind == "plugin" ? Inst::Plugin : kind == "keimling" ? Inst::Keimling : kind == "audio" ? Inst::Audio : kind == "group" ? Inst::Group : kind == "fx" ? Inst::Fx : Inst::Synth;
        auto t = makeTrack (inst, S (a["name"]).isNotEmpty() ? S (a["name"]).toStdString()
                                  : (inst == Inst::Drums ? "Drums" : inst == Inst::Plugin ? "Plugin" : inst == Inst::Keimling ? "Keimling" : inst == Inst::Audio ? "Audio" : inst == Inst::Group ? "Gruppe" : inst == Inst::Fx ? "FX" : "Synth"),
                            (int) proj.tracks.size() % kColours);
        if (inst == Inst::Plugin)
        {
            t.pluginXml = host.descriptionXml (S (a["pluginId"])).toStdString();
            if (t.pluginXml.empty()) { undoStack.pop_back(); return false; }
            if (auto x = juce::parseXML (t.pluginXml)) { juce::PluginDescription d; d.loadFromXml (*x); t.pluginName = d.name.toStdString(); t.name = t.pluginName; }
        }
        if (inst == Inst::Fx && (S (a["fx"]).isNotEmpty() || S (a["pluginId"]).isNotEmpty()))
        {
            // FX-Kanal mit seinem Effekt; der Kanal liefert nur den Effektanteil
            FxSlot f;
            if (! slotFor (S (a["fx"]).isNotEmpty() ? S (a["fx"]) : juce::String ("plugin"), S (a["pluginId"]), f)) { undoStack.pop_back(); return false; }
            if (const auto* type = findFxType (f.kind))
                for (size_t k = 0; k < type->params.size(); ++k) if (juce::String (type->params[k].key) == "mix") f.params[k] = 100;
            if (S (a["name"]).isEmpty()) t.name = "FX " + (f.kind == "plugin" ? f.pluginName : std::string (findFxType (f.kind)->name));
            t.fx.push_back (std::move (f));
        }
        if (inst == Inst::Audio) t.arm = (bool) a["arm"];
        if (inst == Inst::Keimling) { Clip c; c.id = newId().toStdString(); c.gen = true; c.len = 0; t.clips.push_back (c); }
        // gleiche Namen durchzählen: Keimling, Keimling 2, ...
        {
            const auto base = t.name;
            for (int k = 2; std::any_of (proj.tracks.begin(), proj.tracks.end(), [&] (const Track& o) { return o.name == t.name; }); ++k) t.name = base + " " + std::to_string (k);
            for (auto& c : t.clips) c.name = t.name;
        }
        const int at = a["at"].isVoid() ? (int) proj.tracks.size() : juce::jlimit (0, (int) proj.tracks.size(), (int) a["at"]);
        const auto id = t.id;
        proj.tracks.insert (proj.tracks.begin() + at, std::move (t));
        proj.sel = at;
        // route: diese Spuren laufen ab jetzt in die neue Gruppe; sie selbst dorthin, wo alle vorher waren
        if (inst == Inst::Group)
            if (auto* ids = a["route"].getArray())
            {
                std::set<std::string> before;
                for (auto& v : *ids) if (auto* r = track (S (v)); r && r->id != id) { before.insert (r->out); r->out = id; }
                if (before.size() == 1) track (juce::String (id))->out = *before.begin();
            }
        // FX-Kanal: diese Spuren schicken ihm gleich etwas Signal (-12 dB)
        if (inst == Inst::Fx)
            if (auto* ids = a["route"].getArray())
                for (auto& v : *ids) if (auto* r = track (S (v)); r && r->id != id && r->sends.size() < maxSends) r->sends.push_back ({ id, 0.5f });
        changed();
        // Der neue Keimling hat Tonart und Akkorde des Stücks schon; mit KI schreibt sie seine Stimmen passend zu den anderen Spuren
        if (inst == Inst::Keimling && ! host.offline)
            if (auto* k = keimling (juce::String (id)); k && proj.tracks.size() > 1) { auto all = obj(); set (all, "all", true); k->command ("h.adapt", all); }
        auto o = okv(); set (o, "id", juce::String (id)); return o;
    }
    if (name == "delTrack")
    {
        const int i = trackIndex (S (a["id"])); if (i < 0) return false;
        captureTrack ((size_t) i);       // damit Undo die Spur mit ihrem Klang zurückbringt
        edit();
        dropTargets ("t:" + S (a["id"]) + ".");
        for (auto& t : proj.tracks) if (t.out == proj.tracks[(size_t) i].id) t.out = proj.tracks[(size_t) i].out;       // Gruppe weg: ihre Spuren rücken eine Ebene nach außen
        for (auto& t : proj.tracks) dropTargets ("t:" + juce::String (t.id) + ".send." + S (a["id"]));
        forgetTrack (proj, S (a["id"]).toStdString());
        proj.tracks.erase (proj.tracks.begin() + i);
        if (proj.sel > i) --proj.sel;
        return done();
    }
    if (name == "setInstrument")
    {
        // Instrument einer Spur wechseln; Clips, Mixer und Inserts bleiben
        const int i = trackIndex (S (a["id"])); if (i < 0 || isBus (proj.tracks[(size_t) i].inst)) return false;
        const auto kind = S (a["inst"]);
        std::string xml, plugName;
        if (kind == "plugin")
        {
            xml = host.descriptionXml (S (a["pluginId"])).toStdString();
            if (xml.empty()) return false;
            if (auto x = juce::parseXML (xml)) { juce::PluginDescription d; d.loadFromXml (*x); plugName = d.name.toStdString(); }
        }
        captureTrack ((size_t) i);
        edit();
        auto& t = proj.tracks[(size_t) i];
        static const char* defaults[] = { "Synth", "Drums", "Plugin", "Keimling", "Audio" };      // Reihenfolge wie Inst
        const bool autoName = t.name == t.pluginName || std::any_of (std::begin (defaults), std::end (defaults), [&] (const char* d) { return t.name == d; });
        t.inst = kind == "drums" ? Inst::Drums : kind == "plugin" ? Inst::Plugin : kind == "keimling" ? Inst::Keimling : kind == "audio" ? Inst::Audio : Inst::Synth;
        t.pluginXml = xml; t.pluginName = plugName; t.pluginState = Blob(); t.keimState = Blob();
        if (t.inst == Inst::Keimling && t.clips.empty()) { Clip c; c.id = newId().toStdString(); c.name = "Keimling"; c.gen = true; c.len = 0; t.clips.push_back (c); }
        if (t.inst != Inst::Keimling) for (auto& c : t.clips) c.gen = false;
        if (autoName) t.name = kind == "plugin" ? plugName : defaults[(int) t.inst];
        const auto base = "t:" + S (a["id"]) + ".";
        for (auto* p : { "gene.", "drum.", "pp." }) dropTargets (base + p);
        return done();
    }
    if (name == "dupTrack")
    {
        auto* t = track (a["id"]); if (! t || (int) proj.tracks.size() >= maxTracks) return false;
        edit(); captureStates();
        Track c = *t; c.id = newId().toStdString(); c.name += " Kopie";
        for (auto& cl : c.clips) cl.id = newId().toStdString();
        const int i = trackIndex (S (a["id"]));
        const std::string from = "t:" + t->id + ".", to = "t:" + c.id + ".";
        std::vector<AutoLane> copies;
        for (auto& l : proj.autom) if (l.target.rfind (from, 0) == 0) { copies.push_back (l); copies.back().target = to + l.target.substr (from.size()); }
        proj.autom.insert (proj.autom.end(), copies.begin(), copies.end());
        proj.sel = i + 1;
        proj.tracks.insert (proj.tracks.begin() + i + 1, std::move (c));
        return done();
    }
    if (name == "moveTrack")
    {
        const int i = trackIndex (S (a["id"])); if (i < 0) return false;
        const int to = juce::jlimit (0, (int) proj.tracks.size() - 1, (int) a["to"]);
        edit(); auto t = proj.tracks[(size_t) i]; proj.tracks.erase (proj.tracks.begin() + i); proj.tracks.insert (proj.tracks.begin() + to, t);
        proj.sel = to;
        return done();
    }
    if (name == "select")
    {
        const int i = trackIndex (S (a["id"])); if (i < 0) return false;
        proj.sel = i; eng.sel.store (i); ++ver; return okv();
    }
    if (name == "track")
    {
        auto* t = track (a["id"]); if (! t) return false;
        if (! a["out"].isVoid() && S (a["out"]).isNotEmpty())
        {
            // Ausgang nur in eine Gruppe, und nie im Kreis
            auto* g = track (a["out"]);
            if (! g || g->inst != Inst::Group) return false;
            if (feeds (proj, g->id, t->id)) return false;
        }
        if (S (a["midiSrc"]).isNotEmpty() && S (a["midiSrc"]) != juce::String (t->id) && feeds (proj, t->id, S (a["midiSrc"]).toStdString())) return false;
        const auto sendTo = S (a["send"]["to"]).toStdString();
        if (! sendTo.empty())
        {
            // Send nur in einen FX-Kanal, und nie im Kreis
            auto* f = track (juce::String (sendTo));
            const bool has = std::any_of (t->sends.begin(), t->sends.end(), [&] (const Send& x) { return x.to == sendTo; });
            if (! f || f->inst != Inst::Fx || (! has && (t->sends.size() >= maxSends || feeds (proj, sendTo, t->id)))) return false;
        }
        if (! (bool) a["live"]) edit();      // live: Reglerbewegung, Undo nur am Anfang (gesture)
        if (! a["name"].isVoid()) t->name = S (a["name"]).substring (0, 60).toStdString();
        if (! a["colour"].isVoid()) t->colour = (int) a["colour"];
        if (! a["vol"].isVoid()) t->vol = juce::jlimit (0.0f, 1.0f, (float) D (a["vol"]));
        if (! a["pan"].isVoid()) t->pan = juce::jlimit (-1.0f, 1.0f, (float) D (a["pan"]));
        if (! a["sendA"].isVoid()) t->sendA = juce::jlimit (0.0f, 1.0f, (float) D (a["sendA"]));
        if (! a["sendB"].isVoid()) t->sendB = juce::jlimit (0.0f, 1.0f, (float) D (a["sendB"]));
        if (! sendTo.empty())
        {
            auto it = std::find_if (t->sends.begin(), t->sends.end(), [&] (const Send& x) { return x.to == sendTo; });
            if ((bool) a["send"]["off"])
            {
                if (it != t->sends.end()) t->sends.erase (it);
                dropTargets ("t:" + juce::String (t->id) + ".send." + juce::String (sendTo));
            }
            else
            {
                if (it == t->sends.end()) it = t->sends.insert (t->sends.end(), { sendTo, 0.5f });
                if (! a["send"]["level"].isVoid()) it->level = juce::jlimit (0.0f, 1.0f, (float) D (a["send"]["level"]));
                if ((bool) a["live"]) recordAuto ("t:" + juce::String (t->id) + ".send." + juce::String (sendTo), it->level);
            }
        }
        if (! a["mute"].isVoid()) t->mute = (bool) a["mute"];
        if (! a["solo"].isVoid()) t->solo = (bool) a["solo"];
        if (! a["arm"].isVoid()) t->arm = (bool) a["arm"] && ! isBus (t->inst) && t->frozen.empty();
        if (! a["input"].isVoid()) t->input = juce::jlimit (0, 255, (int) a["input"]);
        if (! a["inStereo"].isVoid()) t->inStereo = (bool) a["inStereo"];
        if (! a["monitor"].isVoid()) t->monitor = (bool) a["monitor"];
        if (! a["out"].isVoid()) t->out = S (a["out"]).toStdString();
        if (! a["midiCh"].isVoid()) t->midiCh = juce::jlimit (0, 16, (int) a["midiCh"]);
        if (! a["midiSrc"].isVoid()) t->midiSrc = S (a["midiSrc"]) == juce::String (t->id) ? std::string() : S (a["midiSrc"]).toStdString();
        if (! a["drum"].isVoid()) { const int k = (int) a["drum"]["i"]; if (k >= 0 && k < Drums::NumParams) t->drum[(size_t) k] = (float) D (a["drum"]["v"]); }
        if ((bool) a["live"])
        {
            const auto base = "t:" + juce::String (t->id) + ".";
            if (! a["vol"].isVoid()) recordAuto (base + "vol", t->vol);
            if (! a["pan"].isVoid()) recordAuto (base + "pan", (t->pan + 1) / 2);
            if (! a["sendA"].isVoid()) recordAuto (base + "sendA", t->sendA);
            if (! a["sendB"].isVoid()) recordAuto (base + "sendB", t->sendB);
            if (! a["drum"].isVoid()) recordAuto (base + "drum." + juce::String ((int) a["drum"]["i"]), (float) D (a["drum"]["v"]));
        }
        return done();
    }
    if (name == "gesture") { edit(); return okv(); }
    if (name == "bus")
    {
        const auto w = S (a["which"]);
        st::Bus* b = w == "a" ? &proj.busA : w == "b" ? &proj.busB : &proj.master;
        if (! (bool) a["live"]) edit();
        if (! a["vol"].isVoid()) { b->vol = juce::jlimit (0.0f, 1.0f, (float) D (a["vol"])); if ((bool) a["live"]) recordAuto (w == "a" || w == "b" ? w + ".vol" : juce::String ("m.vol"), b->vol); }
        return done();
    }
    if (name == "preset")
    {
        auto* t = track (a["id"]); if (! t) return false;
        const auto& ps = km::factoryPresets();
        const int i = (int) a["index"]; if (i < 0 || i >= (int) ps.size()) return false;
        edit(); t->genes = ps[(size_t) i].genes; t->preset = ps[(size_t) i].name; return done();
    }
    if (name == "gene")
    {
        auto* t = track (a["id"]); if (! t) return false;
        const auto key = S (a["key"]);
        for (int i = 0; i < km::NG; ++i)
            if (key == km::geneDefs()[(size_t) i].key)
            {
                if (! (bool) a["live"]) edit();
                t->genes[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) D (a["v"]));
                if ((bool) a["live"]) recordAuto ("t:" + juce::String (t->id) + ".gene." + key, t->genes[(size_t) i]);
                t->preset = t->preset.find (" *") == std::string::npos ? t->preset + " *" : t->preset;
                return done();
            }
        return false;
    }
    if (name == "setGenes")
    {
        auto* t = track (a["id"]); if (! t) return false;
        auto* arr = a["genes"].getArray(); if (! arr || arr->size() != km::NG) return false;
        edit();
        for (int i = 0; i < km::NG; ++i) t->genes[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) (double) (*arr)[i]);
        if (! a["name"].isVoid()) t->preset = S (a["name"]).toStdString();
        return done();
    }
    if (name == "openPlugin")
    {
        auto* r = rtFor (S (a["id"])); auto* t = track (a["id"]);
        if (! r || ! r->plug || ! t) return false;
        host.openEditor (r->plug.get(), juce::String (t->name)); return true;
    }
    if (name == "openView")
    {
        // e-Knopf: Fenster von Keimling, VST-Instrument (id) oder VST-Insert (target, slot) auf und wieder zu
        juce::AudioProcessor* p = nullptr; juce::String title;
        if (! a["slot"].isVoid())
        {
            p = fxPlugin (S (a["target"]), (int) a["slot"]);
            if (p) title = p->getName();
        }
        else if (auto* t = track (a["id"]))
        {
            auto* r = rtFor (S (a["id"]));
            p = r ? r->proc() : nullptr;
            title = juce::String (t->name);
            if (p && title != p->getName()) title << " - " << p->getName();
        }
        if (! p) return false;
        const bool wasOpen = host.isEditorOpen (p);
        if (wasOpen && ! (bool) a["keep"]) host.closeEditor (p); else host.openEditor (p, title);
        return true;
    }

    // ---- Clips ----
    if (name == "addClip")
    {
        auto* t = track (a["track"]); if (! t || t->inst == Inst::Audio || isBus (t->inst)) return false;
        edit();
        Clip c; c.id = newId().toStdString(); c.start = std::max (0.0, D (a["start"])); c.len = std::max (0.25, D (a["len"], 4));
        c.name = S (a["name"]).toStdString();
        if (auto* ns = a["notes"].getArray())
            for (auto& nv : *ns) if (auto* q = nv.getArray(); q && q->size() >= 4)
                c.notes.push_back ({ (double) (*q)[0], std::max (0.01, (double) (*q)[1]), juce::jlimit (0, 127, (int) (*q)[2]), (float) (double) (*q)[3] });
        const auto id = c.id;
        t->clips.push_back (std::move (c));
        changed();
        auto o = okv(); set (o, "id", juce::String (id)); return o;
    }
    if (name == "clip")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        edit();
        if (! a["start"].isVoid()) c->start = std::max (0.0, D (a["start"]));
        if (! a["len"].isVoid()) c->len = std::max (0.25, D (a["len"]));
        if (! a["name"].isVoid()) c->name = S (a["name"]).substring (0, 60).toStdString();
        if (! a["mute"].isVoid()) c->mute = (bool) a["mute"];
        if (! a["colour"].isVoid()) c->colour = (int) a["colour"];
        if (! a["toTrack"].isVoid() && S (a["toTrack"]) != juce::String (t->id))
            if (auto* t2 = track (a["toTrack"])) { Clip moved = *c; t->clips.erase (t->clips.begin() + (c - t->clips.data())); t2->clips.push_back (std::move (moved)); }
        return done();
    }
    if (name == "delClip")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        edit(); t->clips.erase (t->clips.begin() + (c - t->clips.data())); return done();
    }
    if (name == "dupClip")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        edit();
        Clip d = *c; d.id = newId().toStdString(); d.start = a["start"].isVoid() ? c->start + c->len : std::max (0.0, D (a["start"]));
        Track* dest = a["toTrack"].isVoid() ? t : track (a["toTrack"]);
        if (! dest) dest = t;
        const auto id = d.id;
        dest->clips.push_back (std::move (d));
        changed();
        auto o = okv(); set (o, "id", juce::String (id)); return o;
    }
    if (name == "clipOps") return clipOps (a);

    // ---- Audio-Dateien ----
    if (name == "importAudio")
    {
        const juce::File f (S (a["path"]));
        if (! f.existsAsFile()) return false;
        importAudio (f, f.getFileNameWithoutExtension(), false, S (a["track"]), D (a["start"]));
        return true;
    }
    if (name == "chooseAudio")
    {
        chooser = std::make_unique<juce::FileChooser> ("Audio importieren", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a;*.wma");
        using F = juce::FileBrowserComponent;
        chooser->launchAsync (F::openMode | F::canSelectFiles | F::canSelectMultipleItems, [this, id = S (a["track"]), start = D (a["start"])] (const juce::FileChooser& c)
        {
            const auto files = c.getResults();
            for (auto& f : files) importAudio (f, f.getFileNameWithoutExtension(), false, files.size() == 1 ? id : juce::String(), start);
        });
        return true;
    }
    if (name == "audioUp")        // Datei, die in die Oberfläche gezogen wurde: in Teilen {id, data, last, name, track, start}
    {
        const auto id = S (a["id"]);
        if (id.isEmpty() || uploads.size() > 32) return false;
        auto& tmp = uploads[id];
        if (! tmp) tmp = std::make_unique<juce::TemporaryFile> (juce::File::createLegalFileName (S (a["name"])).fromLastOccurrenceOf (".", true, false).substring (0, 8));
        juce::MemoryOutputStream mo;
        bool ok = juce::Base64::convertFromBase64 (mo, S (a["data"]));
        ok = ok && tmp->getFile().appendData (mo.getData(), mo.getDataSize());
        if (ok && (bool) a["last"])
        {
            const auto copy = tmp->getFile().getSiblingFile (juce::Uuid().toDashedString() + tmp->getFile().getFileExtension());
            ok = tmp->getFile().moveFileTo (copy);
            if (ok) importAudio (copy, S (a["name"]).upToLastOccurrenceOf (".", false, false), true, S (a["track"]), D (a["start"]));
        }
        if (! ok || (bool) a["last"]) uploads.erase (id);
        return ok;
    }
    if (name == "peaks")
    {
        const auto file = S (a["file"]).toStdString();
        auto o = obj();
        if (! audioFile (file).existsAsFile()) { set (o, "missing", true); return o; }
        const auto mb = pool.peaks (file);
        if (mb.getSize() > 0) { set (o, "rate", AudioPool::peaksPerSecond); set (o, "data", juce::Base64::toBase64 (mb.getData(), mb.getSize())); }
        return o;
    }
    if (name == "splitClip")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        if (D (a["at"]) <= c->start + 0.01 || D (a["at"]) >= c->start + c->len - 0.01) return false;
        edit(); t->clips.push_back (cutClip (*c, D (a["at"]), proj.bpm)); return done();
    }
    if (name == "notes")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        if (! (bool) a["live"]) edit();
        c->notes.clear();
        if (auto* ns = a["notes"].getArray())
            for (auto& nv : *ns) if (auto* q = nv.getArray(); q && q->size() >= 4)
                c->notes.push_back ({ (double) (*q)[0],      // negativ: vor dem Clip-Anfang verborgen (linker Rand gekürzt)
                                       std::max (0.01, (double) (*q)[1]), juce::jlimit (0, 127, (int) (*q)[2]),
                                      juce::jlimit (0.0f, 1.0f, (float) (double) (*q)[3]), q->size() > 4 ? juce::jlimit (0, 16, (int) (*q)[4]) : 0 });
        markHand (*t, *c);
        return done();
    }
    if (name == "quantize")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        const double g = juce::jlimit (0.0625, 4.0, D (a["grid"], 0.25)), str = juce::jlimit (0.0, 1.0, D (a["strength"], 1));
        edit();
        for (auto& n : c->notes) { const double q = std::round (n.t / g) * g; n.t += (q - n.t) * str; }
        markHand (*t, *c);
        return done();
    }
    if (name == "keimWrite")      // alle Takte wieder vom Keimling, auch von Hand bearbeitete
    {
        if (! keimling (S (a["id"]))) return false;
        editTag = {}; chordsEdited (S (a["id"]), true); return okv();
    }
    if (name == "keimParts")      // Bass, Pad, Arpeggio stumm oder solo: {id[, part, solo, on]}; Antwort: 3x stumm, 3x solo
    {
        auto* k = keimling (S (a["id"])); if (! k) return false;
        static const char* const ids[] = { "muteBass", "mutePad", "muteArp", "soloBass", "soloPad", "soloArp" };
        if (! a["part"].isVoid())
            if (auto* p = k->params.getParameter (ids[juce::jlimit (0, 2, (int) a["part"]) + ((bool) a["solo"] ? 3 : 0)]))
            { p->beginChangeGesture(); p->setValueNotifyingHost ((bool) a["on"] ? 1.0f : 0.0f); p->endChangeGesture(); }
        juce::Array<var> r;
        for (auto* i : ids) { auto* p = k->params.getParameter (i); if (! p) return false; r.add (p->getValue() > 0.5f); }
        return r;
    }
    if (name == "keimChords")     // Tonart, Skala und Takte, die in dieser Keimling-Spur gerade gelten
    {
        auto* k = keimling (S (a["id"])); if (! k) return false;
        const auto h = k->command ("h.state", {});
        const auto& ps = k->params;
        auto gene = [&] (int i, int n) { auto* p = ps.getRawParameterValue (km::harmonyId (i)); return p ? juce::jlimit (0, n - 1, (int) (p->load() * (float) n)) : 0; };
        auto o = obj(); set (o, "key", gene (keimling::gene::Key, 12)); set (o, "scale", gene (keimling::gene::Scale, 7)); set (o, "bars", h["loopBars"]);
        return o;
    }
    if (name == "chords")
    {
        if (! a["bars"].isVoid() && ((int) a["bars"] < 1 || (int) a["bars"] > 128)) return false;
        if (S (a["track"]).isNotEmpty()) return trackChords (a);
        edit(); generateChords (a); return done();
    }

    // ---- Effekte ----
    if (name == "addFx")
    {
        auto* list = fxList (S (a["target"])); if (! list || (int) list->size() >= maxInserts) return false;
        FxSlot s;
        if (! slotFor (S (a["kind"]), S (a["pluginId"]), s)) return false;
        edit();
        const int at = a["at"].isVoid() ? (int) list->size() : juce::jlimit (0, (int) list->size(), (int) a["at"]);
        list->insert (list->begin() + at, s);
        return done();
    }
    if (name == "fxKey")          // Sidechain: der Kompressor hört auf eine andere Spur
    {
        const auto target = S (a["target"]), key = S (a["key"]);
        auto* list = fxList (target); const int slot = (int) a["slot"];
        if (! list || slot < 0 || slot >= (int) list->size() || (*list)[(size_t) slot].kind != "comp") return false;
        if (key.isNotEmpty() && (! track (key) || (target.startsWith ("t:") && feeds (proj, target.substring (2).toStdString(), key.toStdString())))) return false;
        edit(); (*list)[(size_t) slot].key = key.toStdString(); return done();
    }
    if (name == "delFx" || name == "moveFx" || name == "fxBypass" || name == "fxParam" || name == "openFx")
    {
        const auto target = S (a["target"]);
        auto* list = fxList (target); if (! list) return false;
        const int slot = (int) a["slot"];
        if (slot < 0 || slot >= (int) list->size()) return false;
        if (name == "openFx")
        {
            auto* p = fxPlugin (target, slot); if (! p) return false;
            host.openEditor (p, juce::String ((*list)[(size_t) slot].pluginName)); return true;
        }
        if (name == "fxParam")
        {
            auto& s = (*list)[(size_t) slot];
            const int k = (int) a["i"];
            if (k < 0 || k >= (int) s.params.size()) return false;
            if (! (bool) a["live"]) edit();
            s.params[(size_t) k] = (float) D (a["v"]);
            if ((bool) a["live"])
                if (auto* type = findFxType (s.kind))
                {
                    const auto& pd = type->params[(size_t) k];
                    float n = pd.log && pd.min > 0 ? std::log (s.params[(size_t) k] / pd.min) / std::log (pd.max / pd.min) : (s.params[(size_t) k] - pd.min) / (pd.max - pd.min);
                    recordAuto (target + ".fx" + juce::String (slot) + ".p" + juce::String (k), juce::jlimit (0.0f, 1.0f, n));
                }
            return done();
        }
        if (name == "delFx") { if (target.startsWith ("t:")) captureTrack ((size_t) trackIndex (target.substring (2))); else captureStates(); }
        edit();
        if (name == "delFx")
        {
            list->erase (list->begin() + slot);
            remapFx (target, [slot] (int s) { return s == slot ? -1 : s > slot ? s - 1 : s; });
        }
        else if (name == "fxBypass") (*list)[(size_t) slot].bypass = (bool) a["on"];
        else
        {
            const int to = juce::jlimit (0, (int) list->size() - 1, (int) a["to"]);
            auto s = (*list)[(size_t) slot]; list->erase (list->begin() + slot); list->insert (list->begin() + to, s);
            remapFx (target, [slot, to] (int x) { return x == slot ? to : slot < to && x > slot && x <= to ? x - 1 : slot > to && x >= to && x < slot ? x + 1 : x; });
        }
        return done();
    }

    // ---- MIDI ----
    if (name == "learn") { learnTarget = S (a["target"]); eng.learnArmed.store (learnTarget.isNotEmpty()); ++ver; return okv(); }
    if (name == "unlearn")
    {
        const auto tgt = S (a["target"]).toStdString();
        edit();
        proj.maps.erase (std::remove_if (proj.maps.begin(), proj.maps.end(), [&] (const MidiMap& m) { return m.target == tgt; }), proj.maps.end());
        return done();
    }
    if (name == "macro")
    {
        const int i = (int) a["i"]; if (i < 0 || i >= numMacros) return false;
        edit(); proj.macros[(size_t) i] = S (a["target"]).toStdString(); return done();
    }

    // ---- Parameter von Plugins und Keimling (als Regler, lernbar, automatisierbar) ----
    if (name == "pluginParams")
    {
        auto* p = paramOwner (a); if (! p) return false;
        juce::Array<var> out;
        auto& ps = p->getParameters();
        for (int i = 0; i < ps.size() && i < 256; ++i)
        {
            auto o = obj(); set (o, "i", i); set (o, "name", ps[i]->getName (40)); set (o, "v", std::round (ps[i]->getValue() * 1000) / 1000);
            set (o, "def", ps[i]->getDefaultValue()); set (o, "text", ps[i]->getCurrentValueAsText());
            out.add (o);
        }
        return out;
    }
    if (name == "pluginParam")
    {
        auto* p = paramOwner (a); if (! p) return false;
        auto& ps = p->getParameters();
        const int i = (int) a["i"]; if (i < 0 || i >= ps.size()) return false;
        const float v = juce::jlimit (0.0f, 1.0f, (float) D (a["v"]));
        ps[i]->setValueNotifyingHost (v);
        const auto addr = a["slot"].isVoid() ? "t:" + S (a["id"]) + ".pp." + juce::String (i)
                                             : S (a["target"]) + ".fx" + juce::String ((int) a["slot"]) + ".pp." + juce::String (i);
        recordAuto (addr, v);
        auto o = okv(); set (o, "text", ps[i]->getCurrentValueAsText()); return o;
    }

    // ---- Automation ----
    if (name == "autoWrite") { autoWrite = (bool) a["on"]; return okv(); }
    if (name == "autoSet")      // Kurve anlegen oder ganz ersetzen: {target, pts: [[Viertel, 0..1], ...], on}
    {
        const auto tgt = S (a["target"]);
        if (! tgt.containsChar ('.')) return false;
        if (tgt.startsWith ("t:") && ! track (tgt.substring (2).upToFirstOccurrenceOf (".", false, false))) return false;
        edit();
        AutoLane* lane = nullptr;
        for (auto& l : proj.autom) if (l.target == tgt.toStdString()) lane = &l;
        if (! lane) { proj.autom.push_back ({ tgt.toStdString(), true, {} }); lane = &proj.autom.back(); }
        if (! a["on"].isVoid()) lane->on = (bool) a["on"];
        if (auto* pts = a["pts"].getArray())
        {
            lane->pts.clear();
            for (auto& x : *pts)
                if (auto* q = x.getArray(); q && q->size() >= 2)
                    lane->pts.push_back ({ std::max (0.0, (double) (*q)[0]), juce::jlimit (0.0f, 1.0f, (float) (double) (*q)[1]) });
            std::stable_sort (lane->pts.begin(), lane->pts.end(), [] (auto& x, auto& y) { return x.first < y.first; });
        }
        autoApplied.erase (tgt);
        return done();
    }
    if (name == "autoRemove") 
    {
        const auto tgt = S (a["target"]).toStdString();
        edit();
        proj.autom.erase (std::remove_if (proj.autom.begin(), proj.autom.end(), [&] (const AutoLane& l) { return l.target == tgt; }), proj.autom.end());
        return done();
    }
    if (name == "autoDel" || name == "autoToggle")
    {
        const int i = (int) a["i"]; if (i < 0 || i >= (int) proj.autom.size()) return false;
        edit();
        if (name == "autoDel") proj.autom.erase (proj.autom.begin() + i);
        else proj.autom[(size_t) i].on = ! proj.autom[(size_t) i].on;
        return done();
    }

    // ---- Audio-Export (WAV) ----
    if (name == "exportAudio")
    {
        if (exporting) return false;
        exportFrom = a["from"].isVoid() ? proj.loopStart : std::max (0.0, D (a["from"]));
        exportTo = a["to"].isVoid() ? proj.loopEnd : D (a["to"]);
        if (exportTo <= exportFrom + 0.01) return false;
        auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Keimling").getChildFile ("Exporte");
        dir.createDirectory();
        const auto safe = juce::File::createLegalFileName (juce::String (proj.name));
        exportFile = dir.getNonexistentChildFile (safe + "_" + juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M"), ".wav");
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (exportFile);
        if (! static_cast<juce::FileOutputStream*> (os.get())->openedOk()) { lastError = "Datei kann nicht geschrieben werden"; return false; }
        juce::WavAudioFormat wav;
        exportWriter = wav.createWriterFor (os, juce::AudioFormatWriterOptions {}.withSampleRate (eng.sampleRate()).withNumChannels (2).withBitsPerSample (24));
        if (! exportWriter) { lastError = "WAV kann nicht erzeugt werden"; return false; }
        { float l[16], r[16]; while (eng.readExport (l, r, 16) > 0) {} }
        exportLoopWas = proj.loop;
        eng.loopOn.store (false);
        eng.exportDone.store (false);
        eng.seekTo.store (exportFrom);
        eng.exportEnd.store (exportTo);
        exporting = true; exportWait = 1;            // startet, sobald die Audio-Dateien am Anfang geladen sind
        auto o = okv(); set (o, "file", exportFile.getFullPathName()); return o;
    }
    if (name == "exportCancel")
    {
        if (! exporting) return okv();
        eng.capture.store (false); eng.exportEnd.store (-1); eng.playing.store (false);
        exportWriter.reset(); exportFile.deleteFile(); exporting = false; exportFile = juce::File();
        proj.loop = exportLoopWas; eng.loopOn.store (proj.loop);
        return okv();
    }
    if (name == "audioSettings") { if (showAudioSettings) { showAudioSettings(); return true; } return false; }
    if (name == "reveal") { if (exportFile.existsAsFile()) exportFile.revealToUser(); return true; }

    // ---- Plugins ----
    if (name == "scan")
    {
        juce::StringArray extra;
        if (auto* arr = a["folders"].getArray()) for (auto& f : *arr) extra.add (f.toString());
        host.startScan (extra); return true;
    }
    if (name == "addPluginFile") { host.addFile (juce::File (S (a["path"]))); return host.listVar(); }

    return var();
}

