#include "Engine.h"
#include <algorithm>
#include <cmath>

namespace st
{
static constexpr float kPi = 3.14159265358979f;

std::shared_ptr<const EventList> buildEvents (const Track& t)
{
    auto e = std::make_shared<EventList>();
    for (auto& c : t.clips)
    {
        if (c.mute) continue;
        for (auto& n : c.notes)
        {
            if (n.t >= c.len || n.t < 0) continue;
            const double on = c.start + n.t, off = c.start + std::min (n.t + n.len, c.len);
            const auto vel = (uint8_t) juce::jlimit (1, 127, (int) std::lround (n.vel * 127));
            e->ev.push_back ({ on, 1, (uint8_t) n.pitch, vel });
            e->ev.push_back ({ std::max (on + 0.001, off - 0.0005), 0, (uint8_t) n.pitch, 0 });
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
    std::sort (e->ev.begin(), e->ev.end(), [] (const Ev& a, const Ev& b)
               { return a.beat != b.beat ? a.beat < b.beat : (a.on == 0 ? 0 : a.on == 1 ? 2 : 1) < (b.on == 0 ? 0 : b.on == 1 ? 2 : 1); });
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

void FxRT::process (float* L, float* R, int n, double bpm)
{
    if (bypass.load (std::memory_order_relaxed)) return;
    if (fx) { fx->bpm = bpm; fx->process (L, R, n); return; }
    if (plug && n <= buf.getNumSamples())
    {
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

void ChannelRT::runFx (float* L, float* R, int n, double bpm) { for (auto& f : fx) f->process (L, R, n, bpm); }

void ChannelRT::meter (const float* L, const float* R, int n)
{
    float a = 0, b = 0;
    for (int i = 0; i < n; ++i) { a = std::max (a, std::abs (L[i])); b = std::max (b, std::abs (R[i])); }
    if (a > peakL.load (std::memory_order_relaxed)) peakL.store (a, std::memory_order_relaxed);
    if (b > peakR.load (std::memory_order_relaxed)) peakR.store (b, std::memory_order_relaxed);
}

void TrackRT::prepare (double sr, int block)
{
    synth.prepare (sr);
    drums.prepare (sr);
    bev.reserve (4096);
    midi.ensureSize (8192);
    if (auto* p = proc())
    {
        p->setRateAndBufferSizeDetails (sr, block);
        p->prepareToPlay (sr, block);
        pbuf.setSize (std::max (2, std::max (p->getTotalNumInputChannels(), p->getTotalNumOutputChannels())), block);
    }
    for (auto& f : fx) f->prepare (sr, block);
    sounding.reset(); sustained.reset(); sustain = false;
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
    const juce::ScopedLock l (lock);
    sr = rate; maxBlock = std::max (32, std::min (block, 4096));
    for (auto* v : { &tL, &tR, &aL, &aR, &bL, &bR, &mL, &mR, &oR }) v->assign ((size_t) maxBlock, 0.0f);
    for (auto* t : tracks) t->prepare (sr, maxBlock);
    for (auto* c : { &busA, &busB, &master }) for (auto& f : c->fx) f->prepare (sr, maxBlock);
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
    for (int k = 0; k < 128; ++k)
        if (t.sounding[(size_t) k]) t.bev.push_back ({ off, 0x80, (uint8_t) k, 0 });
    t.sounding.reset();
    if (t.sustain) { t.bev.push_back ({ off, 0xB0, 64, 0 }); }
}

void Engine::process (juce::AudioBuffer<float>& out, juce::MidiBuffer& midi, juce::AudioPlayHead* head)
{
    juce::ScopedNoDenormals nd;
    const int n = out.getNumSamples();
    out.clear();
    const juce::ScopedTryLock tl (lock);
    if (! tl.isLocked()) return;          // gerade Strukturänderung: ein Block Stille

    // DAW-Transport hat Vorrang, wenn er läuft
    bool host = false;
    if (head)
        if (auto pos = head->getPosition(); pos && pos->getIsPlaying())
        {
            host = true;
            if (auto p = pos->getPpqPosition()) beat = *p;
            if (auto b = pos->getBpm()) bpm.store (*b);
        }
    hostDriving.store (host);
    const double s = seekTo.exchange (-1);
    if (s >= 0 && ! host) { beat = s; killNotes = true; }
    const bool play = host || playing.load();
    if (wasPlaying && ! play) killNotes = true;
    wasPlaying = play;

    float* L = out.getWritePointer (0);
    float* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    for (int pos = 0; pos < n; pos += maxBlock)
    {
        const int len = std::min (maxBlock, n - pos);
        processChunk (L + pos, R ? R + pos : oR.data(), len, midi, pos);
        if (! R) for (int i = 0; i < len; ++i) L[pos + i] = 0.5f * (L[pos + i] + oR[(size_t) i]);
    }
    for (int c = 2; c < out.getNumChannels(); ++c) out.clear (c, 0, n);
    position.store (beat);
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
    for (int i = 0; i < (int) tracks.size(); ++i)
        if (tracks[(size_t) i]->midiCh.load() == ch) { deliver (i, raw, size, off, segs, nseg); ++hits; }
    const int selIdx = sel.load();
    if (hits == 0 && selIdx >= 0 && selIdx < (int) tracks.size() && tracks[(size_t) selIdx]->midiCh.load() == 0)
        deliver (selIdx, raw, size, off, segs, nseg);
}

void Engine::deliver (int idx, const uint8_t* raw, int size, int off, const Seg* segs, int nseg)
{
    auto& t = *tracks[(size_t) idx];
    if (size < 1 || size > 3) return;
    const uint8_t st = raw[0];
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
            const int k = juce::jlimit (0, n, (int) std::floor ((le - beat) / bps));
            segs[0] = { beat, le, 0, k };
            segs[1] = { ls, ls + (n - k) * bps, k, n };
            nseg = 2;
        }
        else segs[0] = { beat, b1, 0, n };
    }
    else segs[0] = { beat, beat, 0, n };

    for (auto* t : tracks) t->bev.clear();
    if (killNotes) { for (auto* t : tracks) notesOff (*t, 0); killNotes = false; }

    // Clip-Noten
    if (play)
        for (auto* t : tracks)
        {
            auto ev = t->events;
            for (int k = 0; k < nseg; ++k)
            {
                if (k == 1) notesOff (*t, segs[1].s0);
                if (! ev) continue;
                const auto& v = ev->ev;
                auto it = std::lower_bound (v.begin(), v.end(), segs[k].b0, [] (const Ev& e, double b) { return e.beat < b; });
                for (; it != v.end() && it->beat < segs[k].b1; ++it)
                {
                    const int off = juce::jlimit (segs[k].s0, segs[k].s1 - 1, segs[k].s0 + (int) ((it->beat - segs[k].b0) / bps));
                    static const uint8_t status[] = { 0x80, 0x90, 0xB0, 0xE0, 0xD0 };
                    t->bev.push_back ({ off, status[std::min<int> (it->on, 4)], it->note, it->vel });
                    if (it->on <= 1) t->sounding[it->note] = it->on != 0;
                }
            }
        }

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
        {
            const double first = std::ceil (segs[k].b0 - 1e-9);
            for (double bt = first; bt < segs[k].b1; bt += 1.0)
            {
                const int off = segs[k].s0 + (int) ((bt - segs[k].b0) / bps);
                const bool bar = std::fmod (bt, 4.0) < 0.001;
                for (int i = std::max (0, off); i < n && i < off + (int) (sr * 0.03); ++i)
                {
                    const float tt = (float) (i - off) / (float) sr;
                    const float c = std::sin (2 * kPi * (bar ? 1600.0f : 1000.0f) * tt) * std::exp (-tt * 120.0f) * 0.25f;
                    mL[(size_t) i] += c; mR[(size_t) i] += c;
                }
            }
        }

    // Transport für eingebettete Instrumente
    playHead.ppq = segs[0].b0; playHead.bpm = bpmNow; playHead.playing = play;

    // Reihenfolge: MIDI-Quellen (z. B. Keimling) zuerst, damit ihre Noten im selben Block ankommen
    const int nt = (int) tracks.size();
    isSource.assign ((size_t) nt, 0);
    for (auto* t : tracks) { const int s = t->srcIdx.load(); if (s >= 0 && s < nt) isSource[(size_t) s] = 1; }
    order.clear();
    for (int i = 0; i < nt; ++i) if (isSource[(size_t) i]) order.push_back (i);
    for (int i = 0; i < nt; ++i) if (! isSource[(size_t) i]) order.push_back (i);

    // Spuren
    bool anySolo = false;
    for (auto* t : tracks) anySolo |= t->solo.load();
    for (int idx : order)
    {
        auto* t = tracks[(size_t) idx];
        renderTrack (*t, tL.data(), tR.data(), n);
        if (isSource[(size_t) idx] && t->proc())
            for (const auto meta : t->midi)
            {
                const auto& m = meta.getMessage();
                if (m.getRawDataSize() > 3 || m.isSysEx()) continue;
                for (int j = 0; j < nt; ++j)
                    if (tracks[(size_t) j]->srcIdx.load() == idx)
                        deliver (j, m.getRawData(), m.getRawDataSize(), juce::jlimit (0, n - 1, meta.samplePosition), segs, nseg);
            }
        t->runFx (tL.data(), tR.data(), n, bpmNow);
        const bool audible = ! t->mute.load() && (! anySolo || t->solo.load());
        const float g = audible ? faderGain (t->vol.load()) : 0.0f, p = t->pan.load();
        const float tgl = g * std::cos ((p + 1) * kPi / 4) * 1.41421f, tgr = g * std::sin ((p + 1) * kPi / 4) * 1.41421f;
        const float sa = audible ? faderGain (t->sendA.load()) : 0.0f, sb = audible ? faderGain (t->sendB.load()) : 0.0f;
        for (int i = 0; i < n; ++i)
        {
            t->gl += (tgl - t->gl) * 0.005f; t->gr += (tgr - t->gr) * 0.005f;
            tL[(size_t) i] *= t->gl; tR[(size_t) i] *= t->gr;
        }
        t->meter (tL.data(), tR.data(), n);
        for (int i = 0; i < n; ++i)
        {
            mL[(size_t) i] += tL[(size_t) i]; mR[(size_t) i] += tR[(size_t) i];
            aL[(size_t) i] += tL[(size_t) i] * sa; aR[(size_t) i] += tR[(size_t) i] * sa;
            bL[(size_t) i] += tL[(size_t) i] * sb; bR[(size_t) i] += tR[(size_t) i] * sb;
        }
    }

    // FX-Kanäle
    for (auto* b : { &busA, &busB })
    {
        float* x = b == &busA ? aL.data() : bL.data();
        float* y = b == &busA ? aR.data() : bR.data();
        b->runFx (x, y, n, bpmNow);
        const float g = b->mute.load() ? 0.0f : faderGain (b->vol.load());
        for (int i = 0; i < n; ++i) { x[i] *= g; y[i] *= g; mL[(size_t) i] += x[i]; mR[(size_t) i] += y[i]; }
        b->meter (x, y, n);
    }

    // Master
    master.runFx (mL.data(), mR.data(), n, bpmNow);
    const float mg = faderGain (master.vol.load());
    for (int i = 0; i < n; ++i)
    {
        float l = mL[(size_t) i] * mg, r = mR[(size_t) i] * mg;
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

void Engine::renderTrack (TrackRT& t, float* L, float* R, int n)
{
    auto& ev = t.bev;
    std::stable_sort (ev.begin(), ev.end(), [] (const TrackRT::BEv& a, const TrackRT::BEv& b) { return a.off < b.off; });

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
