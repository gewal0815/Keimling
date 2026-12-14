#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace km;

static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    juce::StringArray names { "Samen" };
    for (int i = 1; i <= numBranches; ++i) names.add ("Ast " + juce::String (i));
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "branch", 1 }, "Ast", names, 0));
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "growth", 1 }, "Wachstum",
                                                        juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    return l;
}

KeimlingProcessor::KeimlingProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "KEIMLING", makeLayout())
{
    pBranch = params.getRawParameterValue ("branch");
    pGrowth = params.getRawParameterValue ("growth");
    changed();
}

bool KeimlingProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
        || l.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
}

void KeimlingProcessor::prepareToPlay (double sampleRate, int)
{
    synth.prepare (sampleRate);
    uiNotes.reset (sampleRate);
    audioSeen = 0; lastB = -99; lastT = -1;
}

void KeimlingProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    // Neues Erbgut übernehmen, ohne den Audio-Thread zu blockieren
    const int sv = sharedVersion.load();
    bool patchDirty = false;
    if (sv != audioSeen)
    {
        const juce::SpinLock::ScopedTryLockType lock (sharedLock);
        if (lock.isLocked()) { audioCopy = shared; audioSeen = sv; patchDirty = true; }
    }
    const int b = (int) pBranch->load() - 1;
    const float t = pGrowth->load();
    if (patchDirty || b != lastB || t != lastT)
    {
        synth.setPatch (patchAt (audioCopy.genes, audioCopy.locks, audioCopy.br, b, t));
        lastB = b; lastT = t;
    }

    uiNotes.removeNextBlockOfMessages (midi, buffer.getNumSamples());

    const int n = buffer.getNumSamples();
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    juce::HeapBlock<float> tmp;
    if (! R) { tmp.allocate ((size_t) n, true); R = tmp.get(); }

    int pos = 0;
    for (const auto meta : midi)
    {
        const auto msg = meta.getMessage();
        const int at = juce::jlimit (pos, n, meta.samplePosition);
        if (at > pos) { synth.render (L + pos, R + pos, at - pos); pos = at; }
        if (msg.isNoteOn()) synth.noteOn (msg.getNoteNumber(), msg.getFloatVelocity());
        else if (msg.isNoteOff()) synth.noteOff (msg.getNoteNumber());
        else if (msg.isAllNotesOff() || msg.isAllSoundOff()) synth.allNotesOff();
    }
    if (pos < n) synth.render (L + pos, R + pos, n - pos);

    if (buffer.getNumChannels() == 1)
        for (int i = 0; i < n; ++i) L[i] = 0.5f * (L[i] + R[i]);
    for (int c = 2; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);
    midi.clear();
}

// ---------------- Zustand ----------------
void KeimlingProcessor::changed()
{
    {
        const juce::SpinLock::ScopedLockType lock (sharedLock);
        shared.genes = seed.genes;
        shared.locks = seed.locks;
        shared.br = branches;
    }
    ++sharedVersion;
    ++version;
}

int KeimlingProcessor::selBranch() const { return (int) pBranch->load() - 1; }
float KeimlingProcessor::selGrowth() const { return pGrowth->load(); }

void KeimlingProcessor::setSelection (int b, float t)
{
    auto* pb = params.getParameter ("branch");
    auto* pg = params.getParameter ("growth");
    pb->setValueNotifyingHost (pb->convertTo0to1 ((float) (juce::jlimit (-1, numBranches - 1, b) + 1)));
    pg->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, t));
    ++version;
}

static double r4 (float x) { return std::round ((double) x * 10000.0) / 10000.0; }

juce::var KeimlingProcessor::branchesVar() const
{
    juce::Array<juce::var> br;
    for (auto& b : branches)
    {
        auto* bo = new juce::DynamicObject();
        bo->setProperty ("a0", r4 (b.a0)); bo->setProperty ("curl", r4 (b.curl));
        bo->setProperty ("ph", r4 (b.ph)); bo->setProperty ("hue", r4 (b.hue));
        juce::Array<juce::var> d; for (auto x : b.d) d.add (r4 (x));
        bo->setProperty ("d", d);
        br.add (juce::var (bo));
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("branchSeed", (juce::int64) seed.branchSeed);
    o->setProperty ("branches", br);
    return juce::var (o);
}

juce::var KeimlingProcessor::defsVar() const
{
    juce::Array<juce::var> defs;
    for (auto& d : geneDefs())
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("key", d.key); x->setProperty ("name", juce::String::fromUTF8 (d.name));
        x->setProperty ("group", d.group); x->setProperty ("init", r4 (d.init));
        x->setProperty ("map", (int) d.map); x->setProperty ("a", r4 (d.a)); x->setProperty ("b", r4 (d.b));
        x->setProperty ("unit", d.unit); x->setProperty ("mutates", d.mutates);
        defs.add (juce::var (x));
    }
    return defs;
}

// Zustand ohne Äste und Gen-Beschreibungen: bleibt klein (einige KB),
// weil manche Web-Views große Nachrichten nicht zuverlässig zustellen.
juce::var KeimlingProcessor::stateVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("version", version.load());
    o->setProperty ("uuid", seed.uuid);
    o->setProperty ("name", seed.name);
    o->setProperty ("dirty", dirty);
    juce::Array<juce::var> g, lk;
    for (int i = 0; i < NG; ++i) { g.add (r4 (seed.genes[(size_t) i])); lk.add (seed.locks[(size_t) i]); }
    o->setProperty ("genes", g);
    o->setProperty ("locks", lk);
    o->setProperty ("branchSeed", (juce::int64) seed.branchSeed);
    auto* sel = new juce::DynamicObject();
    sel->setProperty ("b", selBranch()); sel->setProperty ("t", r4 (selGrowth()));
    o->setProperty ("sel", juce::var (sel));
    o->setProperty ("undo", history.undoCount());
    o->setProperty ("redo", history.redoCount());
    o->setProperty ("histCap", history.capacity());
    o->setProperty ("libFolder", library.folder().getFullPathName());
    return juce::var (o);
}

juce::var KeimlingProcessor::command (const juce::String& name, const juce::var& a)
{
    auto ok = [this] { dirty = true; changed(); return stateVar(); };
    auto gi = [&a] { return juce::jlimit (0, NG - 1, (int) a["i"]); };

    if (name == "state") return stateVar();
    if (name == "defs") return defsVar();
    if (name == "branches") return branchesVar();
    if (name == "gesture") { pushHistory(); return stateVar(); }
    if (name == "setGene")
    {
        seed.genes[(size_t) gi()] = juce::jlimit (0.0f, 1.0f, (float) (double) a["v"]);
        dirty = true; changed();
        return true;
    }
    if (name == "lock") { pushHistory(); auto i = (size_t) gi(); seed.locks[i] = ! seed.locks[i]; return ok(); }
    if (name == "select") { setSelection ((int) a["b"], (float) (double) a["t"]); return true; }
    if (name == "plant")
    {
        if (selBranch() < 0) return stateVar();
        pushHistory();
        seed.genes = patchAt (seed.genes, seed.locks, branches, selBranch(), selGrowth());
        seed.branchSeed = (juce::uint32) juce::Random::getSystemRandom().nextInt (0x7fffffff) + 1u;
        branches = makeBranches (seed.branchSeed);
        setSelection (-1, 0);
        return ok();
    }
    if (name == "regrow")
    {
        pushHistory();
        seed.branchSeed = (juce::uint32) juce::Random::getSystemRandom().nextInt (0x7fffffff) + 1u;
        branches = makeBranches (seed.branchSeed);
        setSelection (-1, 0);
        return ok();
    }
    if (name == "undo" || name == "redo")
    {
        if (name == "undo" ? history.undo (seed) : history.redo (seed))
        {
            branches = makeBranches (seed.branchSeed);
            setSelection (-1, 0);
            return ok();
        }
        return stateVar();
    }
    if (name == "resetGene") { pushHistory(); auto i = (size_t) gi(); seed.genes[i] = geneDefs()[i].init; return ok(); }
    if (name == "resetAll")  { pushHistory(); seed.genes = initGenome(); seed.locks = {}; return ok(); }
    if (name == "random")
    {
        pushHistory();
        auto& r = juce::Random::getSystemRandom();
        for (int i = 0; i < NG; ++i)
            if (! seed.locks[(size_t) i] && geneDefs()[(size_t) i].mutates) seed.genes[(size_t) i] = r.nextFloat();
        seed.genes[AS] = std::max (seed.genes[AS], 0.3f);     // nicht zu leise starten
        seed.genes[O1L] = std::max (seed.genes[O1L], 0.4f);
        return ok();
    }
    if (name == "new")
    {
        pushHistory();
        seed = makeInitSeed();
        branches = makeBranches (seed.branchSeed);
        setSelection (-1, 0);
        changed(); dirty = false; return stateVar();
    }
    if (name == "rename") { seed.name = a["name"].toString().trim().substring (0, 80); if (seed.name.isEmpty()) seed.name = "Samen"; return ok(); }
    if (name == "histCap") { history.setCapacity ((int) a["n"]); ++version; return stateVar(); }
    if (name == "noteOn" || name == "noteOff")
    {
        const int nn = juce::jlimit (0, 127, (int) a["n"]);
        auto m = name == "noteOn" ? juce::MidiMessage::noteOn (1, nn, (float) juce::jlimit (0.05, 1.0, (double) a["v"]))
                                  : juce::MidiMessage::noteOff (1, nn);
        m.setTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001);
        uiNotes.addMessageToQueue (m);
        return true;
    }
    // ---- Bibliothek ----
    if (name == "lib.list") return juce::var (library.list());
    if (name == "lib.save")
    {
        if (a["asNew"]) { seed.uuid = juce::Uuid().toDashedString(); if (a["name"].toString().isNotEmpty()) seed.name = a["name"].toString().substring (0, 80); }
        const bool saved = library.save (seed);
        if (saved) dirty = false;
        ++version;
        auto s = stateVar(); s.getDynamicObject()->setProperty ("saved", saved); return s;
    }
    if (name == "lib.load")
    {
        Seed s;
        if (! library.load (a["uuid"].toString().trim(), s)) return false;
        pushHistory(); seed = s; branches = makeBranches (seed.branchSeed); setSelection (-1, 0);
        changed(); dirty = false; return stateVar();
    }
    if (name == "lib.delete") return library.remove (a["uuid"].toString());
    if (name == "export") return juce::JSON::toString (seedToVar (seed));
    if (name == "import")
    {
        Seed s;
        if (! seedFromVar (juce::JSON::parse (a["json"].toString()), s)) return false;
        pushHistory(); seed = s; branches = makeBranches (seed.branchSeed); setSelection (-1, 0);
        return ok();
    }
    return juce::var();
}

void KeimlingProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("seed", seedToVar (seed));
    o->setProperty ("dirty", dirty);
    o->setProperty ("histCap", history.capacity());
    o->setProperty ("branch", selBranch());
    o->setProperty ("growth", selGrowth());
    juce::MemoryOutputStream out (dest, false);
    out.writeString (juce::JSON::toString (juce::var (o), true));
}

void KeimlingProcessor::setStateInformation (const void* data, int size)
{
    juce::MemoryInputStream in (data, (size_t) size, false);
    auto v = juce::JSON::parse (in.readString());
    Seed s;
    if (! seedFromVar (v["seed"], s)) return;
    seed = s;
    dirty = (bool) v["dirty"];
    history.clear();
    history.setCapacity ((int) v["histCap"]);
    branches = makeBranches (seed.branchSeed);
    setSelection ((int) v["branch"], (float) (double) v["growth"]);
    changed();
}

juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return new KeimlingEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KeimlingProcessor(); }
