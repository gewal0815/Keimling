#include "Synth.h"
#include "Instruments.h"
#include <bit>
#include <algorithm>

namespace km
{
static constexpr float kPi = 3.14159265358979f, k2Pi = 6.28318530717959f;
static constexpr int kCtl = 16;   // Modulation alle 16 Samples

// 2^x, Fehler unter 2e-7
static inline float exp2f_ (float x)
{
    x = std::clamp (x, -120.0f, 120.0f);
    const float w = std::floor (x), f = x - w;
    const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550332f + f * (0.00961401f + f * (0.00134005f + f * 0.00015270f * 1.0f)))));
    return p * std::bit_cast<float> ((uint32_t) ((int) w + 127) << 23);
}

// Verzerrer erzeugen Obertöne über der halben Abtastrate, die als falsche Töne zurückfallen. Statt der Kurve
// selbst zählt hier ihr Mittel zwischen zwei Samples (Stammfunktion), das dämpft sie.
static inline float logcosh (float x) { const float a = std::abs (x); return a + std::log1p (std::exp (-2.0f * a)) - 0.69314718f; }
static inline float smoothTanh (float x, float& x0, float& f0)
{
    const float f = logcosh (x), d = x - x0;
    const float y = std::abs (d) < 0.02f ? std::tanh (0.5f * (x + x0)) : (f - f0) / d;
    x0 = x; f0 = f;
    return y;
}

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
    if (fc == fcNow && res == resNow) return;
    fcNow = fc; resNow = res;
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
// Sprung als Integral eines kubischen B-Splines über vier Samples: viel weniger Spiegeltöne als zwei.
static inline float blep (float t, float dt)
{
    const bool after = t < 2.0f * dt;
    if (! after && t <= 1.0f - 2.0f * dt) return 0.0f;
    const float x = (after ? t : 1.0f - t) / dt;
    float rest;                                         // was dem Sprung noch fehlt
    if (x >= 1.0f) { const float q = (2.0f - x) * (2.0f - x); rest = q * q * (1.0f / 24); }
    else rest = 0.5f - x * (2.0f / 3 - x * x * (1.0f / 3 - x * 0.125f));
    return after ? -2.0f * rest : 2.0f * rest;
}

// sin (2 pi ph) für ph in 0..1, Fehler unter 1e-7, deutlich schneller als std::sin
static inline float sin2pi (float ph)
{
    float a = 0.5f - ph;
    if (a > 0.25f) a = 0.5f - a; else if (a < -0.25f) a = -0.5f - a;
    const float z = k2Pi * a, q = z * z;
    return z * (1.0f + q * (-1.0f / 6 + q * (1.0f / 120 + q * (-1.0f / 5040 + q * (1.0f / 362880 - q / 39916800)))));
}

static inline float shape (int k, float ph, float dt, float pw)
{
    switch (k)
    {
        case 0: return sin2pi (ph);
        case 1: return 4.0f * std::abs (ph - 0.5f) - 1.0f;
        case 2: return 2.0f * ph - 1.0f - blep (ph, dt);
        default:
        {
            float p2 = ph + 1.0f - pw; if (p2 >= 1) p2 -= 1;
            return (ph < pw ? 1.0f : -1.0f) + blep (ph, dt) - blep (p2, dt) + 1.0f - 2.0f * pw;
        }
    }
}

static inline float morph (float w, float ph, float dt, float pw)
{
    dt = std::clamp (dt, 1e-5f, 0.24f);
    w = std::clamp (w, 0.0f, 3.0f);
    int k = std::min (2, (int) w);
    float f = w - (float) k;
    float a = shape (k, ph, dt, pw);
    if (f < 0.001f) return a;
    return a + (shape (k + 1, ph, dt, pw) - a) * f;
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
        echoLp[c] = 0;
        outX[c] = outF[c] = 0;
    }
    chMem.drop ((int) (sr * 0.05) + 4);
    echoMem.drop ((int) (sr * 1.6) + 4);
    strMem.drop ((int) (sr / 20.0) + 8);
    wants = 0;
    chPos = echoPos = 0;
    idle = true; quiet = 0;
    bend = mod = pressure = vib = 0; sustain = false;
    snap();
    echoTime = cur.m[ET] * 0.001f * (float) sr;
    need();
    provide();
}

void Synth::need()
{
    int w = 0;
    if (tgt[EM] > 0.001f && echoMem.get() == nullptr) w |= wantEcho;
    if (tgt[CH] > 0.001f && chMem.get() == nullptr) w |= wantChorus;
    if (tgt[RS] > 0.001f && strMem.get() == nullptr) w |= wantString;
    const int no = (int) mapGene (geneDefs()[INS], tgt[INS]);
    if (no != instNo) { instNo = no; inst = nullptr; }
    if (instNo > 0 && inst == nullptr && (inst = instrument (instNo)) == nullptr && hasInstrument (instNo)) { wantedInst = instNo; w |= wantInstrument; }
    if (w != 0) wants.fetch_or (w);
}

void Synth::provide()
{
    const int w = wants.exchange (0);
    if (w & wantEcho) echoMem.fetch (2);
    if (w & wantChorus) chMem.fetch (2);
    if (w & wantString) strMem.fetch (numVoices);
    if (w & wantInstrument) loadInstrument (wantedInst);
}

void Synth::setPatch (const Genome& g) { tgt = g; moving = true; need(); }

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
        case 0: return sin2pi (ph);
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
    if (body != nullptr || inst != nullptr)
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
    if (instNo > 0 && inst == nullptr) inst = instrument (instNo);
    const std::shared_ptr<const Body>* zone = body == nullptr && inst != nullptr ? inst->zoneFor (note) : nullptr;
    const auto& source = zone != nullptr ? *zone : body;
    const bool sampled = v->body != nullptr || source != nullptr;
    if (v->body != source) v->body = source;
    v->inst = zone != nullptr;
    if (body == nullptr && instNo > 0 && zone == nullptr && hasInstrument (instNo)) v->p.m[O1L] = 0;   // still loading: no wrong tone instead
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
    else if (zone != nullptr) v->shift = (float) note - source->root;
    const bool wasMono = v->mono;
    v->mono = m[O1U] < 1.5f && (source == nullptr || source->own[1].empty());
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
        for (auto& f : v->vowel) f = Svf {};
        for (int c = 0; c < 2; ++c) { v->foldX[c] = v->driveX[c] = v->driveF[c] = 0; v->top[c][0] = v->top[c][1] = 0; }
        v->strPos = 0; v->strLp = 0; v->strLen = -1; v->clickLp = 0;
        if (float* mem = strMem.get()) std::fill_n (mem + (v - voices) * strMem.size, strMem.size, 0.0f);
        for (int o = 0; o < 3; ++o) { v->drift[o] = 0; v->driftFix[o] = (randf (v->rng) * 2 - 1); }
    }
    else if (wasMono && ! v->mono)
    {
        for (auto* f : { &v->f1, &v->f1b, &v->f2, &v->vowel[0], &v->vowel[1], &v->vowel[2] }) { f->s1[1] = f->s1[0]; f->s2[1] = f->s2[0]; }
        v->foldX[1] = v->foldX[0]; v->driveX[1] = v->driveX[0]; v->driveF[1] = v->driveF[0];
        v->top[1][0] = v->top[0][0]; v->top[1][1] = v->top[0][1];
    }
    v->spread = v->detune = -1;
    v->click = m[CK] > 0.0f ? 1.0f : 0.0f;
    v->clickFall = std::exp (-1.0f / (0.004f * (float) sr));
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
        v.inc = (double) exp2f_ ((v.shift + v.pitch - (float) v.note + pm) / 12.0f) * v.body->rate / sr;
    const float base = 440.0f * exp2f_ ((v.pitch + pm - 69.0f) / 12.0f);
    // Analog-Drift: fester Versatz pro Note plus langsames Wandern, bis ±8 Cent
    for (int o = 0; o < 3; ++o)
        v.drift[o] = std::clamp (v.drift[o] + (randf (v.rng) - 0.5f) * 0.06f, -1.0f, 1.0f);
    auto dr = [&] (int o) { return m[DFT] * (v.driftFix[o] * 5.0f + v.drift[o] * 3.0f); };
    auto oscF = [&] (int o, int s, int f, int k) { return base * exp2f_ (m[o] + m[s] / 12.0f + (m[f] + dr (k)) / 1200.0f); };

    const float f1 = oscF (O1O, O1S, O1F, 0), f2 = oscF (O2O, O2S, O2F, 1), f3 = oscF (O3O, O3S, O3F, 2);
    const int nU = std::clamp ((int) m[O1U], 1, 7);
    if (v.spread != m[SP] || v.detune != m[O1D])
    {
        v.spread = m[SP]; v.detune = m[O1D];
        for (int i = 0; i < nU; ++i)
        {
            const float pos = nU == 1 ? 0.0f : (float) i / (float) (nU - 1) * 2.0f - 1.0f;
            v.uRatio[i] = exp2f_ (pos * m[O1D] / 1200.0f);
            const float pan = pos * m[SP];
            v.uL[i] = std::cos ((pan + 1) * kPi / 4);
            v.uR[i] = std::sin ((pan + 1) * kPi / 4);
        }
    }
    for (int i = 0; i < nU; ++i) v.inc1[i] = f1 * v.uRatio[i] / rate;
    v.uNorm = 1.0f / std::sqrt ((float) nU);
    v.inc2 = f2 / rate; v.inc3 = f3 / rate; v.incs = f1 * 0.5f / rate;
    v.fmIdx = m[FM] + me * m[MF] * 4.0f;

    v.w1 = m[O1W] + v.l2v * m[L2W] * 1.5f;
    v.w2 = m[O2W]; v.w3 = m[O3W];

    const float kt = m[F1K] * ((float) v.note - 60.0f) / 12.0f;
    const float velOct = m[VF] * (v.vel - 0.7f) * 3.0f;     // Anschlag öffnet das Filter
    const float fc1 = m[F1C] * exp2f_ (fe * m[F1E] + v.l1v * m[L1C] + kt + velOct + pressure * 2.0f);
    v.f1.set (fc1, m[F1R], rate);
    if (m[F1S] > 0.5f) v.f1b.set (fc1, m[F1R] * 0.35f, rate);
    v.f2.set (m[F2C] * exp2f_ (kt), m[F2R], rate);

    v.ampMod = 1.0f - m[L1A] * (0.5f - 0.5f * v.l1v);
    if (m[L2N] > 0.0f)
    {
        const float pan = std::clamp (v.l2v * m[L2N], -1.0f, 1.0f);
        v.panL = std::cos ((pan + 1) * kPi / 4) * 1.4142f;
        v.panR = std::sin ((pan + 1) * kPi / 4) * 1.4142f;
    }
    else v.panL = v.panR = 1.0f;

    if (m[RS] > 0.001f)
    {
        // The low-pass in the loop delays too, the delay line gives that much way.
        const float w = k2Pi * f1 / rate;
        v.strCut = std::max (0.25f + 0.74f * m[RB], std::min (0.9f, 3.0f * w));      // high notes keep some partials
        const float lag = std::atan2 ((1.0f - v.strCut) * std::sin (w), 1.0f - (1.0f - v.strCut) * std::cos (w)) / w;
        const float len = rate / std::max (20.5f, f1) - lag;
        v.strLen = std::clamp (len, 2.0f, (float) strMem.size - 4.0f);
        v.strBack = std::min (0.9995f, exp2f_ (-9.966f * rate / f1 / (rate * m[RD])));
        v.strIn = std::sqrt (1.0f - v.strBack) + 0.12f;
        v.strBow = std::min (v.strIn, 4.0f * (1.0f - v.strBack));    // a held tone hits the string in step, it adds up
    }
    if (m[VW] > 0.001f)
    {
        static constexpr float formant[5][3] = { { 730, 1090, 2440 }, { 530, 1840, 2480 }, { 290, 2290, 3010 }, { 520, 840, 2410 }, { 310, 870, 2240 } };
        const float at = std::clamp (m[VV] + v.l2v * m[L2W] * 2.0f, 0.0f, 3.999f), f = at - std::floor (at);
        const auto k = (size_t) at;
        for (int i = 0; i < 3; ++i) v.vowel[i].set (formant[k][i] + (formant[k + 1][i] - formant[k][i]) * f, 0.9f, rate);
    }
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
    r = b.own[1].empty() ? l : at (b.own[1]);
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
        const bool useSub = m[SUB] > 0.0f, useNoise = m[NL] > 0.0f, useOsc = m[O1L] > 0.0f && ! v.inst;
        const bool inst = v.inst, mono1 = v.mono;
        const float pw = m[PW], fold = m[FO], foldMix = std::min (1.0f, fold * 5.0f), foldBy = 2.0f + fold * fold * 22.0f, foldOut = 0.32f + 0.25f / foldBy;
        const float vox = m[VW], click = m[CK];
        float* str = m[RS] > 0.001f ? strMem.get() : nullptr;
        const int strN = strMem.size;
        if (str != nullptr) str += (&v - voices) * strN;

        for (int i = 0; i < n; ++i)
        {
            if (v.ctr-- <= 0) { control (v); v.ctr = kCtl - 1; }

            float sl, sr2;
            float smpL = 0, smpR = 0, air = 0;      // air: noise and click, they pluck the string
            if (sample != nullptr)
            {
                if (! readSample (*sample, v.pos, inst ? 0.0f : crossNow, smpL, smpR)) { v.active = false; break; }
                v.pos += v.inc;
                if (sample->loopA >= 0 && v.pos >= sample->loopB) v.pos -= sample->loopB - sample->loopA;
            }
            if (sample != nullptr && ! inst) { sl = smpL; sr2 = smpR; }
            else
            {
            float mono = 0.0f, o2 = 0.0f;
            if (use2) { o2 = morph (v.w2, v.ph2, v.inc2, pw); advance (v.ph2, v.inc2); mono += o2 * m[O2L]; }
            if (use3) { mono += morph (v.w3, v.ph3, v.inc3, 0.5f) * m[O3L]; advance (v.ph3, v.inc3); }
            if (useSub) { mono += sin2pi (v.phs) * m[SUB]; advance (v.phs, v.incs); }
            const float tone = mono;
            if (useNoise) { v.nlp += ((randf (v.rng) * 2 - 1) - v.nlp) * nc; mono += v.nlp * m[NL]; }
            if (v.click > 1e-4f)
            {
                v.clickLp += ((randf (v.rng) * 2 - 1) - v.clickLp) * (0.15f + 0.8f * nc);
                mono += v.clickLp * v.click * click * 2.2f;
                v.click *= v.clickFall;
            }
            air = (mono - tone) * 0.35f;
            sl = mono; sr2 = mono;
            if (useOsc)
            {
                const float fmMul = 1.0f + v.fmIdx * o2;
                if (mono1)
                {
                    const float step = v.inc1[0] * fmMul;
                    sl += morph (v.w1, v.ph1[0], std::abs (step), pw) * m[O1L];
                    advance (v.ph1[0], step);
                    sr2 = sl;
                }
                else for (int u = 0; u < nU; ++u)
                {
                    const float step = v.inc1[u] * fmMul;
                    const float o1 = morph (v.w1, v.ph1[u], std::abs (step), pw) * m[O1L] * v.uNorm;
                    advance (v.ph1[u], step);
                    sl += o1 * v.uL[u] * 1.4142f;
                    sr2 += o1 * v.uR[u] * 1.4142f;
                }
            }
            sl *= 0.35f; sr2 *= 0.35f;
            // What the softer steps take from the highest octave comes back here.
            auto lift = [&v] (float x, int c) { auto& t = v.top[c]; const float y = 1.23f * t[0] - 0.115f * (x + t[1]); t[1] = t[0]; t[0] = x; return y; };
            sl = lift (sl, 0);
            sr2 = mono1 ? sl : lift (sr2, 1);
            if (inst) { sl += smpL * m[O1L] * 0.6f; sr2 += smpR * m[O1L] * 0.6f; }
            }
            if (fold > 0.001f)
            {
                auto bend1 = [&] (float x, int c)
                {
                    const float u = x * foldBy, d = u - v.foldX[c], mid = 0.5f * (u + v.foldX[c]);
                    // (cos a - cos b) / (b - a), the mean of the sine between two samples
                    const float y = std::sin (mid) * (std::abs (d) < 0.02f ? 1.0f : std::sin (0.5f * d) / (0.5f * d));
                    v.foldX[c] = u;
                    return x + (y * foldOut - x) * foldMix;
                };
                sl = bend1 (sl, 0);
                sr2 = mono1 ? sl : bend1 (sr2, 1);
            }
            if (str != nullptr && v.strLen > 0.0f)
            {
                const float x = 0.5f * (sl + sr2);
                float rp = (float) v.strPos - v.strLen; if (rp < 0) rp += (float) strN;
                const int i0 = std::min ((int) rp, strN - 1), i1 = i0 + 1 < strN ? i0 + 1 : 0;
                const float del = str[i0] + (str[i1] - str[i0]) * (rp - (float) i0);
                v.strLp += (del - v.strLp) * v.strCut;
                const float y = std::clamp (air * v.strIn + (x - air) * v.strBow + v.strLp * v.strBack, -1.5f, 1.5f);
                str[v.strPos] = y;
                if (++v.strPos >= strN) v.strPos = 0;
                sl += (y - sl) * m[RS];
                sr2 = mono1 ? sl : sr2 + (y - sr2) * m[RS];
            }
            if (drive > 0.001f)
            {
                const float dg = 1.0f + drive * 8.0f, back = 1.0f / std::sqrt (dg);
                sl = smoothTanh (sl * dg, v.driveX[0], v.driveF[0]) * back;
                sr2 = mono1 ? sl : smoothTanh (sr2 * dg, v.driveX[1], v.driveF[1]) * back;
            }
            auto filter = [&] (float x, int c)
            {
                float y = v.f1.proc (x, c, t1);
                if (steep) y = v.f1b.proc (y, c, t1);
                if (f2mix > 0.001f) y += (v.f2.proc (y, c, t2) - y) * f2mix;
                if (vox > 0.001f)
                    y += (2.6f * (v.vowel[0].proc (y, c, 1) + 0.7f * v.vowel[1].proc (y, c, 1) + 0.4f * v.vowel[2].proc (y, c, 1)) - y) * vox;
                return y;
            };
            const float yl = filter (sl, 0), yr = mono1 ? yl : filter (sr2, 1);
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
    float* const chBuf = chMix > 0.001f ? chMem.get() : nullptr;
    float* const echoBuf = em > 0.001f ? echoMem.get() : nullptr;
    const int chN = chMem.size, eN = echoMem.size;
    const float targetEcho = std::clamp (cur.m[ET] * 0.001f * (float) sr, 1.0f, (float) eN - 2);
    if (echoBuf == nullptr) echoFresh = false;
    else if (! echoFresh)
    {
        // The echo rested: what is left in it is from long ago.
        std::fill_n (echoBuf, 2 * eN, 0.0f);
        echoLp[0] = echoLp[1] = 0;
        echoTime = targetEcho;
        echoFresh = true;
    }
    const float drGain = 1.0f + dr * 5.0f, drBack = 0.8f / std::tanh (drGain);
    const float chInc = 0.35f / (float) sr;

    for (int i = 0; i < n; ++i)
    {
        float x[2] = { L[i], R[i] };
        if (dr > 0.001f)
        {
            for (int c = 0; c < 2; ++c) x[c] = smoothTanh (x[c] * drGain, outX[c], outF[c]) * drBack;
        }
        if (chBuf != nullptr)
        {
            chPh += chInc; if (chPh >= 1) chPh -= 1;
            for (int c = 0; c < 2; ++c)
            {
                float* line = chBuf + c * chN;
                line[chPos] = x[c];
                const float d = (0.012f + 0.005f * sin2pi (c == 0 || chPh < 0.75f ? chPh + 0.25f * (float) c : chPh - 0.75f)) * (float) sr;
                float rp = (float) chPos - d; while (rp < 0) rp += (float) chN;
                if (rp >= (float) chN) rp = 0;      // knapp unter 0 rundet auf genau chN
                const int i0 = (int) rp; const float fr = rp - (float) i0;
                const float del = line[i0] + (line[i0 + 1 < chN ? i0 + 1 : 0] - line[i0]) * fr;
                x[c] = x[c] * (1.0f - chMix * 0.4f) + del * chMix * 0.7f;
            }
            if (++chPos >= chN) chPos = 0;
        }
        float out[2] = { x[0], x[1] };
        if (echoBuf != nullptr)
        {
            echoTime += (targetEcho - echoTime) * 0.0005f;
            float rp = (float) echoPos - echoTime; while (rp < 0) rp += (float) eN;
            if (rp >= (float) eN) rp = 0;
            const int i0 = (int) rp, i1 = i0 + 1 < eN ? i0 + 1 : 0; const float fr = rp - (float) i0;
            for (int c = 0; c < 2; ++c)
            {
                const float* b = echoBuf + c * eN;
                const float del = b[i0] + (b[i1] - b[i0]) * fr;
                echoLp[c] += (del - echoLp[c]) * 0.35f;
                out[c] = x[c] + echoLp[c] * em;
            }
            // leichtes Über-Kreuz-Feedback für Stereo-Tiefe
            echoBuf[echoPos] = x[0] + (echoLp[0] * 0.8f + echoLp[1] * 0.2f) * ef;
            echoBuf[eN + echoPos] = x[1] + (echoLp[1] * 0.8f + echoLp[0] * 0.2f) * ef;
            peak = std::max (peak, std::abs (echoBuf[echoPos]));
            if (++echoPos >= eN) echoPos = 0;
        }
        peak = std::max (peak, std::max (std::abs (out[0]), std::abs (out[1])));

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
    if (peak < 1e-6f && activeVoices() == 0) { if ((quiet += n) > (echoBuf != nullptr ? eN : chN)) idle = true; }
    else quiet = 0;
}
} // namespace km
