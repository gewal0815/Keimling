#include "Synth.h"
#include <algorithm>

namespace km
{
static constexpr float kPi = 3.14159265358979f, k2Pi = 6.28318530717959f;
static constexpr int kCtl = 16;   // Modulation alle 16 Samples

Mapped mapGenome (const Genome& g)
{
    Mapped m;
    for (int i = 0; i < NG; ++i) m.m[i] = mapGene (geneDefs()[(size_t) i], g[(size_t) i]);
    return m;
}

// ---------- Hüllkurve ----------
void Synth::Env::set (float A, float D, float S, float R, float rate)
{
    ai = 1.0f / std::max (1.0f, A * rate);
    dc = std::exp (-5.0f / std::max (1.0f, D * rate));
    rc = std::exp (-5.0f / std::max (1.0f, R * rate));
    s = S;
}

float Synth::Env::tick()
{
    switch (st)
    {
        case 1: v += ai; if (v >= 1) { v = 1; st = 2; } break;
        case 2: v = s + (v - s) * dc; if (std::abs (v - s) < 1e-4f) { v = s; st = 3; } break;
        case 3: v = s; break;
        case 4: v *= rc; if (v < 1e-5f) { v = 0; st = 0; } break;
        default: break;
    }
    return v;
}

// ---------- Filter (TPT State Variable) ----------
void Synth::Svf::set (float fc, float res, float rate)
{
    fc = std::clamp (fc, 20.0f, rate * 0.45f);
    g = std::tan (kPi * fc / rate);
    k = 2.0f - 1.96f * std::clamp (res, 0.0f, 1.0f);
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

float Synth::Svf::proc (float x, int c, int type)
{
    float v3 = x - s2[c];
    float v1 = a1 * s1[c] + a2 * v3;
    float v2 = s2[c] + a2 * s1[c] + a3 * v3;
    s1[c] = 2 * v1 - s1[c];
    s2[c] = 2 * v2 - s2[c];
    if (type == 0) return v2;
    if (type == 1) return v1 * k;
    return x - k * v1 - v2;
}

// ---------- Oszillatoren ----------
static inline float blep (float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

// sin (2 pi ph) für ph in 0..1, Fehler unter 1e-7, deutlich schneller als std::sin
static inline float sin2pi (float ph)
{
    float a = 0.5f - ph;
    if (a > 0.25f) a = 0.5f - a; else if (a < -0.25f) a = -0.5f - a;
    const float z = k2Pi * a, q = z * z;
    return z * (1.0f + q * (-1.0f / 6 + q * (1.0f / 120 + q * (-1.0f / 5040 + q * (1.0f / 362880 - q / 39916800)))));
}

static inline float shape (int k, float ph, float dt)
{
    switch (k)
    {
        case 0: return sin2pi (ph);
        case 1: return 4.0f * std::abs (ph - 0.5f) - 1.0f;
        case 2: return 2.0f * ph - 1.0f - blep (ph, dt);
        default:
        {
            float p2 = ph + 0.5f; if (p2 >= 1) p2 -= 1;
            return (ph < 0.5f ? 1.0f : -1.0f) + blep (ph, dt) - blep (p2, dt);
        }
    }
}

static inline float morph (float w, float ph, float dt)
{
    w = std::clamp (w, 0.0f, 3.0f);
    int k = std::min (2, (int) w);
    float f = w - (float) k;
    float a = shape (k, ph, dt);
    if (f < 0.001f) return a;
    return a + (shape (k + 1, ph, dt) - a) * f;
}

static inline void advance (float& ph, float inc)
{
    ph += inc;
    ph -= std::floor (ph);
}

// ---------- Synth ----------
void Synth::prepare (double rate)
{
    sr = rate;
    for (auto& v : voices) v = Voice {};
    for (int c = 0; c < 2; ++c)
    {
        chBuf[c].assign ((size_t) (sr * 0.05) + 4, 0.0f);
        echoBuf[c].assign ((size_t) (sr * 1.6) + 4, 0.0f);
        echoLp[c] = 0;
    }
    chPos = echoPos = 0;
    idle = true; quiet = 0;
    bend = mod = pressure = vib = 0; sustain = false;
    snap();
    echoTime = cur.m[ET] * 0.001f * (float) sr;
}

void Synth::setPatch (const Genome& g) { tgt = g; moving = true; }

void Synth::snap() { now = tgt; cur = mapGenome (now); moving = false; }

static bool isSwitch (int gene) { return geneDefs()[(size_t) gene].map == Map::Step; }

void Synth::glide()
{
    const float k = 1.0f - std::exp (-(float) (kCtl * 2) / (0.008f * (float) sr));
    bool more = false, envs = false;
    bool ch[NG] {};
    for (int i = 0; i < NG; ++i)
    {
        const auto g = (size_t) i;
        if (now[g] == tgt[g]) continue;
        const float d = tgt[g] - now[g];
        if (isSwitch (i) || std::abs (d) < 1e-4f) now[g] = tgt[g];
        else { now[g] += d * k; more = true; }
        cur.m[i] = mapGene (geneDefs()[g], now[g]);
        ch[i] = ! isSwitch (i);
        envs |= i >= AA && i <= MR;
    }
    for (auto& v : voices)
        if (v.active)
        {
            for (int i = 0; i < NG; ++i) if (ch[i]) v.p.m[i] = cur.m[i];
            if (envs) setEnvs (v);
        }
    moving = more;
}

void Synth::setEnvs (Voice& v)
{
    auto& m = v.p.m;
    const float rate = (float) sr, crate = (float) sr / kCtl;
    v.amp.set (m[AA], m[AD], m[AS], m[AR], rate);
    v.fenv.set (m[FA], m[FD], m[FS], m[FR], crate);
    v.menv.set (m[MA], m[MD], m[MS], m[MR], crate);
}

void Synth::setSustain (bool on)
{
    sustain = on;
    if (on) return;
    for (auto& v : voices)
        if (v.held) { v.held = false; v.amp.off(); v.fenv.off(); v.menv.off(); }
}

int Synth::activeVoices() const
{
    int n = 0;
    for (auto& v : voices) n += v.active ? 1 : 0;
    return n;
}

float Synth::lfoShape (int s, float ph, float& sh, uint32_t& rng, bool wrapped)
{
    switch (s)
    {
        case 0: return std::sin (k2Pi * ph);
        case 1: return 4.0f * std::abs (ph - 0.5f) - 1.0f;
        case 2: return 2.0f * ph - 1.0f;
        case 3: return ph < 0.5f ? 1.0f : -1.0f;
        default: if (wrapped) sh = randf (rng) * 2 - 1; return sh;
    }
}

void Synth::noteOn (int note, float velocity)
{
    if (note < 0 || note > 127) return;
    if (body != nullptr && body->poly)
    {
        // A strummed chord goes on being one chord.
        for (auto& x : voices)
            if (x.active && x.body == body && x.amp.st != 4 && x.age16 * kCtl < (int) (0.08 * sr)) { x.keys.set ((size_t) note); return; }
        waiting.set ((size_t) note);
        waitingVel = std::max (waitingVel, velocity);
        idle = false; quiet = 0;
        return;
    }
    start (note, velocity, {});
}

void Synth::startChord()
{
    const auto keys = waiting;
    const float vel = waitingVel;
    waiting.reset();
    waitingVel = 0;
    for (int n = 0; n < 128; ++n)
        if (keys[(size_t) n]) { start (n, vel, keys); return; }
}

void Synth::start (int note, float velocity, const std::bitset<128>& keys)
{
    if (moving && activeVoices() == 0) snap();     // nichts klingt: neuer Klang ab der ersten Note
    idle = false; quiet = 0;
    Voice* v = nullptr;
    if (body != nullptr)
    {
        // The same note again: the old one fades quickly, the new one starts with its attack on another voice.
        for (auto& x : voices)
            if (x.active && x.body != nullptr && x.note == note) { x.amp.st = 4; x.amp.rc = std::exp (-5.0f / (0.012f * (float) sr)); x.note = -1; x.keys.reset(); }
    }
    else for (auto& x : voices) if (x.active && x.note == note) { v = &x; break; }
    if (! v) for (auto& x : voices) if (! x.active) { v = &x; break; }
    if (! v)
    {
        Voice* oldest = nullptr;
        for (auto& x : voices)
            if (x.amp.st == 4 && (! oldest || x.age < oldest->age)) oldest = &x;
        if (! oldest)
            for (auto& x : voices) if (! oldest || x.age < oldest->age) oldest = &x;
        v = oldest;
    }

    const bool retrig = v->active;
    v->p = cur;
    for (int i = 0; i < NG; ++i) if (isSwitch (i)) v->p.m[i] = mapGene (geneDefs()[(size_t) i], tgt[(size_t) i]);
    v->held = false;
    auto& m = v->p.m;
    v->active = true;
    v->note = note;
    v->vel = velocity;
    v->age = ++counter;
    v->rng = (uint32_t) (counter * 2654435761u + 7u);
    const bool sampled = v->body != nullptr || body != nullptr;
    if (v->body != body) v->body = body;
    v->keys = keys;
    v->pos = 0;
    v->age16 = 0;
    if (body != nullptr)
    {
        unsigned pcs = 0;
        for (int n = 0; n < 128; ++n) if (keys[(size_t) n]) pcs |= 1u << (n % 12);
        v->shift = pcs != 0 ? body->shiftFor (pcs, note) : body->shiftFor (note);
        if (! body->tonal || body->poly) lastPitch = -1;        // no glide between snippets that are not single notes
        if (activeVoices() <= 1) crossNow = crossTo;
    }
    v->velGain = 1.0f - m[VEL] + m[VEL] * velocity;
    v->pitch = (m[GL] > 0.001f && lastPitch >= 0) ? lastPitch : (float) note;
    lastPitch = (float) note;

    setEnvs (*v);
    if (! retrig || sampled)          // a snippet always starts with its attack
    {
        v->amp.v = v->fenv.v = v->menv.v = 0;
        for (auto& p : v->ph1) p = randf (v->rng);
        v->ph2 = v->ph3 = v->phs = 0;
        v->l1ph = v->l2ph = 0;
        v->nlp = 0;
        v->f1 = Svf {}; v->f1b = Svf {}; v->f2 = Svf {};
        for (int o = 0; o < 3; ++o) { v->drift[o] = 0; v->driftFix[o] = (randf (v->rng) * 2 - 1); }
    }
    v->amp.on(); v->fenv.on(); v->menv.on();
    v->ctr = 0;
}

void Synth::noteOff (int note)
{
    if (note < 0 || note > 127) return;
    if (waiting.any() && waiting[(size_t) note]) startChord();
    for (auto& v : voices)
        if (v.active && (v.keys.any() ? v.keys[(size_t) note] : v.note == note) && v.amp.st != 4)
        {
            v.keys.reset ((size_t) note);
            if (v.keys.any()) continue;                 // other notes of the chord still hold it
            if (sustain) v.held = true;
            else { v.amp.off(); v.fenv.off(); v.menv.off(); }
        }
}

void Synth::allNotesOff()
{
    waiting.reset();
    waitingVel = 0;
    for (auto& v : voices) { v.held = false; v.amp.off(); v.fenv.off(); v.menv.off(); }
}

void Synth::control (Voice& v)
{
    auto& m = v.p.m;
    const float rate = (float) sr, step = (float) kCtl / rate;

    const float fe = v.fenv.tick(), me = v.menv.tick();

    bool w1 = false, w2 = false;
    v.l1ph += m[L1R] * step; if (v.l1ph >= 1) { v.l1ph -= std::floor (v.l1ph); w1 = true; }
    v.l2ph += m[L2R] * step; if (v.l2ph >= 1) { v.l2ph -= std::floor (v.l2ph); w2 = true; }
    v.l1v = lfoShape ((int) m[L1S], v.l1ph, v.sh1, v.rng, w1);
    v.l2v = lfoShape ((int) m[L2S], v.l2ph, v.sh2, v.rng, w2);

    if (m[GL] > 0.001f) v.pitch += ((float) v.note - v.pitch) * (1.0f - std::exp (-step * 3.0f / m[GL]));
    else v.pitch = (float) v.note;

    const float pm = me * m[MP] + v.l1v * m[L1P] / 100.0f + bend + vib;      // Halbtöne
    ++v.age16;
    if (v.body != nullptr)
        v.inc = std::pow (2.0, (double) (v.shift + v.pitch - (float) v.note + pm) / 12.0) * v.body->rate / sr;
    const float base = 440.0f * std::pow (2.0f, (v.pitch + pm - 69.0f) / 12.0f);
    // Analog-Drift: fester Versatz pro Note plus langsames Wandern, bis ±8 Cent
    for (int o = 0; o < 3; ++o)
        v.drift[o] = std::clamp (v.drift[o] + (randf (v.rng) - 0.5f) * 0.06f, -1.0f, 1.0f);
    auto dr = [&] (int o) { return m[DFT] * (v.driftFix[o] * 5.0f + v.drift[o] * 3.0f); };
    auto oscF = [&] (int o, int s, int f, int k) { return base * std::pow (2.0f, m[o] + m[s] / 12.0f + (m[f] + dr (k)) / 1200.0f); };

    const float f1 = oscF (O1O, O1S, O1F, 0), f2 = oscF (O2O, O2S, O2F, 1), f3 = oscF (O3O, O3S, O3F, 2);
    const int nU = std::clamp ((int) m[O1U], 1, 7);
    for (int i = 0; i < nU; ++i)
    {
        const float pos = nU == 1 ? 0.0f : (float) i / (float) (nU - 1) * 2.0f - 1.0f;
        v.inc1[i] = f1 * std::pow (2.0f, pos * m[O1D] / 1200.0f) / rate;
        const float pan = pos * m[SP];
        v.uL[i] = std::cos ((pan + 1) * kPi / 4);
        v.uR[i] = std::sin ((pan + 1) * kPi / 4);
    }
    v.uNorm = 1.0f / std::sqrt ((float) nU);
    v.inc2 = f2 / rate; v.inc3 = f3 / rate; v.incs = f1 * 0.5f / rate;
    v.fmIdx = m[FM] + me * m[MF] * 4.0f;

    v.w1 = m[O1W] + v.l2v * m[L2W] * 1.5f;
    v.w2 = m[O2W]; v.w3 = m[O3W];

    const float kt = m[F1K] * ((float) v.note - 60.0f) / 12.0f;
    const float velOct = m[VF] * (v.vel - 0.7f) * 3.0f;     // Anschlag öffnet das Filter
    const float fc1 = m[F1C] * std::pow (2.0f, fe * m[F1E] + v.l1v * m[L1C] + kt + velOct + pressure * 2.0f);
    v.f1.set (fc1, m[F1R], rate);
    if (m[F1S] > 0.5f) v.f1b.set (fc1, m[F1R] * 0.35f, rate);
    v.f2.set (m[F2C] * std::pow (2.0f, kt), m[F2R], rate);

    v.ampMod = 1.0f - m[L1A] * (0.5f - 0.5f * v.l1v);
    const float pan = std::clamp (v.l2v * m[L2N], -1.0f, 1.0f);
    v.panL = std::cos ((pan + 1) * kPi / 4) * 1.4142f;
    v.panR = std::sin ((pan + 1) * kPi / 4) * 1.4142f;
}

void Synth::render (float* L, float* R, int n)
{
    std::fill (L, L + n, 0.0f);
    std::fill (R, R + n, 0.0f);
    if (idle) { if (moving) snap(); return; }
    if (waiting.any()) startChord();

    // In kurzen Stücken, damit Regler und Spielhilfen fein genug wirken
    for (int from = 0; from < n; )
    {
        const int len = std::min (kCtl * 2, n - from);
        if (moving) glide();
        crossNow += (crossTo - crossNow) * (1.0f - std::exp (-(float) (kCtl * 2) / (0.02f * (float) sr)));
        if (mod > 0.0f)
        {
            vibPh += 5.5f * (float) len / (float) sr; if (vibPh >= 1) vibPh -= 1;
            vib = sin2pi (vibPh) * mod * 0.5f;
        }
        else vib = 0;
        renderVoices (L + from, R + from, len);
        from += len;
    }
    renderFx (L, R, n);
}

// One stereo sample between four points, own and crossed version blended. false = played to the end.
static inline bool readSample (const Body& b, double pos, float cross, float& l, float& r)
{
    const int i = (int) pos, n = b.size();
    if (i + 1 >= n) return false;
    const float f = (float) (pos - i), f2 = f * f, f3 = f2 * f;
    const float w0 = -0.5f * f3 + f2 - 0.5f * f, w1 = 1.5f * f3 - 2.5f * f2 + 1.0f, w2 = -1.5f * f3 + 2.0f * f2 + 0.5f * f, w3 = 0.5f * f3 - 0.5f * f2;
    const int a = i > 0 ? i - 1 : 0;
    int d = i + 2 < n ? i + 2 : n - 1, c = i + 1;
    if (b.loopA >= 0) { if (c >= b.loopB) c -= b.loopB - b.loopA; if (d >= b.loopB) d -= b.loopB - b.loopA; }
    auto at = [&] (const std::vector<float>& x) { return x[(size_t) a] * w0 + x[(size_t) i] * w1 + x[(size_t) c] * w2 + x[(size_t) d] * w3; };
    l = at (b.own[0]);
    r = at (b.own[1]);
    if (cross > 0.001f)
    {
        l += (at (b.cross[0]) - l) * cross;
        r += (at (b.cross[1]) - r) * cross;
    }
    l *= b.gain;
    r *= b.gain;
    return true;
}

void Synth::renderVoices (float* L, float* R, int n)
{
    for (auto& v : voices)
    {
        if (! v.active) continue;
        auto& m = v.p.m;
        const int nU = std::clamp ((int) m[O1U], 1, 7);
        const int t1 = (int) m[F1T], t2 = (int) m[F2T];
        const bool steep = m[F1S] > 0.5f;
        const float drive = m[F1D], f2mix = m[F2M];
        const float nc = 0.05f + 0.95f * m[NC];
        const Body* sample = v.body.get();
        // Stumme Quellen gar nicht erst rechnen
        const bool use2 = m[O2L] > 0.0f || m[FM] > 0.0f || m[MF] != 0.0f, use3 = m[O3L] > 0.0f;
        const bool useSub = m[SUB] > 0.0f, useNoise = m[NL] > 0.0f;

        for (int i = 0; i < n; ++i)
        {
            if (v.ctr-- <= 0) { control (v); v.ctr = kCtl - 1; }

            float sl, sr2;
            if (sample != nullptr)
            {
                if (! readSample (*sample, v.pos, crossNow, sl, sr2)) { v.active = false; break; }
                v.pos += v.inc;
                if (sample->loopA >= 0 && v.pos >= sample->loopB) v.pos -= sample->loopB - sample->loopA;
            }
            else
            {
            float mono = 0.0f, o2 = 0.0f;
            if (use2) { o2 = morph (v.w2, v.ph2, v.inc2); advance (v.ph2, v.inc2); mono += o2 * m[O2L]; }
            if (use3) { mono += morph (v.w3, v.ph3, v.inc3) * m[O3L]; advance (v.ph3, v.inc3); }
            if (useSub) { mono += sin2pi (v.phs) * m[SUB]; advance (v.phs, v.incs); }
            if (useNoise) { v.nlp += ((randf (v.rng) * 2 - 1) - v.nlp) * nc; mono += v.nlp * m[NL]; }
            sl = mono; sr2 = mono;
            const float fmMul = 1.0f + v.fmIdx * o2;
            for (int u = 0; u < nU; ++u)
            {
                const float o1 = morph (v.w1, v.ph1[u], std::abs (v.inc1[u])) * m[O1L] * v.uNorm;
                advance (v.ph1[u], v.inc1[u] * fmMul);
                sl += o1 * v.uL[u] * 1.4142f;
                sr2 += o1 * v.uR[u] * 1.4142f;
            }
            sl *= 0.35f; sr2 *= 0.35f;
            }
            if (drive > 0.001f)
            {
                const float dg = 1.0f + drive * 8.0f;
                sl = std::tanh (sl * dg) / std::sqrt (dg);
                sr2 = std::tanh (sr2 * dg) / std::sqrt (dg);
            }
            float yl = v.f1.proc (sl, 0, t1), yr = v.f1.proc (sr2, 1, t1);
            if (steep) { yl = v.f1b.proc (yl, 0, t1); yr = v.f1b.proc (yr, 1, t1); }
            if (f2mix > 0.001f)
            {
                yl += (v.f2.proc (yl, 0, t2) - yl) * f2mix;
                yr += (v.f2.proc (yr, 1, t2) - yr) * f2mix;
            }
            const float a = v.amp.tick() * v.velGain * v.ampMod;
            L[i] += yl * a * v.panL;
            R[i] += yr * a * v.panR;
            if (v.amp.st == 0) { v.active = false; break; }
        }
    }

}

// ---------- Effekte (aus dem aktuellen Patch) ----------
void Synth::renderFx (float* L, float* R, int n)
{
    float peak = 0.0f;
    const float dr = cur.m[DR], chMix = cur.m[CH], em = cur.m[EM], ef = cur.m[EF];
    const float vol = cur.m[VO] * cur.m[VO] * 1.6f;
    const float targetEcho = std::clamp (cur.m[ET] * 0.001f * (float) sr, 1.0f, (float) echoBuf[0].size() - 2);
    const int chN = (int) chBuf[0].size(), eN = (int) echoBuf[0].size();
    const float chInc = 0.35f / (float) sr;

    for (int i = 0; i < n; ++i)
    {
        float x[2] = { L[i], R[i] };
        if (dr > 0.001f)
        {
            const float g = 1.0f + dr * 5.0f;
            for (auto& s : x) s = std::tanh (s * g) / std::tanh (g) * 0.8f;
        }
        if (chMix > 0.001f)
        {
            chPh += chInc; if (chPh >= 1) chPh -= 1;
            for (int c = 0; c < 2; ++c)
            {
                chBuf[c][(size_t) chPos] = x[c];
                const float d = (0.012f + 0.005f * std::sin (k2Pi * chPh + (float) c * kPi * 0.5f)) * (float) sr;
                float rp = (float) chPos - d; while (rp < 0) rp += (float) chN;
                if (rp >= (float) chN) rp = 0;      // knapp unter 0 rundet auf genau chN
                const int i0 = (int) rp; const float fr = rp - (float) i0;
                const float del = chBuf[c][(size_t) i0] + (chBuf[c][(size_t) ((i0 + 1) % chN)] - chBuf[c][(size_t) i0]) * fr;
                x[c] = x[c] * (1.0f - chMix * 0.4f) + del * chMix * 0.7f;
            }
            chPos = (chPos + 1) % chN;
        }
        echoTime += (targetEcho - echoTime) * 0.0005f;
        float rp = (float) echoPos - echoTime; while (rp < 0) rp += (float) eN;
        if (rp >= (float) eN) rp = 0;
        const int i0 = (int) rp; const float fr = rp - (float) i0;
        float out[2];
        for (int c = 0; c < 2; ++c)
        {
            const auto& b = echoBuf[(size_t) c];
            const float del = b[(size_t) i0] + (b[(size_t) ((i0 + 1) % eN)] - b[(size_t) i0]) * fr;
            echoLp[c] += (del - echoLp[c]) * 0.35f;
            out[c] = x[c] + echoLp[c] * em;
        }
        // leichtes Über-Kreuz-Feedback für Stereo-Tiefe
        echoBuf[0][(size_t) echoPos] = x[0] + (echoLp[0] * 0.8f + echoLp[1] * 0.2f) * ef;
        peak = std::max (peak, std::max (std::abs (echoBuf[0][(size_t) echoPos]), std::max (std::abs (out[0]), std::abs (out[1]))));
        echoBuf[1][(size_t) echoPos] = x[1] + (echoLp[1] * 0.8f + echoLp[0] * 0.2f) * ef;
        echoPos = (echoPos + 1) % eN;

        for (int c = 0; c < 2; ++c)
        {
            float s = out[c] * vol;
            const float a = std::abs (s);
            if (a > 0.8f) s = std::copysign (0.8f + 0.2f * std::tanh ((a - 0.8f) / 0.2f), s);
            if (! std::isfinite (s)) s = 0;
            (c ? R : L)[i] = s;
        }
    }

    // Erst wenn auch die ganze Echo-Schleife still ist, darf der Synth schlafen
    if (peak < 1e-6f && activeVoices() == 0) { if ((quiet += n) > eN) idle = true; }
    else quiet = 0;
}
} // namespace km
