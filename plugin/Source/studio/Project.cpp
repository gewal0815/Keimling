#include "Project.h"
#include "Fx.h"
#include <cmath>

namespace st
{
float faderGain (float pos)
{
    pos = juce::jlimit (0.0f, 1.0f, pos);
    return pos * pos * pos * 2.0f;           // 0.7937 -> 1.0 (0 dB), 1.0 -> +6 dB
}

juce::String newId() { return juce::Uuid().toDashedString().substring (0, 8); }

FxSlot makeFx (const std::string& id)
{
    FxSlot s; s.kind = id;
    if (auto* t = findFxType (id)) for (auto& p : t->params) s.params.push_back (p.def);
    return s;
}

Track makeTrack (Inst inst, const std::string& name, int colour)
{
    Track t;
    t.id = newId().toStdString();
    t.name = name; t.colour = colour; t.inst = inst;
    for (int i = 0; i < Drums::NumParams; ++i) t.drum[(size_t) i] = Drums::paramDefault (i);
    return t;
}

Track Track::played (double bpm) const
{
    if (frozen.empty()) return *this;
    Track t;
    t.id = id; t.name = name; t.inst = Inst::Audio;
    Clip c; c.id = "frozen"; c.file = frozen; c.fileLen = frozenLen; c.len = frozenLen * bpm / 60;
    t.clips.push_back (std::move (c));
    return t;
}

bool feeds (const Project& p, const std::string& from, const std::string& to)
{
    std::vector<std::string> todo { from }, seen;
    while (! todo.empty())
    {
        const auto id = todo.back(); todo.pop_back();
        if (id == to) return true;
        if (std::find (seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back (id);
        for (auto& t : p.tracks)
        {
            if (t.id == id)
            {
                if (! t.out.empty()) todo.push_back (t.out);
                for (auto& s : t.sends) todo.push_back (s.to);
            }
            if (t.midiSrc == id || std::any_of (t.fx.begin(), t.fx.end(), [&] (const FxSlot& f) { return f.key == id; })) todo.push_back (t.id);
        }
    }
    return false;
}

void forgetTrack (Project& p, const std::string& id)
{
    auto keys = [&] (std::vector<FxSlot>& fx) { for (auto& f : fx) if (f.key == id) f.key.clear(); };
    for (auto& t : p.tracks)
    {
        t.sends.erase (std::remove_if (t.sends.begin(), t.sends.end(), [&] (const Send& s) { return s.to == id; }), t.sends.end());
        keys (t.fx);
    }
    for (auto* b : { &p.busA, &p.busB, &p.master }) keys (b->fx);
}

Project makeDefaultProject()
{
    Project p;
    p.uuid = juce::Uuid().toDashedString().toStdString();
    auto rev = makeFx ("reverb"); rev.params[4] = 100;     // FX-Kanal: nur Effektanteil
    auto del = makeFx ("delay"); del.params[3] = 100; del.params[4] = 35;
    p.busA.fx.push_back (rev);
    p.busB.fx.push_back (del);
    p.master.fx.push_back (makeFx ("limit"));
    return p;
}

// ---------- JSON ----------
namespace
{
using juce::var;
var obj() { return var (new juce::DynamicObject()); }
void set (var& o, const char* k, const var& v) { o.getDynamicObject()->setProperty (k, v); }
double num (const var& o, const char* k, double def) { auto v = o[k]; return v.isVoid() ? def : (double) v; }
std::string str (const var& o, const char* k, const std::string& def = {}) { auto v = o[k]; return v.isVoid() ? def : v.toString().toStdString(); }
bool flag (const var& o, const char* k, bool def = false) { auto v = o[k]; return v.isVoid() ? def : (bool) v; }
double r4 (double x) { return std::round (x * 10000.0) / 10000.0; }
double r6 (double x) { return std::round (x * 1000000.0) / 1000000.0; }

var genesToVar (const km::Genome& g)
{
    auto o = obj();
    for (int i = 0; i < km::NG; ++i) set (o, km::geneDefs()[(size_t) i].key, r4 (g[(size_t) i]));
    return o;
}
km::Genome genesFromVar (const var& v)
{
    auto g = km::initGenome();
    for (int i = 0; i < km::NG; ++i)
    {
        auto x = v[km::geneDefs()[(size_t) i].key];
        if (! x.isVoid()) g[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) (double) x);
    }
    return g;
}
var busToVar (const Bus& b, bool withStates)
{
    auto o = obj(); set (o, "name", juce::String (b.name)); set (o, "vol", r4 (b.vol));
    juce::Array<var> fx; for (auto& f : b.fx) fx.add (fxToVar (f, withStates)); set (o, "fx", fx);
    return o;
}
void busFromVar (const var& v, Bus& b)
{
    if (! v.isObject()) return;
    b.name = str (v, "name", b.name); b.vol = (float) num (v, "vol", b.vol);
    if (auto* a = v["fx"].getArray()) { b.fx.clear(); for (auto& f : *a) if (b.fx.size() < maxInserts) b.fx.push_back (fxFromVar (f)); }
}
} // namespace

var fxToVar (const FxSlot& f, bool withStates)
{
    auto o = obj();
    set (o, "kind", juce::String (f.kind)); set (o, "bypass", f.bypass);
    if (! f.key.empty()) set (o, "key", juce::String (f.key));
    juce::Array<var> p; for (auto x : f.params) p.add (r4 (x)); set (o, "params", p);
    if (f.kind == "plugin")
    {
        set (o, "pluginXml", juce::String (f.pluginXml));
        if (withStates) set (o, "pluginState", juce::String (f.pluginState.str()));
        set (o, "pluginName", juce::String (f.pluginName));
    }
    return o;
}

FxSlot fxFromVar (const var& v)
{
    FxSlot f; f.kind = str (v, "kind"); f.bypass = flag (v, "bypass");
    if (auto* t = findFxType (f.kind)) for (auto& p : t->params) f.params.push_back (p.def);
    if (auto* a = v["params"].getArray())
        for (int i = 0; i < a->size() && i < (int) f.params.size(); ++i) f.params[(size_t) i] = (float) (double) (*a)[i];
    f.pluginXml = str (v, "pluginXml"); f.pluginState = str (v, "pluginState"); f.pluginName = str (v, "pluginName");
    return f;
}

var clipToVar (const Clip& c)
{
    auto co = obj();
    set (co, "id", juce::String (c.id)); set (co, "name", juce::String (c.name));
    set (co, "start", r6 (c.start)); set (co, "len", r6 (c.len)); set (co, "colour", c.colour); set (co, "mute", c.mute);
    juce::Array<var> notes;   // kompakt: [t, len, pitch, vel]
    for (auto& n : c.notes) { juce::Array<var> a { r4 (n.t), r4 (n.len), n.pitch, r4 (n.vel) }; if (n.ch > 0) a.add (n.ch); notes.add (a); }
    set (co, "notes", notes);
    if (! c.ctl.empty())
    {
        juce::Array<var> ctl;   // [t, num, val]
        for (auto& e : c.ctl) { juce::Array<var> a { r4 (e.t), e.num, r4 (e.val) }; ctl.add (a); }
        set (co, "ctl", ctl);
    }
    if (c.gen) { set (co, "gen", true); set (co, "genPos", r6 (c.genPos)); set (co, "genLen", r6 (c.genLen));
                 if (! c.hand.empty()) { juce::Array<juce::var> h; for (int b : c.hand) h.add (b); set (co, "hand", h); } }
    if (c.isAudio())
    {
        set (co, "file", juce::String (c.file)); set (co, "offset", r6 (c.offset)); set (co, "fileLen", r6 (c.fileLen));
        set (co, "gain", r4 (c.gain)); set (co, "fadeIn", r4 (c.fadeIn)); set (co, "fadeOut", r4 (c.fadeOut));
    }
    return co;
}

bool clipFromVar (const var& cv, Clip& out)
{
    if (! cv.isObject()) return false;
    Clip c; c.id = str (cv, "id", newId().toStdString()); c.name = str (cv, "name");
    c.start = std::max (0.0, num (cv, "start", 0)); c.len = std::max (0.0625, num (cv, "len", 4));
    c.colour = (int) num (cv, "colour", -1); c.mute = flag (cv, "mute");
    if (auto* ns = cv["notes"].getArray())
        for (auto& nv : *ns)
            if (auto* q = nv.getArray(); q && q->size() >= 4)
            {
                Note n { (double) (*q)[0], std::max (0.01, (double) (*q)[1]), juce::jlimit (0, 127, (int) (*q)[2]),
                         juce::jlimit (0.0f, 1.0f, (float) (double) (*q)[3]), q->size() > 4 ? juce::jlimit (0, 16, (int) (*q)[4]) : 0 };
                c.notes.push_back (n);
            }
    if (auto* cs = cv["ctl"].getArray())
        for (auto& ev : *cs)
            if (auto* q = ev.getArray(); q && q->size() >= 3)
                c.ctl.push_back ({ (double) (*q)[0], juce::jlimit (0, 129, (int) (*q)[1]), juce::jlimit (0.0f, 1.0f, (float) (double) (*q)[2]) });
    c.gen = flag (cv, "gen"); c.genPos = num (cv, "genPos", 0); c.genLen = std::max (0.0, num (cv, "genLen", 0));
    if (auto* h = cv["hand"].getArray()) for (auto& b : *h) if (c.hand.size() < 512) c.hand.push_back ((int) b);
    c.file = str (cv, "file");
    if (c.isAudio())
    {
        c.offset = std::max (0.0, num (cv, "offset", 0)); c.fileLen = std::max (0.0, num (cv, "fileLen", 0));
        c.gain = juce::jlimit (0.0f, 8.0f, (float) num (cv, "gain", 1));
        c.fadeIn = std::max (0.0, num (cv, "fadeIn", 0)); c.fadeOut = std::max (0.0, num (cv, "fadeOut", 0));
    }
    out = std::move (c);
    return true;
}

var trackToVar (const Track& t, bool withStates)
{
    auto o = obj();
    set (o, "id", juce::String (t.id)); set (o, "name", juce::String (t.name)); set (o, "colour", t.colour);
    set (o, "inst", (int) t.inst); set (o, "genes", genesToVar (t.genes)); set (o, "preset", juce::String (t.preset));
    juce::Array<var> dr; for (auto x : t.drum) dr.add (r4 (x)); set (o, "drum", dr);
    set (o, "pluginXml", juce::String (t.pluginXml));
    if (withStates) set (o, "pluginState", juce::String (t.pluginState.str()));
    set (o, "pluginName", juce::String (t.pluginName));
    if (withStates && ! t.keimState.empty()) set (o, "keimState", juce::String (t.keimState.str()));
    if (t.inst == Inst::Audio) { set (o, "input", t.input); set (o, "inStereo", t.inStereo); set (o, "monitor", t.monitor); }
    if (! t.out.empty()) set (o, "out", juce::String (t.out));
    if (! t.sends.empty())
    {
        juce::Array<var> ss;
        for (auto& s : t.sends) { auto x = obj(); set (x, "to", juce::String (s.to)); set (x, "level", r4 (s.level)); ss.add (x); }
        set (o, "sends", ss);
    }
    if (! t.frozen.empty()) { set (o, "frozen", juce::String (t.frozen)); set (o, "frozenLen", r6 (t.frozenLen)); }
    if (! t.midiSrc.empty()) set (o, "midiSrc", juce::String (t.midiSrc));
    set (o, "vol", r4 (t.vol)); set (o, "pan", r4 (t.pan)); set (o, "sendA", r4 (t.sendA)); set (o, "sendB", r4 (t.sendB));
    set (o, "mute", t.mute); set (o, "solo", t.solo); set (o, "arm", t.arm); set (o, "midiCh", t.midiCh);
    juce::Array<var> fx; for (auto& f : t.fx) fx.add (fxToVar (f, withStates)); set (o, "fx", fx);
    juce::Array<var> clips;
    for (auto& c : t.clips)
    {
        clips.add (clipToVar (c));
    }
    set (o, "clips", clips);
    return o;
}

bool trackFromVar (const var& v, Track& t)
{
    if (! v.isObject()) return false;
    t = Track {};
    t.id = str (v, "id", newId().toStdString()); t.name = str (v, "name", "Spur"); t.colour = (int) num (v, "colour", 0);
    t.inst = (Inst) juce::jlimit (0, 6, (int) num (v, "inst", 0));
    t.input = juce::jlimit (0, 255, (int) num (v, "input", 0)); t.inStereo = flag (v, "inStereo", true); t.monitor = flag (v, "monitor");
    t.keimState = str (v, "keimState"); t.midiSrc = str (v, "midiSrc"); t.out = str (v, "out");
    t.frozen = str (v, "frozen"); t.frozenLen = num (v, "frozenLen", 0);
    t.genes = genesFromVar (v["genes"]); t.preset = str (v, "preset", "Init");
    for (int i = 0; i < Drums::NumParams; ++i) t.drum[(size_t) i] = Drums::paramDefault (i);
    if (auto* a = v["drum"].getArray()) for (int i = 0; i < a->size() && i < Drums::NumParams; ++i) t.drum[(size_t) i] = (float) (double) (*a)[i];
    t.pluginXml = str (v, "pluginXml"); t.pluginState = str (v, "pluginState"); t.pluginName = str (v, "pluginName");
    t.vol = (float) num (v, "vol", t.vol); t.pan = (float) num (v, "pan", 0);
    t.sendA = (float) num (v, "sendA", 0); t.sendB = (float) num (v, "sendB", 0);
    if (auto* a = v["sends"].getArray())
        for (auto& s : *a) if (t.sends.size() < maxSends) t.sends.push_back ({ str (s, "to"), juce::jlimit (0.0f, 1.0f, (float) num (s, "level", 0)) });
    t.mute = flag (v, "mute"); t.solo = flag (v, "solo"); t.arm = flag (v, "arm");
    t.midiCh = juce::jlimit (0, 16, (int) num (v, "midiCh", 0));
    if (auto* a = v["fx"].getArray()) for (auto& f : *a) if (t.fx.size() < maxInserts) t.fx.push_back (fxFromVar (f));
    if (auto* a = v["clips"].getArray())
        for (auto& cv : *a)
        {
            Clip c;
            if (clipFromVar (cv, c)) t.clips.push_back (std::move (c));
        }
    return true;
}

var toVar (const Project& p, bool withStates)
{
    auto o = obj();
    set (o, "format", "keimling-studio"); set (o, "version", 3);
    set (o, "uuid", juce::String (p.uuid)); set (o, "name", juce::String (p.name));
    set (o, "bpm", r4 (p.bpm)); set (o, "loopStart", r4 (p.loopStart)); set (o, "loopEnd", r4 (p.loopEnd));
    set (o, "loop", p.loop); set (o, "metronome", p.metronome); set (o, "bars", p.bars); set (o, "snap", r4 (p.snap));
    set (o, "sel", p.sel); if (p.view.isObject()) set (o, "view", p.view);
    juce::Array<var> tr; for (auto& t : p.tracks) tr.add (trackToVar (t, withStates)); set (o, "tracks", tr);
    set (o, "busA", busToVar (p.busA, withStates)); set (o, "busB", busToVar (p.busB, withStates)); set (o, "master", busToVar (p.master, withStates));
    juce::Array<var> maps;
    for (auto& m : p.maps) { auto mo = obj(); set (mo, "ch", m.ch); set (mo, "cc", m.cc); set (mo, "target", juce::String (m.target)); maps.add (mo); }
    set (o, "maps", maps);
    juce::Array<var> au;
    for (auto& l : p.autom)
    {
        auto lo = obj(); set (lo, "target", juce::String (l.target)); set (lo, "on", l.on);
        juce::Array<var> pts; for (auto& x : l.pts) { juce::Array<var> a { r4 (x.first), r4 (x.second) }; pts.add (a); }
        set (lo, "pts", pts); au.add (lo);
    }
    set (o, "autom", au);
    juce::Array<var> mk;
    for (auto& m : p.markers)
    {
        auto mo = obj(); set (mo, "id", juce::String (m.id)); set (mo, "name", juce::String (m.name)); set (mo, "start", r4 (m.start));
        if (m.end > m.start) set (mo, "end", r4 (m.end));
        mk.add (mo);
    }
    set (o, "markers", mk);
    juce::Array<var> mac; for (auto& m : p.macros) mac.add (juce::String (m)); set (o, "macros", mac);
    return o;
}

bool fromVar (const var& v, Project& out)
{
    if (! v.isObject() || v["format"].toString() != "keimling-studio") return false;
    Project p = makeDefaultProject();
    p.uuid = str (v, "uuid", p.uuid); p.name = str (v, "name", p.name);
    p.bpm = juce::jlimit (20.0, 300.0, num (v, "bpm", 120));
    p.loopStart = std::max (0.0, num (v, "loopStart", 0)); p.loopEnd = std::max (p.loopStart + 1, num (v, "loopEnd", 16));
    p.loop = flag (v, "loop", true); p.metronome = flag (v, "metronome");
    p.bars = juce::jlimit (4, 512, (int) num (v, "bars", 64)); p.snap = juce::jlimit (0.0625, 16.0, num (v, "snap", 1));
    p.sel = (int) num (v, "sel", 0); p.view = v["view"];
    if (auto* a = v["tracks"].getArray())
        for (auto& tv : *a) { Track t; if (trackFromVar (tv, t) && p.tracks.size() < (size_t) maxTracks) p.tracks.push_back (std::move (t)); }
    busFromVar (v["busA"], p.busA); busFromVar (v["busB"], p.busB); busFromVar (v["master"], p.master);
    if (auto* a = v["maps"].getArray())
        for (auto& mv : *a) p.maps.push_back ({ (int) num (mv, "ch", 1), (int) num (mv, "cc", 0), str (mv, "target") });
    if (auto* a = v["autom"].getArray())
        for (auto& lv : *a)
        {
            AutoLane l; l.target = str (lv, "target"); l.on = flag (lv, "on", true);
            if (auto* pts = lv["pts"].getArray())
                for (auto& x : *pts) if (auto* q = x.getArray(); q && q->size() >= 2) l.pts.push_back ({ (double) (*q)[0], (float) (double) (*q)[1] });
            std::sort (l.pts.begin(), l.pts.end());
            if (! l.target.empty()) p.autom.push_back (std::move (l));
        }
    if (auto* a = v["markers"].getArray())
        for (auto& mv : *a) p.markers.push_back ({ str (mv, "id", newId().toStdString()), str (mv, "name"), std::max (0.0, num (mv, "start", 0)), num (mv, "end", -1) });
    std::stable_sort (p.markers.begin(), p.markers.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    if (auto* a = v["macros"].getArray())
        for (int i = 0; i < a->size() && i < numMacros; ++i) p.macros[(size_t) i] = (*a)[i].toString().toStdString();
    // Bis Version 2 schickte ein neues Projekt Drums und Keimling in den Hall. Schlagzeug bleibt trocken, wer Hall will, dreht ihn auf.
    if (num (v, "version", 1) < 3)
        for (auto& t : p.tracks)
            if ((t.inst == Inst::Drums && std::abs (t.sendA - 0.1f) < 1e-4f) || (t.inst == Inst::Keimling && std::abs (t.sendA - 0.25f) < 1e-4f)) t.sendA = 0.0f;
    // Bis Version 1 spielte eine Keimling-Spur ohne Clips von selbst mit. Jetzt stehen ihre Noten in einem Clip
    if (num (v, "version", 1) < 2)
        for (auto& t : p.tracks)
            if (t.inst == Inst::Keimling && t.clips.empty())
            {
                double end = p.loopEnd;
                for (auto& o : p.tracks) for (auto& c : o.clips) end = std::max (end, c.start + c.len);
                Clip c; c.id = newId().toStdString(); c.name = t.name; c.gen = true; c.len = std::min (end, 512.0);
                t.clips.push_back (std::move (c));
            }
    p.sel = juce::jlimit (0, std::max (0, (int) p.tracks.size() - 1), p.sel);
    out = std::move (p);
    return true;
}
} // namespace st
