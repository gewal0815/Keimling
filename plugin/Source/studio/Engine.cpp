#include "Engine.h"
#include <algorithm>
#include <cmath>

namespace st
{
static constexpr float kPi = 3.14159265358979f;

static void applyEvent (const Ev& e, std::array<uint8_t, 16 * 128>& vel, std::array<int, 130>* ctl, int& ctlCh)
{
    if (e.on <= 1) vel[(size_t) (e.ch * 128 + e.note)] = e.on ? e.vel : (uint8_t) 0;
    else if (ctl) { (*ctl)[e.on == 2 ? e.note : e.on == 3 ? 128 : 129] = e.on == 3 ? e.note | (e.vel << 7) : e.on == 2 ? e.vel : e.note; ctlCh = e.ch; }
}

std::shared_ptr<const EventList> buildEvents (const Track& t)
{
    auto e = std::make_shared<EventList>();
    // Nur Keimling unterscheidet Kanäle (Bass, Pad, Arpeggio; 4 = Klang der Tasten). Andere Instrumente bekommen alles auf Kanal 1
    const bool keim = t.inst == Inst::Keimling;
    for (auto& c : t.clips)
    {
        if (c.mute) continue;
        for (auto& n : c.notes)
        {
            if (n.t >= c.len || n.t < 0) continue;
            const double on = c.start + n.t, off = c.start + std::min (n.t + n.len, c.len);
            const auto vel = (uint8_t) juce::jlimit (1, 127, (int) std::lround (n.vel * 127));
            const auto ch = (uint8_t) (! keim ? 0 : n.ch > 0 ? n.ch - 1 : 3);
            e->ev.push_back ({ on, 1, (uint8_t) n.pitch, vel, ch });
            e->ev.push_back ({ std::max (on + 0.001, off - 0.0005), 0, (uint8_t) n.pitch, 0, ch });
        }
        for (auto& x : c.ctl)
        {
            if (x.t >= c.len || x.t < 0) continue;
            const double b = c.start + x.t;
            if (x.num == 128)
            {
                const int v = juce::jlimit (0, 16383, (int) std::lround (x.val * 16383));
                e->ev.push_back ({ b, 3, (uint8_t) (v & 127), (uint8_t) (v >> 7) });
            }
            else if (x.num == 129) e->ev.push_back ({ b, 4, (uint8_t) juce::jlimit (0, 127, (int) std::lround (x.val * 127)), 0 });
            else e->ev.push_back ({ b, 2, (uint8_t) x.num, (uint8_t) juce::jlimit (0, 127, (int) std::lround (x.val * 127)) });
        }
    }
    if (keim) for (auto& x : e->ev) if (x.on > 1) x.ch = 3;
    std::sort (e->ev.begin(), e->ev.end(), [] (const Ev& a, const Ev& b)
               { return a.beat != b.beat ? a.beat < b.beat : (a.on == 0 ? 0 : a.on == 1 ? 2 : 1) < (b.on == 0 ? 0 : b.on == 1 ? 2 : 1); });
    std::array<uint8_t, 16 * 128> vel {}; std::array<int, 130> ctl; ctl.fill (-1); int ch = 0;
    for (size_t i = 0; i < e->ev.size(); ++i)
    {
        if (i > 0 && i % EventList::step == 0)
        {
            EventList::Mark m { {}, ctl, ch };
            for (size_t k = 0; k < vel.size(); ++k) if (vel[k]) m.notes.push_back ({ (uint16_t) k, vel[k] });
            e->marks.push_back (std::move (m));
        }
        applyEvent (e->ev[i], vel, &ctl, ch);
    }
    return e;
}

float meterDb (float p) { return p <= 1e-6f ? -90.0f : 20.0f * std::log10 (p); }

// ---------- FX ----------
void FxRT::prepare (double sr, int block)
{
    if (fx) fx->prepare (sr, block);
    if (plug)
    {
        plug->setRateAndBufferSizeDetails (sr, block);
        plug->prepareToPlay (sr, block);
        buf.setSize (std::max (2, std::max (plug->getTotalNumInputChannels(), plug->getTotalNumOutputChannels())), block);
        noMidi.ensureSize (256);
    }
}

void FxRT::process (float* L, float* R, int n, double bpm, const float* key)
{
    if (bypass.load (std::memory_order_relaxed)) return;
    if (fx) { fx->bpm = bpm; fx->key = key; fx->process (L, R, n); return; }
    if (plug && n <= buf.getNumSamples())
    {
        const juce::ScopedTryLock tl (plug->getCallbackLock());
        if (! tl.isLocked() || plug->isSuspended()) return;
        buf.clear();
        std::copy (L, L + n, buf.getWritePointer (0));
        std::copy (R, R + n, buf.getWritePointer (1));
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), buf.getNumChannels(), n);
        noMidi.clear();
        plug->processBlock (view, noMidi);
        std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, L);
        std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, R);
    }
}

void Engine::runFx (const std::vector<Graph::Insert>& fx, float* L, float* R, int n)
{
    for (auto& x : fx) x.f->process (L, R, n, job.bpm, x.key >= 0 ? cur->nodes[(size_t) x.key].t->key.data() : nullptr);
}

void ChannelRT::meter (const float* L, const float* R, int n)
{
    float a = 0, b = 0;
    for (int i = 0; i < n; ++i) { a = std::max (a, std::abs (L[i])); b = std::max (b, std::abs (R[i])); }
    if (a > peakL.load (std::memory_order_relaxed)) peakL.store (a, std::memory_order_relaxed);
    if (b > peakR.load (std::memory_order_relaxed)) peakR.store (b, std::memory_order_relaxed);
}

void TrackRT::prepare (double sr, int block)
{
    if (inst == Inst::Synth) synth.prepare (sr);          // Echo- und Chorus-Speicher nur, wo sie gebraucht werden
    if (inst == Inst::Drums) drums.prepare (sr);
    oL.assign ((size_t) block, 0.0f); oR.assign ((size_t) block, 0.0f);
    bev.reserve (4096);
    for (auto* v : { &env, &wetL, &wetR, &key }) v->assign ((size_t) block, 0.0f);
    voice = {}; lastL = lastR = fixL = fixR = 0;
    midi.ensureSize (8192);
    if (auto* p = proc())
    {
        p->setRateAndBufferSizeDetails (sr, block);
        p->prepareToPlay (sr, block);
        pbuf.setSize (std::max (2, std::max (p->getTotalNumInputChannels(), p->getTotalNumOutputChannels())), block);
    }
    for (auto& f : fx) f->prepare (sr, block);
    sounding.reset(); sustained.reset(); sustain = false; asleep = false; quiet = 0;
}

void TrackRT::setPatch (const km::Genome& g)
{
    if (everSent && g == sent) return;
    sent = g; everSent = true;
    const juce::SpinLock::ScopedLockType l (patchLock);
    patch = g; patchDirty.store (true, std::memory_order_release);
}

void TrackRT::takePatch()
{
    if (! patchDirty.load (std::memory_order_acquire)) return;
    const juce::SpinLock::ScopedTryLockType l (patchLock);
    if (! l.isLocked()) return;                            // im nächsten Block
    synth.setPatch (patch); patchDirty.store (false, std::memory_order_relaxed);
}

void Graph::finish()
{
    const int n = std::min ((int) nodes.size(), maxTracks);
    std::vector<std::vector<int>> next ((size_t) n);
    // Verbindung eintragen, wenn sie gültig ist und keinen Kreis schließt
    auto link = [&] (int from, int to)
    {
        if (from < 0 || to < 0 || from >= n || to >= n) return false;
        std::vector<int> todo { to };
        std::vector<bool> seen ((size_t) n, false);
        while (! todo.empty())
        {
            const int k = todo.back(); todo.pop_back();
            if (k == from) return false;
            if (seen[(size_t) k]) continue;
            seen[(size_t) k] = true;
            for (int m : next[(size_t) k]) todo.push_back (m);
        }
        next[(size_t) from].push_back (to);
        return true;
    };
    auto is = [&] (int k, Inst inst) { return k >= 0 && k < n && nodes[(size_t) k].t->inst == inst; };
    for (auto& nd : nodes) nd.isSource = nd.isKey = false;
    for (int i = 0; i < n; ++i)
    {
        auto& nd = nodes[(size_t) i];
        if (! link (nd.src, i)) nd.src = -1;
        if (! is (nd.out, Inst::Group) || ! link (i, nd.out)) nd.out = -1;
        nd.sends.erase (std::remove_if (nd.sends.begin(), nd.sends.end(), [&] (const Send& s) { return ! is (s.to, Inst::Fx) || ! link (i, s.to); }), nd.sends.end());
        for (auto& f : nd.fx) if (! link (f.key, i)) f.key = -1;
        nd.canSleep = nd.t->inst != Inst::Plugin && nd.t->inst != Inst::Keimling;
        for (auto& f : nd.fx) if (f.f->plug) nd.canSleep = false;
    }
    for (auto* v : { &fxA, &fxB, &fxM }) for (auto& f : *v) { if (f.key >= n) f.key = -1; if (f.key >= 0) nodes[(size_t) f.key].isKey = true; }
    for (auto& nd : nodes)
    {
        if (nd.src >= 0) nodes[(size_t) nd.src].isSource = true;
        for (auto& f : nd.fx) if (f.key >= 0) nodes[(size_t) f.key].isKey = true;
    }

    // Stufe = längster Weg bis zu dieser Spur
    std::vector<int> stage ((size_t) n, 0);
    for (bool again = true; again;)
    {
        again = false;
        for (int i = 0; i < n; ++i)
            for (int k : next[(size_t) i])
                if (stage[(size_t) k] <= stage[(size_t) i]) { stage[(size_t) k] = stage[(size_t) i] + 1; again = true; }
    }
    stages.clear();
    for (int i = 0; i < n; ++i)
    {
        if (stage[(size_t) i] >= (int) stages.size()) stages.resize ((size_t) stage[(size_t) i] + 1);
        stages[(size_t) stage[(size_t) i]].push_back (i);
    }
}

// ---------- Engine ----------
Engine::Engine()
{
    for (auto& c : ccMap) c.store (-1);
    exL.assign ((size_t) exFifo.getTotalSize(), 0.0f);
    exR.assign ((size_t) exFifo.getTotalSize(), 0.0f);
}

int Engine::readExport (float* l, float* r, int max)
{
    int s1, n1, s2, n2;
    exFifo.prepareToRead (max, s1, n1, s2, n2);
    std::copy (exL.begin() + s1, exL.begin() + s1 + n1, l); std::copy (exR.begin() + s1, exR.begin() + s1 + n1, r);
    std::copy (exL.begin() + s2, exL.begin() + s2 + n2, l + n1); std::copy (exR.begin() + s2, exR.begin() + s2 + n2, r + n1);
    exFifo.finishedRead (n1 + n2);
    return n1 + n2;
}

void Engine::prepare (double rate, int block)
{
    sr = rate; maxBlock = std::max (32, std::min (block, 4096));
    for (auto* v : { &aL, &aR, &bL, &bR, &mL, &mR, &oR }) v->assign ((size_t) maxBlock, 0.0f);
    clickPos = 1 << 30;
    restartPool();
}

int Engine::defaultThreads()
{
    // Zwei Kerne bleiben frei für Treiber, Oberfläche und Plugin-Fenster
    return juce::jlimit (0, 7, juce::SystemStats::getNumPhysicalCpus() - 2);
}

void Engine::setThreads (int h) { if (h != helpers) { helpers = h; restartPool(); } }

void Engine::restartPool()
{
    pool.stop();
    if (helpers > 0) pool.start (helpers, 1000.0 * maxBlock / sr, workgroup);
}

Engine::Retired Engine::publish (std::unique_ptr<const Graph> g)
{
    Retired r;
    live.store (g.get());
    r.stamp = cycles.load();         // läuft gerade ein Block, benutzt er vielleicht noch den alten Graph
    r.graph = std::move (owned);
    owned = std::move (g);
    return r;
}

void Engine::push (const Msg& m)
{
    int s1, n1, s2, n2;
    fifo.prepareToWrite (1, s1, n1, s2, n2);
    if (n1 > 0) msgs[(size_t) s1] = m;
    else if (n2 > 0) msgs[(size_t) s2] = m;
    fifo.finishedWrite (n1 + n2);
}

bool Engine::pop (Msg& m)
{
    int s1, n1, s2, n2;
    fifo.prepareToRead (1, s1, n1, s2, n2);
    if (n1 + n2 == 0) return false;
    m = msgs[(size_t) (n1 > 0 ? s1 : s2)];
    fifo.finishedRead (n1 + n2);
    return true;
}

void Engine::notesOff (TrackRT& t, int off)
{
    if (t.sounding.any())
        for (int k = 0; k < 128 * 16; ++k)
            if (t.sounding[(size_t) k]) t.bev.push_back ({ off, (uint8_t) (0x80 | (k >> 7)), (uint8_t) (k & 127), 0 });
    t.sounding.reset();
    if (t.sustain) { t.bev.push_back ({ off, 0xB0, 64, 0 }); }
}

// Welche Noten klingen kurz vor beat? 0 = keine, sonst der Anschlag. ctl: letzter Wert je Controller (-1: keiner)
static void stateAt (const EventList& list, double beat, std::array<uint8_t, 16 * 128>& vel, std::array<int, 130>* ctl, int& ctlCh)
{
    vel.fill (0);
    if (ctl) ctl->fill (-1);
    const auto end = (size_t) (std::lower_bound (list.ev.begin(), list.ev.end(), beat, [] (const Ev& e, double b) { return e.beat < b; }) - list.ev.begin());
    const auto m = std::min (end / EventList::step, list.marks.size());
    if (m > 0)
    {
        auto& k = list.marks[m - 1];
        for (auto& [note, v] : k.notes) vel[note] = v;
        if (ctl) { *ctl = k.ctl; ctlCh = k.ctlCh; }
    }
    for (size_t i = m * EventList::step; i < end; ++i) applyEvent (list.ev[i], vel, ctl, ctlCh);
}

void Engine::chase (const Graph::Node& nd, double at, int off, bool notesOnly)
{
    auto& t = *nd.t;
    if (! nd.events || nd.events->ev.empty()) return;
    std::array<uint8_t, 16 * 128> vel; std::array<int, 130> ctl; int ch = 0;
    stateAt (*nd.events, at, vel, &ctl, ch);
    for (int k = 0; k < 130 && ! notesOnly; ++k)
        if (const int v = ctl[(size_t) k]; v >= 0)
            t.bev.push_back (k == 128 ? TrackRT::BEv { off, (uint8_t) (0xE0 | ch), (uint8_t) (v & 127), (uint8_t) (v >> 7) }
                           : k == 129 ? TrackRT::BEv { off, (uint8_t) (0xD0 | ch), (uint8_t) v, 0 } : TrackRT::BEv { off, (uint8_t) (0xB0 | ch), (uint8_t) k, (uint8_t) v });
    if (t.inst == Inst::Drums) return;                       // Schläge klingen nicht nach
    for (int k = 0; k < 16 * 128; ++k)
        if (vel[(size_t) k] && ! t.sounding[(size_t) k])
        {
            t.bev.push_back ({ off, (uint8_t) (0x90 | (k >> 7)), (uint8_t) (k & 127), vel[(size_t) k] });
            t.sounding[(size_t) k] = true;
        }
}

void Engine::dropStale (const Graph::Node& nd)
{
    auto& t = *nd.t;
    if (! t.sounding.any()) return;
    std::array<uint8_t, 16 * 128> vel {}; int ch = 0;
    if (nd.events) stateAt (*nd.events, beat, vel, nullptr, ch);
    for (int k = 0; k < 16 * 128; ++k) if (t.sounding[(size_t) k] && ! vel[(size_t) k]) t.stale[(size_t) k] = true;
}

void Engine::process (juce::AudioBuffer<float>& out, juce::MidiBuffer& midi, juce::AudioPlayHead* head)
{
    juce::ScopedNoDenormals nd;
    const int n = out.getNumSamples();
    out.clear();
    // Kein Lock: der Zähler ist ungerade, solange dieser Block den Graph benutzt
    struct Cycle
    {
        explicit Cycle (std::atomic<uint64_t>& a) : c (a) { c.fetch_add (1); }
        ~Cycle() { c.fetch_add (1); }
        std::atomic<uint64_t>& c;
    } cycle (cycles);
    cur = live.load();
    if (cur == nullptr || n == 0) return;

    // DAW-Transport hat Vorrang, wenn er läuft
    bool host = false;
    if (head)
        if (auto pos = head->getPosition(); pos && pos->getIsPlaying())
        {
            host = true;
            double fastest = bpm.load();
            if (auto b = pos->getBpm()) { bpm.store (*b); fastest = std::max (fastest, *b); }
            if (auto p = pos->getPpqPosition()) beat = *p;
            // Ein Tempowechsel im Block verschiebt die Position nur um einen Teil des Blocks. Mehr ist ein Sprung oder der Cycle der DAW
            const double off = wasPlaying ? std::abs (beat - expected) : 0;
            if (off > std::max (0.01, 0.75 * n / sr * fastest / 60)) killNotes = chaseNotes = true;
            else if (off > 1e-6) drift = true;
        }
    hostDriving.store (host);
    const double s = seekTo.exchange (-1);
    if (s >= 0 && ! host) { beat = s; killNotes = chaseNotes = true; }
    position.store (beat);                 // schon jetzt: der Lader der Audio-Dateien richtet sich danach
    const bool play = host || playing.load();
    if (wasPlaying && ! play) killNotes = true;
    if (play && ! wasPlaying) chaseNotes = true;
    if (before != cur || drift) { if (play) for (auto& nd : cur->nodes) dropStale (nd); before = cur; }
    wasPlaying = play;

    float* L = out.getWritePointer (0);
    float* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    for (int pos = 0; pos < n; pos += maxBlock)
    {
        const int len = std::min (maxBlock, n - pos);
        job.offset = pos;
        processChunk (L + pos, R ? R + pos : oR.data(), len, midi, pos);
        if (! R) for (int i = 0; i < len; ++i) L[pos + i] = 0.5f * (L[pos + i] + oR[(size_t) i]);
    }
    for (int c = 2; c < out.getNumChannels(); ++c) out.clear (c, 0, n);
    liveIn = nullptr; numLiveIn = 0;
    position.store (beat); expected = beat;
    if (capture.load() && ! playing.load() && tailLeft > 0)
    {
        tailLeft -= n;
        if (tailLeft <= 0) { capture.store (false); exportDone.store (true); }
    }
}

void Engine::routeMidi (const juce::MidiMessage& m, int off, const Seg* segs, int nseg)
{
    const int ch = m.getChannel();
    if (m.isMidiStart()) { playing.store (true); seekTo.store (0); push ({ Start }); return; }
    if (m.isMidiContinue()) { playing.store (true); push ({ Continue }); return; }
    if (m.isMidiStop()) { playing.store (false); push ({ Stop }); return; }
    if (ch < 1) return;

    if (m.isController())
    {
        const int cc = m.getControllerNumber();
        if (learnArmed.load()) { learnArmed.store (false); push ({ Learn, ch, cc, 0, m.getControllerValue() / 127.0f }); return; }
        const int target = ccMap[(size_t) ((ch - 1) * 128 + cc)].load();
        if (target >= 0) { push ({ CC, target, ch, cc, m.getControllerValue() / 127.0f }); return; }
    }

    // Ziel: Spuren mit passendem Kanal, sonst die gewählte Spur
    const auto* raw = m.getRawData();
    const int size = m.getRawDataSize();
    int hits = 0;
    const auto& nodes = cur->nodes;
    for (int i = 0; i < (int) nodes.size(); ++i)
        if (nodes[(size_t) i].t->midiCh.load() == ch) { deliver (i, true, raw, size, off, segs, nseg); ++hits; }
    const int selIdx = sel.load();
    if (hits == 0 && selIdx >= 0 && selIdx < (int) nodes.size() && nodes[(size_t) selIdx].t->midiCh.load() == 0)
        deliver (selIdx, true, raw, size, off, segs, nseg);
}

void Engine::deliver (int idx, bool live, const uint8_t* raw, int size, int off, const Seg* segs, int nseg)
{
    auto& t = *cur->nodes[(size_t) idx].t;
    if (size < 1 || size > 3) return;
    // Tasten spielen bei Keimling den Klang der Tasten (Kanal 4); Noten einer anderen Spur kommen auf Kanal 1 an
    const bool keim = t.inst == Inst::Keimling;
    const auto st = (uint8_t) (keim ? (live ? (raw[0] & 0xF0) | 3 : raw[0]) : live ? raw[0] : raw[0] & 0xF0);
    const int type = st & 0xF0;
    if (type == 0xC0) push ({ Program, idx, size > 1 ? raw[1] : 0 });
    t.bev.push_back ({ off, st, size > 1 ? raw[1] : (uint8_t) 0, size > 2 ? raw[2] : (uint8_t) 0 });
    if (! (recording.load() && (playing.load() || hostDriving.load()) && t.arm.load())) return;
    double b = segs[0].b0;
    for (int k = 0; k < nseg; ++k)
        if (off >= segs[k].s0 && off < segs[k].s1)
            b = segs[k].b0 + (segs[k].b1 - segs[k].b0) * (off - segs[k].s0) / std::max (1, segs[k].s1 - segs[k].s0);
    if (type == 0x90 || type == 0x80)
    {
        const bool on = type == 0x90 && size > 2 && raw[2] > 0;
        push ({ RecNote, idx, raw[1], 0, on ? raw[2] / 127.0f : 0.0f, b });
    }
    else if (type == 0xB0 && size > 2) push ({ RecCtl, idx, raw[1], 0, raw[2] / 127.0f, b });
    else if (type == 0xE0 && size > 2) push ({ RecCtl, idx, 128, 0, (float) ((raw[2] << 7) | raw[1]) / 16383.0f, b });
    else if (type == 0xD0 && size > 1) push ({ RecCtl, idx, 129, 0, raw[1] / 127.0f, b });
}

void Engine::processChunk (float* outL, float* outR, int n, const juce::MidiBuffer& midi, int midiOffset)
{
    const double bpmNow = std::max (1.0, bpm.load());
    const double bps = bpmNow / 60.0 / sr;           // Viertel pro Sample
    const bool host = hostDriving.load(), play = host || playing.load();
    const bool loop = ! host && loopOn.load() && loopEnd.load() > loopStart.load();
    const double ls = loopStart.load(), le = loopEnd.load();

    // Abschnitte im Takt (bei Cycle evtl. zwei)
    Seg segs[2]; int nseg = 1;
    if (play)
    {
        if (loop && beat >= le) beat = ls;
        const double b1 = beat + n * bps;
        if (loop && b1 > le)
        {
            const int k = juce::jlimit (0, n, (int) std::floor ((le - beat) / bps + 1e-4));      // Rundungsfehler: sonst ein Sample zu früh
            segs[0] = { beat, le, 0, k };
            segs[1] = { ls, ls + (n - k) * bps, k, n };
            nseg = 2;
        }
        else segs[0] = { beat, b1, 0, n };
    }
    else segs[0] = { beat, beat, 0, n };

    const auto& nodes = cur->nodes;
    for (auto& nd : nodes) nd.t->bev.clear();
    for (auto& nd : nodes)
        if (auto& t = *nd.t; t.stale.any())
        {
            for (int k = 0; k < 16 * 128; ++k)
                if (t.stale[(size_t) k]) { t.bev.push_back ({ 0, (uint8_t) (0x80 | (k >> 7)), (uint8_t) (k & 127), 0 }); t.sounding[(size_t) k] = false; }
            t.stale.reset();
        }
    if (killNotes) { for (auto& nd : nodes) notesOff (*nd.t, 0); killNotes = false; }

    // Clip-Noten
    if (play)
        for (auto& nd : nodes)
        {
            auto* t = nd.t;
            const auto* ev = nd.events.get();
            for (int k = 0; k < nseg; ++k)
            {
                if (k == 1) notesOff (*t, segs[1].s0);
                if (k == 1 || chaseNotes) chase (nd, segs[k].b0, segs[k].s0);
                else if (drift) chase (nd, segs[k].b0, segs[k].s0, true);      // Noten, die genau in der Lücke beginnen
                if (! ev) continue;
                const auto& v = ev->ev;
                auto it = std::lower_bound (v.begin(), v.end(), segs[k].b0, [] (const Ev& e, double b) { return e.beat < b; });
                for (; it != v.end() && it->beat < segs[k].b1; ++it)
                {
                    const int off = juce::jlimit (segs[k].s0, segs[k].s1 - 1, segs[k].s0 + (int) ((it->beat - segs[k].b0) / bps));
                    static const uint8_t status[] = { 0x80, 0x90, 0xB0, 0xE0, 0xD0 };
                    t->bev.push_back ({ off, (uint8_t) (status[std::min<int> (it->on, 4)] | it->ch), it->note, it->vel });
                    if (it->on <= 1) t->sounding[(size_t) it->ch * 128 + it->note] = it->on != 0;
                }
            }
        }

    if (play) chaseNotes = drift = false;

    // Live-MIDI dieses Abschnitts
    for (const auto meta : midi)
    {
        const int off = meta.samplePosition - midiOffset;
        if (off < 0 || off >= n) continue;
        routeMidi (meta.getMessage(), off, segs, nseg);
    }

    // Metronom
    std::fill (mL.begin(), mL.begin() + n, 0.0f); std::fill (mR.begin(), mR.begin() + n, 0.0f);
    std::fill (aL.begin(), aL.begin() + n, 0.0f); std::fill (aR.begin(), aR.begin() + n, 0.0f);
    std::fill (bL.begin(), bL.begin() + n, 0.0f); std::fill (bR.begin(), bR.begin() + n, 0.0f);
    if (play && metronome.load())
        for (int k = 0; k < nseg; ++k)
            for (double bt = std::ceil (segs[k].b0 - 1e-9); bt < segs[k].b1; bt += 1.0)
            {
                clickBar = std::fmod (bt, 4.0) < 0.001;
                clickPos = -juce::jlimit (0, n - 1, segs[k].s0 + (int) ((bt - segs[k].b0) / bps));
                renderClick (n);
            }
        // Der Klick ist länger als ein kleiner Block und läuft über die Blockgrenze weiter
    if (! clickDone) renderClick (n);
    clickDone = false;

    // Transport für eingebettete Instrumente und VST3s
    playHead.ppq = segs[0].b0; playHead.bpm = bpmNow; playHead.playing = play; playHead.sr = sr;
    playHead.looping = loop; playHead.loopA = ls; playHead.loopB = le;

    const int nt = std::min ((int) nodes.size(), maxTracks);
    job.n = n; job.bpm = bpmNow; job.play = play;
    job.nseg = nseg; for (int k = 0; k < nseg; ++k) job.segs[k] = segs[k];
    findAudible (nt);
    for (int i = 0; i < nt; ++i)
        if (auto& t = *nodes[(size_t) i].t; isBus (t.inst))
        {
            std::fill (t.oL.begin(), t.oL.begin() + n, 0.0f); std::fill (t.oR.begin(), t.oR.begin() + n, 0.0f);
            t.fed = false;
        }

    // Spuren rechnen und mischen, Stufe für Stufe: MIDI-Quellen (z. B. Keimling) vor den Spuren, die ihre Noten
    // spielen, Spuren vor ihren Gruppen und FX-Kanälen. So kommt alles im selben Block an
    for (auto& stage : cur->stages)
    {
        std::copy (stage.begin(), stage.end(), order.begin());
        renderList (order.data(), (int) stage.size());
        for (int k : stage)
        {
            const auto& nd = nodes[(size_t) k];
            auto* t = nd.t;
            if (nd.isSource && t->proc())
                for (const auto meta : t->midi)
                {
                    if (meta.numBytes > 3 || meta.numBytes < 1) continue;
                    for (int j = 0; j < nt; ++j)
                        if (nodes[(size_t) j].src == k)
                            deliver (j, false, meta.data, meta.numBytes, juce::jlimit (0, n - 1, meta.samplePosition), segs, nseg);
                }
            if (t->asleep) continue;
            const bool on = audible[(size_t) k];
            const float* l = t->oL.data(); const float* r = t->oR.data();
            auto send = [&] (Smooth& s, float level, float* x, float* y)
            {
                const float to = on ? faderGain (level) : 0.0f;
                if (to == 0.0f && s.v < 1e-6f) { s.v = 0; return false; }
                for (int i = 0; i < n; ++i) { const float q = s.next (to); x[i] += l[i] * q; y[i] += r[i] * q; }
                return true;
            };
            auto* g = nd.out >= 0 ? nodes[(size_t) nd.out].t : nullptr;
            if (g) g->fed = true;
            juce::FloatVectorOperations::add (g ? g->oL.data() : mL.data(), l, n);
            juce::FloatVectorOperations::add (g ? g->oR.data() : mR.data(), r, n);
            send (t->sa, t->sendA.load(), aL.data(), aR.data());
            send (t->sb, t->sendB.load(), bL.data(), bR.data());
            for (auto& x : nd.sends)
            {
                auto* f = nodes[(size_t) x.to].t;
                if (send (x.s->s, x.s->level.load(), f->oL.data(), f->oR.data())) f->fed = true;
            }
        }
    }

    // feste FX-Kanäle: Hall und Delay
    for (auto* b : { &busA, &busB })
    {
        const auto& fx = b == &busA ? cur->fxA : cur->fxB;
        float* x = b == &busA ? aL.data() : bL.data();
        float* y = b == &busA ? aR.data() : bR.data();
        runFx (fx, x, y, n);
        const float g = b->mute.load() ? 0.0f : faderGain (b->vol.load());
        for (int i = 0; i < n; ++i) { const float q = b->gl.next (g); x[i] *= q; y[i] *= q; mL[(size_t) i] += x[i]; mR[(size_t) i] += y[i]; }
        b->meter (x, y, n);
    }

    // Master
    runFx (cur->fxM, mL.data(), mR.data(), n);
    const float mg = faderGain (master.vol.load());
    for (int i = 0; i < n; ++i)
    {
        const float q = master.gl.next (mg);
        float l = mL[(size_t) i] * q, r = mR[(size_t) i] * q;
        if (! std::isfinite (l)) l = 0;
        if (! std::isfinite (r)) r = 0;
        outL[i] = std::clamp (l, -1.0f, 1.0f); outR[i] = std::clamp (r, -1.0f, 1.0f);
    }
    master.meter (outL, outR, n);

    if (capture.load())
    {
        int s1, n1, s2, n2;
        exFifo.prepareToWrite (n, s1, n1, s2, n2);
        std::copy (outL, outL + n1, exL.begin() + s1); std::copy (outR, outR + n1, exR.begin() + s1);
        std::copy (outL + n1, outL + n1 + n2, exL.begin() + s2); std::copy (outR + n1, outR + n1 + n2, exR.begin() + s2);
        exFifo.finishedWrite (n1 + n2);
    }

    if (play) beat = segs[nseg - 1].b1;
    const double xe = exportEnd.load();
    if (xe >= 0 && play && ! host && beat >= xe)
    {
        playing.store (false); exportEnd.store (-1); killNotes = true;
        tailLeft = (long) (sr * 2.5);     // Ausklingen von Hall und Delay mitschneiden
    }
}

// Solo öffnet alles, was in die Spur fließt (die Spuren einer Gruppe), und alles, wohin ihr Signal weiter läuft
void Engine::findAudible (int nt)
{
    const auto& nodes = cur->nodes;
    bool any = false;
    for (int i = 0; i < nt; ++i) any |= nodes[(size_t) i].t->solo.load();
    for (int i = 0; i < nt; ++i) audible[(size_t) i] = ! any || nodes[(size_t) i].t->solo.load();
    if (any)
    {
        for (auto st = cur->stages.rbegin(); st != cur->stages.rend(); ++st)
            for (int i : *st)
            {
                const auto& nd = nodes[(size_t) i];
                if (nd.out >= 0 && audible[(size_t) nd.out]) audible[(size_t) i] = true;
                for (auto& s : nd.sends) if (audible[(size_t) s.to]) audible[(size_t) i] = true;
            }
        for (auto& stage : cur->stages)
            for (int i : stage)
            {
                const auto& nd = nodes[(size_t) i];
                if (! audible[(size_t) i]) continue;
                if (nd.out >= 0) audible[(size_t) nd.out] = true;
                for (auto& s : nd.sends) audible[(size_t) s.to] = true;
            }
    }
    for (int i = 0; i < nt; ++i) if (nodes[(size_t) i].t->mute.load()) audible[(size_t) i] = false;
}

// Klick des Metronoms ab clickPos (negativ: beginnt erst in diesem Block)
void Engine::renderClick (int n)
{
    clickDone = true;
    const int len = (int) (sr * 0.03);
    if (clickPos >= len) return;
    for (int i = std::max (0, -clickPos); i < n && clickPos + i < len; ++i)
    {
        const float tt = (float) (clickPos + i) / (float) sr;
        const float c = std::sin (2 * kPi * (clickBar ? 1600.0f : 1000.0f) * tt) * std::exp (-tt * 120.0f) * 0.25f;
        mL[(size_t) i] += c; mR[(size_t) i] += c;
    }
    clickPos += n;
}

// Aufgaben verteilen, wenn es sich lohnt; teure Spuren zuerst
void Engine::renderList (int* list, int num)
{
    const auto cost = [this] (int i) { return cur->nodes[(size_t) i].t->costUs; };
    float sum = 0, top = 0;
    for (int i = 0; i < num; ++i) { sum += cost (list[i]); top = std::max (top, cost (list[i])); }
    // Bei wenig Last rechnet der Audio-Thread allein: auf einen Helfer zu warten, den das System
    // gerade unterbricht, wäre riskanter als die gesparte Zeit
    const float from = spreadFrom.load();
    const auto enough = (float) (from * 1e6 * job.n / sr);
    if (pool.size() == 0 || num < 2 || (from > 0 && (sum < enough || sum - top < 60.0f)))
    {
        for (int i = 0; i < num; ++i) renderNode (list[i]);
        return;
    }
    for (int i = 1; i < num; ++i)                 // Einfügesortierung: höchstens 64 Einträge, ohne Speicher
        for (int k = i; k > 0 && cost (list[k]) > cost (list[k - 1]); --k) std::swap (list[k], list[k - 1]);
    ++parallelRuns;
    struct Ctx { Engine* e; const int* list; } c { this, list };
    pool.run ([] (void* x, int i) { auto* k = static_cast<Ctx*> (x); k->e->renderNode (k->list[i]); }, &c, num);
}

void Engine::renderNode (int idx)
{
    const auto& nd = cur->nodes[(size_t) idx];
    auto& t = *nd.t;
    const int n = job.n;
    const auto t0 = juce::Time::getHighResolutionTicks();
    float* L = t.oL.data(); float* R = t.oR.data();

    // Schlafmodus: eingebaute Klänge, die seit 3 s ausgeklungen sind, kosten nichts
    if (nd.canSleep && ! t.fed && t.bev.empty() && t.quiet > (long) (sr * 3) && ! (t.inst == Inst::Audio && (t.monitor.load() || t.arm.load() || t.rec.load() != nullptr || clipsInBlock (nd))))
    {
        if (! t.asleep) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); }
        if (nd.isKey) std::fill (t.key.begin(), t.key.begin() + n, 0.0f);
        t.asleep = true; t.costUs = 0;
        return;
    }
    t.asleep = false;

    if (isBus (t.inst)) t.bev.clear();            // das Signal der Spuren liegt schon im Puffer
    else renderTrack (nd, L, R, n);
    runFx (nd.fx, L, R, n);

    const float g = audible[(size_t) idx] ? faderGain (t.vol.load()) : 0.0f, p = t.pan.load();
    const float tgl = g * std::cos ((p + 1) * kPi / 4) * 1.41421f, tgr = g * std::sin ((p + 1) * kPi / 4) * 1.41421f;
    float pk = 0;
    for (int i = 0; i < n; ++i)
    {
        const float a = std::max (std::abs (L[i]), std::abs (R[i]));
        pk = std::max (pk, a);
        if (nd.isKey) t.key[(size_t) i] = a;
        L[i] *= t.gl.next (tgl); R[i] *= t.gr.next (tgr);
    }
    const bool voices = t.inst == Inst::Synth && t.synth.activeVoices() > 0;
    t.quiet = pk < 1e-5f && ! voices && t.bev.empty() ? t.quiet + n : 0;
    t.meter (L, R, n);
    const auto us = (float) (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1e6);
    t.costUs += (us - t.costUs) * 0.1f;
}

bool Engine::clipsInBlock (const Graph::Node& nd) const
{
    if (! nd.audio || ! job.play) return false;
    for (int k = 0; k < job.nseg; ++k)
        for (auto& r : nd.audio->regions)
            if (r.start < job.segs[k].b1 && r.end > job.segs[k].b0) return true;
    return false;
}

// Audio-Clips zum Signal dazugeben
void Engine::renderAudio (const Graph::Node& nd, float* L, float* R, int n)
{
    auto& t = *nd.t;
    const bool ringing = t.voice.src != nullptr || std::abs (t.fixL) + std::abs (t.fixR) > 1e-6f;
    if (! ringing && ! clipsInBlock (nd)) { t.fixL = t.fixR = t.lastL = t.lastR = 0; return; }

    // Ein Stück, das nicht nahtlos weiterläuft, setzt beim letzten Wert an und gleitet in etwa 3 ms zum neuen Signal
    const auto decay = (float) std::exp (-1.0 / (sr * 0.0007));
    float* const e = t.env.data();
    int done = 0;
    auto piece = [&] (const AudioRegion* r, juce::int64 frame, int to, double clipIn, double clipOut)
    {
        const int len = to - done;
        if (len <= 0) return;
        float* const l = t.wetL.data() + done; float* const q = t.wetR.data() + done;
        std::fill (l, l + len, 0.0f); std::fill (q, q + len, 0.0f);
        bool jump = r ? t.voice.src != r->src.get() || t.voice.frame != frame || t.voice.gain != r->gain : t.voice.src != nullptr;
        if (r)
        {
            // clipIn/clipOut: Samples seit Clip-Anfang bzw. bis Clip-Ende am ersten Sample
            const double fi = r->fadeIn * sr, fo = r->fadeOut * sr;
            for (int i = 0; i < len; ++i)
            {
                float g = r->gain;
                if (clipIn + i < fi) g *= std::sin (0.5f * kPi * (float) std::max (0.0, (clipIn + i) / fi));
                if (clipOut - i < fo) g *= std::sin (0.5f * kPi * (float) std::max (0.0, (clipOut - i) / fo));
                e[i] = g;
            }
            if (offline.load())
                for (int tries = 0; tries < 2000 && ! (r->src->has (frame) && r->src->has (frame + len - 1)); ++tries) juce::Thread::sleep (1);
            const bool complete = r->src->add (frame, len, e, l, q);
            jump |= ! complete;                      // noch nicht geladen: Lücke ohne Knacksen
            t.voice.src = complete ? r->src.get() : nullptr; t.voice.frame = frame + len; t.voice.gain = r->gain;
        }
        else t.voice.src = nullptr;
        if (jump) { t.fixL = t.lastL - l[0]; t.fixR = t.lastR - q[0]; }
        for (int i = 0; i < len; ++i)
        {
            l[i] += t.fixL; q[i] += t.fixR;
            t.fixL *= decay; t.fixR *= decay;
            L[done + i] += l[i]; R[done + i] += q[i];
        }
        t.lastL = l[len - 1]; t.lastR = q[len - 1];
        done = to;
    };

    if (nd.audio && job.play)
        for (int k = 0; k < job.nseg; ++k)
        {
            const auto& s = job.segs[k];
            if (s.s1 <= s.s0) continue;
            const double bps = job.bpm / 60.0 / sr;
            const auto& rs = nd.audio->regions;
            auto at = [&] (double beat) { return (int) std::clamp (std::ceil ((beat - s.b0) / bps - 0.4142), 0.0, (double) (s.s1 - s.s0)) + s.s0; };
            for (auto it = std::partition_point (rs.begin(), rs.end(), [&] (const AudioRegion& r) { return r.end <= s.b0; }); it != rs.end() && it->start < s.b1; ++it)
            {
                const int a = at (it->start), b = at (it->end);
                if (b <= a) continue;
                piece (nullptr, 0, a, 0, 0);
                // 0.4142 statt 0.5: Clip-Anfänge genau zwischen zwei Samples runden in jedem Block gleich
                const auto frame = (juce::int64) std::floor ((s.b0 - it->anchorBeat) / bps + it->anchorSec * sr + 0.4142) + (a - s.s0);
                piece (&*it, frame, b, (s.b0 - it->clipStart) / bps + (a - s.s0), (it->clipEnd - s.b0) / bps - (a - s.s0));
            }
        }
    piece (nullptr, 0, n, 0, 0);
}

void Engine::renderTrack (const Graph::Node& nd, float* L, float* R, int n)
{
    auto& t = *nd.t;
    t.takePatch();
    if (offline.load (std::memory_order_relaxed)) t.synth.provide();   // a bounce does not wait for the timer
    auto& ev = t.bev;
    // Einfügesortierung: stabil, die Liste ist fast sortiert. std::stable_sort würde hier Speicher anfordern
    for (size_t i = 1; i < ev.size(); ++i)
        if (ev[i].off < ev[i - 1].off)
        {
            const auto e = ev[i]; size_t k = i;
            for (; k > 0 && e.off < ev[k - 1].off; --k) ev[k] = ev[k - 1];
            ev[k] = e;
        }

    if (t.inst == Inst::Audio)
    {
        const int a = t.input.load(), b = t.inStereo.load() ? a + 1 : a;
        const bool there = liveIn != nullptr && a >= 0 && a < numLiveIn && liveIn[a] != nullptr;
        const float* x = there ? liveIn[a] + job.offset : nullptr;
        const float* y = there && b < numLiveIn && liveIn[b] != nullptr ? liveIn[b] + job.offset : x;
        if (auto* rec = t.rec.load(); rec != nullptr && job.play && recording.load())
            for (int k = 0; k < job.nseg; ++k)
            {
                const auto& s = job.segs[k];
                rec->write (x ? x + s.s0 : nullptr, y ? y + s.s0 : nullptr, s.s1 - s.s0, s.b0, s.b1);
            }
        if (t.arm.load())
        {
            float pk = 0;
            for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (x ? std::abs (x[i]) : 0.0f, y ? std::abs (y[i]) : 0.0f));
            if (pk > t.inPeak.load()) t.inPeak.store (pk);
        }
        const float g = t.monitor.load() ? 1.0f : 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float q = t.mon.next (g);
            L[i] = x ? x[i] * q : 0.0f; R[i] = y ? y[i] * q : 0.0f;
        }
        renderAudio (nd, L, R, n);
        return;
    }

    if (t.inst == Inst::Plugin || t.inst == Inst::Keimling)
    {
        std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f);
        auto* p = t.proc();
        if (! p || n > t.pbuf.getNumSamples()) { t.midi.clear(); return; }
        t.midi.clear();
        for (auto& e : ev)
        {
            const int size = juce::MidiMessage::getMessageLengthFromFirstByte (e.st);
            const uint8_t d[3] = { e.st, e.d1, e.d2 };
            t.midi.addEvent (d, size, e.off);
        }
        t.pbuf.clear();
        juce::AudioBuffer<float> view (t.pbuf.getArrayOfWritePointers(), t.pbuf.getNumChannels(), n);
        const juce::ScopedTryLock tl (p->getCallbackLock());
        if (! tl.isLocked() || p->isSuspended()) { t.midi.clear(); return; }
        p->processBlock (view, t.midi);      // danach enthält t.midi die MIDI-Ausgabe (z. B. Keimling-Noten)
        std::copy (t.pbuf.getReadPointer (0), t.pbuf.getReadPointer (0) + n, L);
        if (t.pbuf.getNumChannels() > 1 && p->getTotalNumOutputChannels() > 1) std::copy (t.pbuf.getReadPointer (1), t.pbuf.getReadPointer (1) + n, R);
        else std::copy (L, L + n, R);
        return;
    }

    int pos = 0;
    auto renderTo = [&] (int end)
    {
        if (end <= pos) return;
        if (t.inst == Inst::Drums) t.drums.render (L + pos, R + pos, end - pos);
        else t.synth.render (L + pos, R + pos, end - pos);
        pos = end;
    };
    for (auto& e : ev)
    {
        renderTo (e.off);
        const int type = e.st & 0xF0;
        const bool on = type == 0x90 && e.d2 > 0, off = type == 0x80 || (type == 0x90 && e.d2 == 0);
        if (on)
        {
            t.sustained[e.d1] = false;
            if (t.inst == Inst::Drums) t.drums.noteOn (e.d1, e.d2 / 127.0f);
            else t.synth.noteOn (e.d1, e.d2 / 127.0f);
        }
        else if (off)
        {
            if (t.inst == Inst::Synth)
            {
                if (t.sustain) t.sustained[e.d1] = true;
                else t.synth.noteOff (e.d1);
            }
        }
        else if (type == 0xB0)
        {
            if (e.d1 == 64)
            {
                t.sustain = e.d2 >= 64;
                if (! t.sustain)
                    for (int k = 0; k < 128; ++k)
                        if (t.sustained[(size_t) k]) { t.synth.noteOff (k); t.sustained[(size_t) k] = false; }
            }
            else if (e.d1 == 120 || e.d1 == 123) { t.synth.allNotesOff(); t.drums.allOff(); }
        }
    }
    renderTo (n);
}
} // namespace st
