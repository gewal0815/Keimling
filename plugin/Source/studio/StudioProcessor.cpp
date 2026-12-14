#include "StudioProcessor.h"
#include "../Presets.h"
#include <keimling/Arranger.h>
#include <keimling/seed/Seed.h>
#include <algorithm>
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
    addDemoContent();
    sync();
    startTimerHz (60);
}

StudioProcessor::~StudioProcessor()
{
    stopTimer();
    host.closeAll();
    const juce::ScopedLock l (eng.lock);
    eng.tracks.clear();
}

bool StudioProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    auto o = l.getMainOutputChannelSet();
    return o == juce::AudioChannelSet::stereo() || o == juce::AudioChannelSet::mono();
}

void StudioProcessor::prepareToPlay (double sr, int block)
{
    lastSr = sr; lastBlock = block; prepared = true;
    uiMidi.reset (sr);
    eng.prepare (sr, block);
    for (auto* c : { &eng.busA, &eng.busB, &eng.master }) for (auto& f : c->fx) f->prepare (sr, eng.blockSize());
}

void StudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    for (int i = 0; i < numMacros; ++i)
    {
        const float v = macroParams[(size_t) i]->load();
        if (v != macroLast[(size_t) i]) { macroLast[(size_t) i] = v; eng.push ({ Engine::Macro, i, 0, 0, v }); }
    }
    uiMidi.removeNextBlockOfMessages (midi, buffer.getNumSamples());
    eng.process (buffer, midi, getPlayHead());
    midi.clear();
}

// ======================================================================
// Modell -> Laufzeit
// ======================================================================
namespace
{
std::unique_ptr<FxRT> makeFxRT (const FxSlot& s, PluginHost& host, double sr, int block, juce::String& err)
{
    auto r = std::make_unique<FxRT>();
    r->kind = s.kind;
    if (s.kind == "plugin")
    {
        r->pluginXml = s.pluginXml;
        r->plug = host.create (s.pluginXml, sr, block, err);
        if (r->plug) PluginHost::restoreState (*r->plug, s.pluginState);
    }
    else r->fx = createFx (s.kind);
    r->prepare (sr, block);
    return r;
}

bool sameFx (const FxRT& r, const FxSlot& s) { return r.kind == s.kind && r.pluginXml == (s.kind == "plugin" ? s.pluginXml : std::string()); }

// Plan für eine Insert-Kette: vorhandene Effekte weiterverwenden, fehlende neu anlegen (ohne Sperre)
struct FxPlan { std::vector<int> reuse; std::vector<std::unique_ptr<FxRT>> fresh; };
FxPlan planFx (const ChannelRT& c, const std::vector<FxSlot>& want, PluginHost& host, double sr, int block, juce::String& err)
{
    FxPlan p;
    std::vector<bool> used (c.fx.size(), false);
    for (auto& s : want)
    {
        int found = -1;
        for (size_t j = 0; j < c.fx.size(); ++j)
            if (! used[j] && sameFx (*c.fx[j], s)) { found = (int) j; used[j] = true; break; }
        p.reuse.push_back (found);
        p.fresh.push_back (found < 0 ? makeFxRT (s, host, sr, block, err) : nullptr);
    }
    return p;
}
// unter Sperre: neue Kette zusammensetzen, Reste in den Abfall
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
        for (auto& n : c.notes) { mix (n.t); mix (n.len); mix (n.pitch); mix (n.vel); }
    }
    return h;
}
} // namespace

void StudioProcessor::sync()
{
    const double sr = eng.sampleRate();
    const int block = eng.blockSize();
    juce::String err;

    // 1) ohne Sperre: Laufzeitobjekte zuordnen oder neu anlegen
    std::map<std::string, std::unique_ptr<TrackRT>> old;
    for (auto& r : rts) old[r->id] = std::move (r);
    rts.clear();
    std::vector<std::unique_ptr<TrackRT>> next;
    std::vector<FxPlan> plans;
    for (auto& t : proj.tracks)
    {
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
                if (r->plug) PluginHost::restoreState (*r->plug, t.pluginState);
            }
            r->prepare (sr, block);
            r->synth.setPatch (t.genes);
        }
        plans.push_back (planFx (*r, t.fx, host, sr, block, err));
        next.push_back (std::move (r));
    }
    FxPlan pa = planFx (eng.busA, proj.busA.fx, host, sr, block, err);
    FxPlan pb = planFx (eng.busB, proj.busB.fx, host, sr, block, err);
    FxPlan pm = planFx (eng.master, proj.master.fx, host, sr, block, err);

    std::vector<std::shared_ptr<const EventList>> events;
    std::vector<bool> evChanged;
    for (auto& t : proj.tracks)
    {
        const size_t sg = clipSig (t);
        const bool ch = clipSigs[t.id] != sg;
        clipSigs[t.id] = sg;
        evChanged.push_back (ch);
        events.push_back (ch ? buildEvents (t) : nullptr);
    }

    // 2) unter Sperre: austauschen
    std::vector<std::unique_ptr<FxRT>> trash;
    {
        const juce::ScopedLock l (eng.lock);
        for (size_t i = 0; i < next.size(); ++i)
        {
            auto& r = *next[i];
            applyFx (r, plans[i], trash);
            if (evChanged[i] || ! r.events) r.events = events[i] ? events[i] : buildEvents (proj.tracks[i]);
            if (r.inst == Inst::Synth) r.synth.setPatch (proj.tracks[i].genes);
        }
        applyFx (eng.busA, pa, trash); applyFx (eng.busB, pb, trash); applyFx (eng.master, pm, trash);
        eng.tracks.clear();
        for (auto& r : next) eng.tracks.push_back (r.get());
    }
    rts = std::move (next);

    // 3) entfernte Plugins: Fenster schließen, dann freigeben (nach der Sperre)
    for (auto& f : trash) if (f->plug) host.closeEditor (f->plug.get());
    for (auto& o : old) if (o.second && o.second->plug) host.closeEditor (o.second->plug.get());
    trash.clear(); old.clear();

    // 4) Werte (atomar)
    for (size_t i = 0; i < rts.size(); ++i)
    {
        auto& t = proj.tracks[i]; auto& r = *rts[i];
        r.vol.store (t.vol); r.pan.store (t.pan); r.sendA.store (t.sendA); r.sendB.store (t.sendB);
        r.mute.store (t.mute); r.solo.store (t.solo); r.midiCh.store (t.midiCh); r.arm.store (t.arm);
        for (int k = 0; k < Drums::NumParams; ++k) r.drums.p[(size_t) k].store (t.drum[(size_t) k]);
        setFxValues (r, t.fx);
    }
    eng.busA.vol.store (proj.busA.vol); eng.busB.vol.store (proj.busB.vol); eng.master.vol.store (proj.master.vol);
    setFxValues (eng.busA, proj.busA.fx); setFxValues (eng.busB, proj.busB.fx); setFxValues (eng.master, proj.master.fx);
    if (! eng.hostDriving.load()) eng.bpm.store (proj.bpm);
    eng.loopStart.store (proj.loopStart); eng.loopEnd.store (proj.loopEnd); eng.loopOn.store (proj.loop);
    eng.metronome.store (proj.metronome);
    proj.sel = juce::jlimit (0, std::max (0, (int) proj.tracks.size() - 1), proj.sel);
    eng.sel.store (proj.tracks.empty() ? -1 : proj.sel);
    rebuildCcMap();
    if (err.isNotEmpty()) lastError = err;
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
void StudioProcessor::captureStates()
{
    for (size_t i = 0; i < rts.size() && i < proj.tracks.size(); ++i)
    {
        if (rts[i]->plug) proj.tracks[i].pluginState = PluginHost::stateOf (*rts[i]->plug).toStdString();
        for (size_t k = 0; k < rts[i]->fx.size() && k < proj.tracks[i].fx.size(); ++k)
            if (rts[i]->fx[k]->plug) proj.tracks[i].fx[k].pluginState = PluginHost::stateOf (*rts[i]->fx[k]->plug).toStdString();
    }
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
    proj = std::move (p);
    changed();
    return true;
}

void StudioProcessor::pushUndo()
{
    undoStack.push_back (juce::JSON::toString (toVar (proj), true));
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
juce::AudioPluginInstance* StudioProcessor::fxPlugin (const juce::String& target, int slot)
{
    ChannelRT* c = target == "a" ? &eng.busA : target == "b" ? &eng.busB : target == "m" ? &eng.master
                 : target.startsWith ("t:") ? (ChannelRT*) rtFor (target.substring (2)) : nullptr;
    if (! c || slot < 0 || slot >= (int) c->fx.size()) return nullptr;
    return c->fx[(size_t) slot]->plug.get();
}

// Ziel-Adressen für MIDI-Lernen und Makros, Wert 0..1
bool StudioProcessor::applyTarget (const juce::String& addr, float v)
{
    v = juce::jlimit (0.0f, 1.0f, v);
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
    if (t && (rest == "mute" || rest == "solo" || rest == "arm"))
    {
        if (! rising) return false;
        bool& f = rest == "mute" ? t->mute : rest == "solo" ? t->solo : t->arm;
        f = ! f;
        (rest == "mute" ? ch->mute : rest == "solo" ? ch->solo : static_cast<TrackRT*> (ch)->arm).store (f);
        ++ver; return true;
    }
    if (t && rest.startsWith ("gene."))
    {
        const auto key = rest.substring (5);
        for (int i = 0; i < km::NG; ++i)
            if (key == km::geneDefs()[(size_t) i].key)
            {
                t->genes[(size_t) i] = v;
                auto* r = static_cast<TrackRT*> (ch);
                const juce::ScopedLock l (eng.lock);
                r->synth.setPatch (t->genes);
                note (v); return true;
            }
        return false;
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
void StudioProcessor::finishRecording()
{
    if (recBuf.empty()) return;
    edit();
    const double now = eng.position.load();
    for (auto& [id, notes] : recBuf)
    {
        auto* t = track (juce::String (id));
        if (! t || notes.empty()) continue;
        double lo = 1e9, hi = 0;
        for (auto& n : notes)
        {
            if (n.off < 0) n.off = std::max (n.on + 0.25, now);
            if (n.off < n.on) n.off = n.on + 0.25;    // Cycle-Sprung während der Note
            lo = std::min (lo, n.on); hi = std::max (hi, n.off);
        }
        Clip c;
        c.id = newId().toStdString(); c.name = "Aufnahme";
        c.start = std::floor (lo / 4) * 4; c.len = std::max (4.0, std::ceil (hi / 4) * 4 - c.start);
        for (auto& n : notes) c.notes.push_back ({ n.on - c.start, n.off - n.on, n.pitch, n.vel });
        t->clips.push_back (std::move (c));
    }
    recBuf.clear();
    changed();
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
                    if (t.inst == Inst::Synth && m.b < (int) ps.size())
                    {
                        t.genes = ps[(size_t) m.b].genes; t.preset = ps[(size_t) m.b].name;
                        const juce::ScopedLock l (eng.lock);
                        rts[(size_t) m.a]->synth.setPatch (t.genes);
                        ++ver;
                    }
                }
                break;
            case Engine::RecNote:
                if (m.a >= 0 && m.a < (int) proj.tracks.size())
                {
                    auto& list = recBuf[proj.tracks[(size_t) m.a].id];
                    if (m.v > 0) list.push_back ({ m.beat, -1, m.b, m.v });
                    else
                        for (auto it = list.rbegin(); it != list.rend(); ++it)
                            if (it->pitch == m.b && it->off < 0) { it->off = m.beat; break; }
                }
                break;
            default: ++ver; break;
        }
    }

    const bool recActive = eng.recording.load() && (eng.playing.load() || eng.hostDriving.load());
    if (recWasActive && ! recActive) finishRecording();
    recWasActive = recActive;
}

juce::var StudioProcessor::tickVar()
{
    auto o = obj();
    set (o, "v", ver.load());
    set (o, "b", std::round (eng.position.load() * 1000.0) / 1000.0);
    set (o, "p", eng.playing.load() || eng.hostDriving.load());
    set (o, "r", eng.recording.load());
    set (o, "h", eng.hostDriving.load());
    set (o, "bpm", std::round (eng.bpm.load() * 100.0) / 100.0);
    auto mtr = [] (ChannelRT& c)
    {
        juce::Array<var> a { std::round (meterDb (c.peakL.exchange (0)) * 10) / 10, std::round (meterDb (c.peakR.exchange (0)) * 10) / 10 };
        return var (a);
    };
    juce::Array<var> ms; for (auto& r : rts) ms.add (mtr (*r));
    set (o, "m", ms);
    set (o, "ma", mtr (eng.busA)); set (o, "mb", mtr (eng.busB)); set (o, "mm", mtr (eng.master));
    set (o, "learn", learnTarget);
    auto sc = obj(); set (sc, "on", host.isScanning()); set (sc, "prog", host.scanProgress()); set (sc, "cur", host.scanCurrent());
    set (o, "scan", sc);
    if (! changedVals.empty())
    {
        auto cv = obj();
        for (auto& [k, x] : changedVals) set (cv, k.toRawUTF8(), x);
        set (o, "vals", cv);
        changedVals.clear();
    }
    if (lastError.isNotEmpty()) { set (o, "err", lastError); lastError = {}; }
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
    const auto arr = keimling::Arranger::generate (g, s);
    const double start = std::max (0.0, D (a["start"], 0));
    const double len = arr.loopLengthBeats();

    const char* names[3] = { "Bass", "Akkorde", "Arpeggio" };
    const char* presets[3] = { "Zupf-Bass", "Warmes Pad", "Arp-Pluck" };
    const int colours[3] = { 2, 5, 8 };
    for (int part = 0; part < 3; ++part)
    {
        Track* t = nullptr;
        for (auto& x : proj.tracks) if (x.name == names[part] && x.inst == Inst::Synth) t = &x;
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

void StudioProcessor::addDemoContent()
{
    proj.name = "Neues Projekt";
    proj.bpm = 110; proj.loopStart = 0; proj.loopEnd = 32;
    auto drums = makeTrack (Inst::Drums, "Drums", 0);
    Clip c; c.id = newId().toStdString(); c.name = "Beat"; c.start = 0; c.len = 32;
    for (int bar = 0; bar < 8; ++bar)
        for (int s16 = 0; s16 < 16; ++s16)
        {
            const double t = bar * 4 + s16 * 0.25;
            if (s16 == 0 || s16 == 8 || (s16 == 10 && bar % 2)) c.notes.push_back ({ t, 0.25, 36, 0.95f });
            if (s16 == 4 || s16 == 12) c.notes.push_back ({ t, 0.25, 38, 0.85f });
            if (s16 % 2 == 0) c.notes.push_back ({ t, 0.25, 42, s16 % 4 == 0 ? 0.6f : 0.4f });
        }
    drums.clips.push_back (c);
    drums.sendA = 0.1f;
    proj.tracks.push_back (drums);
    juce::DynamicObject::Ptr a = new juce::DynamicObject();
    a->setProperty ("bars", 8); a->setProperty ("key", 9); a->setProperty ("scale", 1); a->setProperty ("seed", 7);
    generateChords (var (a.get()));
    proj.sel = 1;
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
    set (o, "standalone", juce::JUCEApplicationBase::isStandaloneApp());
    return o;
}

juce::var StudioProcessor::command (const juce::String& name, const juce::var& a)
{
    auto okv = [this] { auto o = obj(); set (o, "v", ver.load()); return o; };
    auto done = [&] { changed(); return okv(); };

    // ---- lesen ----
    if (name == "meta") return meta();
    if (name == "project") { auto v = toVar (proj); set (v, "v", ver.load()); set (v, "undo", (int) undoStack.size()); set (v, "redo", (int) redoStack.size()); return v; }
    if (name == "tick") return tickVar();
    if (name == "plugins") return host.listVar();

    // ---- Datei ----
    if (name == "new") { edit(); host.closeAll(); proj = makeDefaultProject(); if ((bool) a["demo"]) addDemoContent(); return done(); }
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
        to.push_back (juce::JSON::toString (toVar (proj), true));
        Project p;
        if (fromVar (juce::JSON::parse (from.back()), p)) { proj = std::move (p); }
        from.pop_back();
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
    if (name == "rec") { eng.recording.store (! eng.recording.load()); if (eng.recording.load()) eng.playing.store (true); return okv(); }
    if (name == "seek") { eng.seekTo.store (std::max (0.0, D (a["beat"]))); return okv(); }
    if (name == "transport")
    {
        edit();
        if (! a["bpm"].isVoid()) proj.bpm = juce::jlimit (20.0, 300.0, D (a["bpm"]));
        if (! a["loop"].isVoid()) proj.loop = (bool) a["loop"];
        if (! a["loopStart"].isVoid()) proj.loopStart = std::max (0.0, D (a["loopStart"]));
        if (! a["loopEnd"].isVoid()) proj.loopEnd = std::max (proj.loopStart + 0.25, D (a["loopEnd"]));
        if (! a["metronome"].isVoid()) proj.metronome = (bool) a["metronome"];
        if (! a["snap"].isVoid()) proj.snap = juce::jlimit (0.0625, 16.0, D (a["snap"]));
        if (! a["bars"].isVoid()) proj.bars = juce::jlimit (4, 512, (int) D (a["bars"]));
        return done();
    }

    // ---- Spuren ----
    if (name == "addTrack")
    {
        if ((int) proj.tracks.size() >= maxTracks) return false;
        edit();
        const auto kind = S (a["inst"]);
        const Inst inst = kind == "drums" ? Inst::Drums : kind == "plugin" ? Inst::Plugin : Inst::Synth;
        auto t = makeTrack (inst, S (a["name"]).isNotEmpty() ? S (a["name"]).toStdString()
                                  : (inst == Inst::Drums ? "Drums" : inst == Inst::Plugin ? "Plugin" : "Keimling"),
                            (int) proj.tracks.size() % kColours);
        if (inst == Inst::Plugin)
        {
            t.pluginXml = host.descriptionXml (S (a["pluginId"])).toStdString();
            if (t.pluginXml.empty()) { undoStack.pop_back(); return false; }
            if (auto x = juce::parseXML (t.pluginXml)) { juce::PluginDescription d; d.loadFromXml (*x); t.pluginName = d.name.toStdString(); t.name = t.pluginName; }
        }
        const int at = a["at"].isVoid() ? (int) proj.tracks.size() : juce::jlimit (0, (int) proj.tracks.size(), (int) a["at"]);
        const auto id = t.id;
        proj.tracks.insert (proj.tracks.begin() + at, std::move (t));
        proj.sel = at;
        changed();
        auto o = okv(); set (o, "id", juce::String (id)); return o;
    }
    if (name == "delTrack")
    {
        const int i = trackIndex (S (a["id"])); if (i < 0) return false;
        edit(); proj.tracks.erase (proj.tracks.begin() + i); return done();
    }
    if (name == "dupTrack")
    {
        auto* t = track (a["id"]); if (! t || (int) proj.tracks.size() >= maxTracks) return false;
        edit(); captureStates();
        Track c = *t; c.id = newId().toStdString(); c.name += " Kopie";
        for (auto& cl : c.clips) cl.id = newId().toStdString();
        const int i = trackIndex (S (a["id"]));
        proj.tracks.insert (proj.tracks.begin() + i + 1, std::move (c));
        return done();
    }
    if (name == "moveTrack")
    {
        const int i = trackIndex (S (a["id"])); if (i < 0) return false;
        const int to = juce::jlimit (0, (int) proj.tracks.size() - 1, (int) a["to"]);
        edit(); auto t = proj.tracks[(size_t) i]; proj.tracks.erase (proj.tracks.begin() + i); proj.tracks.insert (proj.tracks.begin() + to, t);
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
        if (! (bool) a["live"]) edit();      // live: Reglerbewegung, Undo nur am Anfang (gesture)
        if (! a["name"].isVoid()) t->name = S (a["name"]).substring (0, 60).toStdString();
        if (! a["colour"].isVoid()) t->colour = (int) a["colour"];
        if (! a["vol"].isVoid()) t->vol = juce::jlimit (0.0f, 1.0f, (float) D (a["vol"]));
        if (! a["pan"].isVoid()) t->pan = juce::jlimit (-1.0f, 1.0f, (float) D (a["pan"]));
        if (! a["sendA"].isVoid()) t->sendA = juce::jlimit (0.0f, 1.0f, (float) D (a["sendA"]));
        if (! a["sendB"].isVoid()) t->sendB = juce::jlimit (0.0f, 1.0f, (float) D (a["sendB"]));
        if (! a["mute"].isVoid()) t->mute = (bool) a["mute"];
        if (! a["solo"].isVoid()) t->solo = (bool) a["solo"];
        if (! a["arm"].isVoid()) t->arm = (bool) a["arm"];
        if (! a["midiCh"].isVoid()) t->midiCh = juce::jlimit (0, 16, (int) a["midiCh"]);
        if (! a["drum"].isVoid()) { const int k = (int) a["drum"]["i"]; if (k >= 0 && k < Drums::NumParams) t->drum[(size_t) k] = (float) D (a["drum"]["v"]); }
        return done();
    }
    if (name == "gesture") { edit(); return okv(); }
    if (name == "bus")
    {
        const auto w = S (a["which"]);
        st::Bus* b = w == "a" ? &proj.busA : w == "b" ? &proj.busB : &proj.master;
        if (! (bool) a["live"]) edit();
        if (! a["vol"].isVoid()) b->vol = juce::jlimit (0.0f, 1.0f, (float) D (a["vol"]));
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

    // ---- Clips ----
    if (name == "addClip")
    {
        auto* t = track (a["track"]); if (! t) return false;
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
    if (name == "splitClip")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        const double at = D (a["at"]) - c->start;
        if (at <= 0.01 || at >= c->len - 0.01) return false;
        edit();
        Clip b = *c; b.id = newId().toStdString(); b.start = c->start + at; b.len = c->len - at; b.notes.clear();
        std::vector<Note> keep;
        for (auto& n : c->notes) { if (n.t < at) keep.push_back ({ n.t, std::min (n.len, at - n.t), n.pitch, n.vel }); else b.notes.push_back ({ n.t - at, n.len, n.pitch, n.vel }); }
        c->notes = keep; c->len = at;
        t->clips.push_back (std::move (b));
        return done();
    }
    if (name == "notes")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        if (! (bool) a["live"]) edit();
        c->notes.clear();
        if (auto* ns = a["notes"].getArray())
            for (auto& nv : *ns) if (auto* q = nv.getArray(); q && q->size() >= 4)
                c->notes.push_back ({ std::max (0.0, (double) (*q)[0]), std::max (0.01, (double) (*q)[1]), juce::jlimit (0, 127, (int) (*q)[2]),
                                      juce::jlimit (0.0f, 1.0f, (float) (double) (*q)[3]) });
        return done();
    }
    if (name == "quantize")
    {
        auto* t = track (a["track"]); if (! t) return false;
        auto* c = clip (*t, a["clip"]); if (! c) return false;
        const double g = juce::jlimit (0.0625, 4.0, D (a["grid"], 0.25)), str = juce::jlimit (0.0, 1.0, D (a["strength"], 1));
        edit();
        for (auto& n : c->notes) { const double q = std::round (n.t / g) * g; n.t += (q - n.t) * str; }
        return done();
    }
    if (name == "chords")
    {
        if (! a["bars"].isVoid() && ((int) a["bars"] < 1 || (int) a["bars"] > 128)) return false;
        edit(); generateChords (a); return done();
    }

    // ---- Effekte ----
    if (name == "addFx")
    {
        auto* list = fxList (S (a["target"])); if (! list || (int) list->size() >= maxInserts) return false;
        FxSlot s;
        const auto kind = S (a["kind"]);
        if (kind == "plugin")
        {
            s.kind = "plugin";
            s.pluginXml = host.descriptionXml (S (a["pluginId"])).toStdString();
            if (s.pluginXml.empty()) return false;
            if (auto x = juce::parseXML (s.pluginXml)) { juce::PluginDescription d; d.loadFromXml (*x); s.pluginName = d.name.toStdString(); }
        }
        else { if (! findFxType (kind.toStdString())) return false; s = makeFx (kind.toStdString()); }
        edit();
        const int at = a["at"].isVoid() ? (int) list->size() : juce::jlimit (0, (int) list->size(), (int) a["at"]);
        list->insert (list->begin() + at, s);
        return done();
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
            return done();
        }
        edit();
        if (name == "delFx") list->erase (list->begin() + slot);
        else if (name == "fxBypass") (*list)[(size_t) slot].bypass = (bool) a["on"];
        else
        {
            const int to = juce::jlimit (0, (int) list->size() - 1, (int) a["to"]);
            auto s = (*list)[(size_t) slot]; list->erase (list->begin() + slot); list->insert (list->begin() + to, s);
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

