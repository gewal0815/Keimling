#include "Fx.h"
#include <algorithm>
#include <cmath>

namespace st
{
namespace
{
constexpr float kPi = 3.14159265358979f;
inline float dbToGain (float db) { return std::pow (10.0f, db / 20.0f); }
inline float gainToDb (float g) { return 20.0f * std::log10 (std::max (g, 1e-9f)); }

// ---------- Biquad (RBJ) ----------
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2] {}, z2[2] {};
    void reset() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
    void set (int type, float fc, float q, float gainDb, float sr)
    {
        fc = std::clamp (fc, 10.0f, sr * 0.45f);
        const float A = std::pow (10.0f, gainDb / 40.0f), w = 2 * kPi * fc / sr, c = std::cos (w), s = std::sin (w);
        const float al = s / (2 * std::max (q, 0.05f));
        float B0, B1, B2, A0, A1, A2;
        switch (type)
        {
            case 0: { // Low-Shelf
                const float sq = 2 * std::sqrt (A) * al;
                B0 = A * ((A + 1) - (A - 1) * c + sq); B1 = 2 * A * ((A - 1) - (A + 1) * c); B2 = A * ((A + 1) - (A - 1) * c - sq);
                A0 = (A + 1) + (A - 1) * c + sq; A1 = -2 * ((A - 1) + (A + 1) * c); A2 = (A + 1) + (A - 1) * c - sq; break; }
            case 2: { // High-Shelf
                const float sq = 2 * std::sqrt (A) * al;
                B0 = A * ((A + 1) + (A - 1) * c + sq); B1 = -2 * A * ((A - 1) + (A + 1) * c); B2 = A * ((A + 1) + (A - 1) * c - sq);
                A0 = (A + 1) - (A - 1) * c + sq; A1 = 2 * ((A - 1) - (A + 1) * c); A2 = (A + 1) - (A - 1) * c - sq; break; }
            case 3: // Hochpass
                B0 = (1 + c) / 2; B1 = -(1 + c); B2 = (1 + c) / 2; A0 = 1 + al; A1 = -2 * c; A2 = 1 - al; break;
            case 4: // Tiefpass
                B0 = (1 - c) / 2; B1 = 1 - c; B2 = (1 - c) / 2; A0 = 1 + al; A1 = -2 * c; A2 = 1 - al; break;
            default: // Glocke
                B0 = 1 + al * A; B1 = -2 * c; B2 = 1 - al * A; A0 = 1 + al / A; A1 = -2 * c; A2 = 1 - al / A; break;
        }
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }
    float proc (float x, int ch)
    {
        const float y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch];
        z2[ch] = b2 * x - a2 * y;
        return y;
    }
};

// ---------- Verzögerungsleitung ----------
struct Delay
{
    std::vector<float> buf; int pos = 0;
    void init (int n) { buf.assign ((size_t) std::max (n, 4), 0.0f); pos = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
    void push (float x) { buf[(size_t) pos] = x; if (++pos >= (int) buf.size()) pos = 0; }
    float read (float d) const   // d Samples zurück, linear interpoliert
    {
        const int n = (int) buf.size();
        d = std::clamp (d, 1.0f, (float) n - 2);
        float r = (float) pos - d; while (r < 0) r += (float) n;
        const int i = (int) r; const float f = r - (float) i;
        return buf[(size_t) i] + (buf[(size_t) ((i + 1) % n)] - buf[(size_t) i]) * f;
    }
};

struct Smooth { float v = 0; float next (float t, float c = 0.002f) { v += (t - v) * c; return v; } };

// ---------- Effekte ----------
struct Eq : Fx
{
    Biquad lo, mid, hi; float sr = 44100; float last[7] {};
    void prepare (double s, int) override { sr = (float) s; reset(); update (true); }
    void reset() override { lo.reset(); mid.reset(); hi.reset(); }
    void update (bool force)
    {
        float v[7]; for (int i = 0; i < 7; ++i) v[i] = get (i);
        if (! force && std::equal (v, v + 7, last)) return;
        std::copy (v, v + 7, last);
        lo.set (0, v[1], 0.7f, v[0], sr); mid.set (1, v[3], v[4], v[2], sr); hi.set (2, v[6], 0.7f, v[5], sr);
    }
    void process (float* L, float* R, int n) override
    {
        update (false);
        const float out = dbToGain (get (7));
        for (int i = 0; i < n; ++i)
        {
            L[i] = hi.proc (mid.proc (lo.proc (L[i], 0), 0), 0) * out;
            R[i] = hi.proc (mid.proc (lo.proc (R[i], 1), 1), 1) * out;
        }
    }
};

struct Comp : Fx
{
    float sr = 44100, env = 0; Smooth gr;
    void prepare (double s, int) override { sr = (float) s; reset(); }
    void reset() override { env = 0; gr.v = 1; }
    void process (float* L, float* R, int n) override
    {
        const float th = get (0), ratio = get (1), att = std::exp (-1.0f / (get (2) * 0.001f * sr)),
                    rel = std::exp (-1.0f / (get (3) * 0.001f * sr)), make = dbToGain (get (4)), mix = get (5) / 100.0f;
        for (int i = 0; i < n; ++i)
        {
            const float x = key ? key[i] : std::max (std::abs (L[i]), std::abs (R[i]));
            env = x > env ? att * env + (1 - att) * x : rel * env + (1 - rel) * x;
            const float over = gainToDb (env) - th;
            const float g = over > 0 ? dbToGain (-over * (1 - 1 / ratio)) : 1.0f;
            const float k = g * make;
            L[i] = L[i] * (1 - mix) + L[i] * k * mix;
            R[i] = R[i] * (1 - mix) + R[i] * k * mix;
        }
    }
};

struct Gate : Fx
{
    float sr = 44100, env = 0, g = 0;
    void prepare (double s, int) override { sr = (float) s; reset(); }
    void reset() override { env = 0; g = 0; }
    void process (float* L, float* R, int n) override
    {
        const float th = dbToGain (get (0)), a = 1 - std::exp (-1.0f / (get (1) * 0.001f * sr)),
                    r = 1 - std::exp (-1.0f / (get (2) * 0.001f * sr)), floor = dbToGain (-get (3));
        for (int i = 0; i < n; ++i)
        {
            const float x = std::max (std::abs (L[i]), std::abs (R[i]));
            env = std::max (x, env * 0.9995f);
            const float t = env > th ? 1.0f : floor;
            g += (t - g) * (t > g ? a : r);
            L[i] *= g; R[i] *= g;
        }
    }
};

struct Dist : Fx
{
    Biquad tone; float sr = 44100, lastTone = -1;
    void prepare (double s, int) override { sr = (float) s; reset(); }
    void reset() override { tone.reset(); lastTone = -1; }
    static float shape (float x, int type)
    {
        switch (type)
        {
            case 1: return std::clamp (x, -1.0f, 1.0f);
            case 2: { float y = x; for (int k = 0; k < 4 && std::abs (y) > 1; ++k) y = y > 0 ? 2 - y : -2 - y; return y; }
            case 3: return x > 0 ? std::tanh (x) : std::tanh (x * 0.5f) * 2 * 0.5f;   // asymmetrisch, röhrenartig
            default: return std::tanh (x);
        }
    }
    void process (float* L, float* R, int n) override
    {
        const float drive = dbToGain (get (0)), mix = get (2) / 100.0f, out = dbToGain (get (3));
        const int type = (int) get (4);
        if (get (1) != lastTone) { lastTone = get (1); tone.set (4, lastTone, 0.7f, 0, sr); }
        const float comp = 1.0f / std::max (1.0f, std::sqrt (drive));
        for (int i = 0; i < n; ++i)
        {
            const float l = tone.proc (shape (L[i] * drive, type), 0) * comp, r = tone.proc (shape (R[i] * drive, type), 1) * comp;
            L[i] = (L[i] * (1 - mix) + l * mix) * out;
            R[i] = (R[i] * (1 - mix) + r * mix) * out;
        }
    }
};

struct Chorus : Fx
{
    Delay d[2]; float sr = 44100, ph = 0;
    void prepare (double s, int) override { sr = (float) s; d[0].init ((int) (sr * 0.06)); d[1].init ((int) (sr * 0.06)); reset(); }
    void reset() override { d[0].clear(); d[1].clear(); }
    void process (float* L, float* R, int n) override
    {
        const float rate = get (0), depth = get (1) / 100.0f, base = get (2) * 0.001f * sr, fb = get (3) / 100.0f, mix = get (4) / 100.0f;
        for (int i = 0; i < n; ++i)
        {
            ph += rate / sr; if (ph >= 1) ph -= 1;
            float* io[2] = { &L[i], &R[i] };
            for (int c = 0; c < 2; ++c)
            {
                const float m = std::sin (2 * kPi * (ph + c * 0.25f));
                const float del = d[c].read (base * (1 + 0.6f * depth * m));
                d[c].push (*io[c] + del * fb);
                *io[c] = *io[c] * (1 - mix * 0.5f) + del * mix;
            }
        }
    }
};

struct Phaser : Fx
{
    float sr = 44100, ph = 0, st[2][8] {}, fbs[2] {};
    void prepare (double s, int) override { sr = (float) s; reset(); }
    void reset() override { std::fill (&st[0][0], &st[0][0] + 16, 0.0f); fbs[0] = fbs[1] = 0; }
    void process (float* L, float* R, int n) override
    {
        const float rate = get (0), depth = get (1) / 100.0f, fb = get (2) / 100.0f, mix = get (3) / 100.0f, centre = get (4);
        const int stages = 2 * (int) get (5) + 4;
        for (int i = 0; i < n; ++i)
        {
            ph += rate / sr; if (ph >= 1) ph -= 1;
            float* io[2] = { &L[i], &R[i] };
            for (int c = 0; c < 2; ++c)
            {
                const float m = std::sin (2 * kPi * (ph + c * 0.15f));
                const float fc = std::clamp (centre * std::pow (2.0f, m * depth * 2.5f), 40.0f, sr * 0.4f);
                const float t = std::tan (kPi * fc / sr), a = (t - 1) / (t + 1);
                float x = *io[c] + fbs[c] * fb;
                for (int s = 0; s < stages; ++s) { const float y = a * x + st[c][s]; st[c][s] = x - a * y; x = y; }
                fbs[c] = x;
                *io[c] = *io[c] * (1 - mix * 0.5f) + x * mix * 0.7f;
            }
        }
    }
};

struct Echo : Fx
{
    Delay d[2]; Biquad hp, lp; float sr = 44100, lastLo = -1, lastHi = -1; Smooth time;
    void prepare (double s, int) override { sr = (float) s; d[0].init ((int) (sr * 2.1)); d[1].init ((int) (sr * 2.1)); reset(); }
    void reset() override { d[0].clear(); d[1].clear(); hp.reset(); lp.reset(); time.v = 0; }
    void process (float* L, float* R, int n) override
    {
        static const float sync[] = { 0, 1.0f, 0.5f, 0.75f, 0.25f, 1.5f, 2.0f, 1.0f / 3.0f };   // Viertel-Anteile
        const int s = std::clamp ((int) get (1), 0, 7);
        float ms = s == 0 ? get (0) : (float) (60000.0 / bpm) * sync[s];
        ms = std::clamp (ms, 1.0f, 2000.0f);
        const float fb = get (2) / 100.0f, mix = get (3) / 100.0f, ping = get (4) / 100.0f;
        if (get (5) != lastLo) { lastLo = get (5); hp.set (3, lastLo, 0.7f, 0, sr); }
        if (get (6) != lastHi) { lastHi = get (6); lp.set (4, lastHi, 0.7f, 0, sr); }
        const float target = ms * 0.001f * sr;
        if (time.v <= 0) time.v = target;
        for (int i = 0; i < n; ++i)
        {
            const float t = time.next (target, 0.0005f);
            const float dl = d[0].read (t), dr = d[1].read (t);
            const float wl = lp.proc (hp.proc (dl, 0), 0), wr = lp.proc (hp.proc (dr, 1), 1);
            const float inM = 0.5f * (L[i] + R[i]);
            // Ping-Pong: Eingang geht nur links hinein, die Rückkopplung kreuzt die Seiten
            const float inL = L[i] * (1 - ping) + inM * ping, inR = R[i] * (1 - ping);
            d[0].push (inL + (wl * (1 - ping) + wr * ping) * fb);
            d[1].push (inR + (wr * (1 - ping) + wl * ping) * fb);
            L[i] += wl * mix; R[i] += wr * mix;
        }
    }
};

// Hall: Feedback-Delay-Netz mit 8 Leitungen, Hadamard-Matrix, Dämpfung und leichter Modulation
struct Hall : Fx
{
    static constexpr int N = 8;
    Delay line[N], pre[2]; float lp[N] {}, sr = 44100, ph = 0; Biquad lo;
    float lastLow = -1;
    static constexpr float base[N] = { 1031, 1327, 1523, 1801, 2063, 2357, 2659, 2953 };
    void prepare (double s, int) override
    {
        sr = (float) s;
        for (auto& l : line) l.init ((int) (sr * 0.25));
        pre[0].init ((int) (sr * 0.21)); pre[1].init ((int) (sr * 0.21));
        reset();
    }
    void reset() override { for (auto& l : line) l.clear(); pre[0].clear(); pre[1].clear(); std::fill (lp, lp + N, 0.0f); lo.reset(); }
    void process (float* L, float* R, int n) override
    {
        const float size = 0.4f + get (0) / 100.0f * 1.2f, decay = get (1), damp = get (2) / 100.0f,
                    width = get (3) / 100.0f, mix = get (4) / 100.0f, preMs = get (5);
        if (get (6) != lastLow) { lastLow = get (6); lo.set (3, lastLow, 0.7f, 0, sr); }
        float len[N], g[N];
        for (int k = 0; k < N; ++k)
        {
            len[k] = base[k] * size * sr / 44100.0f;
            g[k] = std::pow (10.0f, -3.0f * len[k] / (decay * sr));   // RT60
        }
        const float dampC = 0.05f + 0.9f * (1 - damp);
        const float wet = mix, dry = 1 - mix * 0.5f;
        for (int i = 0; i < n; ++i)
        {
            ph += 0.7f / sr; if (ph >= 1) ph -= 1;
            pre[0].push (L[i]); pre[1].push (R[i]);
            const float pd = std::max (1.0f, preMs * 0.001f * sr);
            const float inL = lo.proc (pre[0].read (pd), 0), inR = lo.proc (pre[1].read (pd), 1);
            float y[N];
            for (int k = 0; k < N; ++k)
            {
                const float mod = (k & 1 ? 1.0f : -1.0f) * 6.0f * std::sin (2 * kPi * (ph + k * 0.13f));
                y[k] = line[k].read (len[k] + mod);
                lp[k] += (y[k] - lp[k]) * dampC;
                y[k] = lp[k] * g[k];
            }
            // Hadamard 8x8 (schnell, ohne Multiplikationen außer der Normierung)
            for (int h = 1; h < N; h <<= 1)
                for (int a = 0; a < N; a += h << 1)
                    for (int b = a; b < a + h; ++b) { const float u = y[b], v = y[b + h]; y[b] = u + v; y[b + h] = u - v; }
            for (int k = 0; k < N; ++k)
            {
                const float in = (k & 1) ? inR : inL;
                line[k].push (y[k] * 0.35355339f + in * 0.5f);
            }
            float oL = 0, oR = 0;
            for (int k = 0; k < N; ++k) (k & 1 ? oR : oL) += lp[k];
            oL *= 0.35f; oR *= 0.35f;
            const float m = 0.5f * (oL + oR), sd = 0.5f * (oL - oR) * width;
            L[i] = L[i] * dry + (m + sd) * wet;
            R[i] = R[i] * dry + (m - sd) * wet;
        }
    }
};
constexpr float Hall::base[Hall::N];

struct Filter : Fx
{
    float sr = 44100, ph = 0, s1[2] {}, s2[2] {}; int ctr = 0; float g = 0, k = 2, a1 = 0, a2 = 0, a3 = 0;
    void prepare (double s, int) override { sr = (float) s; reset(); }
    void reset() override { s1[0] = s1[1] = s2[0] = s2[1] = 0; ctr = 0; }
    void process (float* L, float* R, int n) override
    {
        const int type = (int) get (0);
        const float fc0 = get (1), res = get (2) / 100.0f, rate = get (3), depth = get (4), mix = get (5) / 100.0f;
        for (int i = 0; i < n; ++i)
        {
            ph += rate / sr; if (ph >= 1) ph -= 1;
            if (ctr-- <= 0)
            {
                ctr = 16;
                const float fc = std::clamp (fc0 * std::pow (2.0f, depth * std::sin (2 * kPi * ph)), 20.0f, sr * 0.45f);
                g = std::tan (kPi * fc / sr); k = 2 - 1.96f * res;
                a1 = 1 / (1 + g * (g + k)); a2 = g * a1; a3 = g * a2;
            }
            float* io[2] = { &L[i], &R[i] };
            for (int c = 0; c < 2; ++c)
            {
                const float x = *io[c], v3 = x - s2[c], v1 = a1 * s1[c] + a2 * v3, v2 = s2[c] + a2 * s1[c] + a3 * v3;
                s1[c] = 2 * v1 - s1[c]; s2[c] = 2 * v2 - s2[c];
                const float y = type == 0 ? v2 : type == 1 ? v1 * k : x - k * v1 - v2;
                *io[c] = x * (1 - mix) + y * mix;
            }
        }
    }
};

struct Crush : Fx
{
    float hold[2] {}; int ctr = 0;
    void prepare (double, int) override { reset(); }
    void reset() override { hold[0] = hold[1] = 0; ctr = 0; }
    void process (float* L, float* R, int n) override
    {
        const float steps = std::pow (2.0f, get (0)) / 2, mix = get (2) / 100.0f;
        const int down = std::max (1, (int) get (1));
        for (int i = 0; i < n; ++i)
        {
            if (ctr-- <= 0) { ctr = down - 1; hold[0] = std::round (L[i] * steps) / steps; hold[1] = std::round (R[i] * steps) / steps; }
            L[i] = L[i] * (1 - mix) + hold[0] * mix;
            R[i] = R[i] * (1 - mix) + hold[1] * mix;
        }
    }
};

struct Width : Fx
{
    void prepare (double, int) override {}
    void reset() override {}
    void process (float* L, float* R, int n) override
    {
        const float w = get (0) / 100.0f, pan = get (1) / 100.0f, out = dbToGain (get (2));
        const float gl = std::cos ((pan + 1) * kPi / 4) * 1.41421f, gr = std::sin ((pan + 1) * kPi / 4) * 1.41421f;
        for (int i = 0; i < n; ++i)
        {
            const float m = 0.5f * (L[i] + R[i]), s = 0.5f * (L[i] - R[i]) * w;
            L[i] = (m + s) * gl * out; R[i] = (m - s) * gr * out;
        }
    }
};

struct Limiter : Fx
{
    float sr = 44100, g = 1;
    void prepare (double s, int) override { sr = (float) s; reset(); }
    void reset() override { g = 1; }
    void process (float* L, float* R, int n) override
    {
        const float in = dbToGain (get (0)), ceil = dbToGain (get (1)), rel = 1 - std::exp (-1.0f / (get (2) * 0.001f * sr));
        for (int i = 0; i < n; ++i)
        {
            const float l = L[i] * in, r = R[i] * in, pk = std::max (std::abs (l), std::abs (r));
            const float need = pk > ceil ? ceil / pk : 1.0f;
            g = need < g ? need : g + (1 - g) * rel;
            float ol = l * g, orr = r * g;
            const float lim = ceil * 1.0f;   // Sicherheit gegen Spitzen zwischen den Schritten
            ol = std::clamp (ol, -lim, lim); orr = std::clamp (orr, -lim, lim);
            L[i] = ol; R[i] = orr;
        }
    }
};
} // namespace

const std::vector<FxType>& fxTypes()
{
    static const std::vector<FxType> t {
        { "eq", "EQ", {
            { "lg", "Tiefen", -18, 18, 0, "dB", false, nullptr }, { "lf", "Tiefen-Freq.", 30, 600, 120, "Hz", true, nullptr },
            { "mg", "Mitten", -18, 18, 0, "dB", false, nullptr }, { "mf", "Mitten-Freq.", 150, 8000, 1000, "Hz", true, nullptr },
            { "mq", "Mitten-Güte", 0.3f, 6, 1, "x", true, nullptr },
            { "hg", "Höhen", -18, 18, 0, "dB", false, nullptr }, { "hf", "Höhen-Freq.", 1500, 16000, 6000, "Hz", true, nullptr },
            { "out", "Ausgang", -18, 12, 0, "dB", false, nullptr } } },
        { "comp", "Kompressor", {
            { "th", "Schwelle", -48, 0, -18, "dB", false, nullptr }, { "ra", "Verhältnis", 1, 20, 4, "x", true, nullptr },
            { "at", "Attack", 0.1f, 100, 10, "ms", true, nullptr }, { "re", "Release", 10, 1000, 120, "ms", true, nullptr },
            { "mk", "Make-up", 0, 24, 4, "dB", false, nullptr }, { "mix", "Mix", 0, 100, 100, "%", false, nullptr } } },
        { "gate", "Gate", {
            { "th", "Schwelle", -80, 0, -40, "dB", false, nullptr }, { "at", "Attack", 0.1f, 50, 1, "ms", true, nullptr },
            { "re", "Release", 5, 1000, 100, "ms", true, nullptr }, { "rg", "Absenkung", 0, 80, 60, "dB", false, nullptr } } },
        { "dist", "Sättigung", {
            { "dr", "Drive", 0, 36, 12, "dB", false, nullptr }, { "tn", "Ton", 500, 18000, 8000, "Hz", true, nullptr },
            { "mix", "Mix", 0, 100, 100, "%", false, nullptr }, { "out", "Ausgang", -24, 6, -6, "dB", false, nullptr },
            { "ty", "Art", 0, 3, 0, "", false, "Weich|Hart|Falten|Röhre" } } },
        { "chorus", "Chorus", {
            { "rt", "Tempo", 0.05f, 8, 0.8f, "Hz", true, nullptr }, { "dp", "Tiefe", 0, 100, 50, "%", false, nullptr },
            { "dl", "Verzögerung", 3, 30, 12, "ms", false, nullptr }, { "fb", "Rückkopplung", 0, 90, 10, "%", false, nullptr },
            { "mix", "Mix", 0, 100, 50, "%", false, nullptr } } },
        { "phaser", "Phaser", {
            { "rt", "Tempo", 0.03f, 8, 0.4f, "Hz", true, nullptr }, { "dp", "Tiefe", 0, 100, 70, "%", false, nullptr },
            { "fb", "Rückkopplung", 0, 90, 40, "%", false, nullptr }, { "mix", "Mix", 0, 100, 50, "%", false, nullptr },
            { "fc", "Mitte", 200, 4000, 900, "Hz", true, nullptr }, { "st", "Stufen", 0, 2, 1, "", false, "4|6|8" } } },
        { "delay", "Delay", {
            { "tm", "Zeit", 10, 2000, 375, "ms", true, nullptr },
            { "sy", "Sync", 0, 7, 2, "", false, "Frei|1/4|1/8|1/8 punktiert|1/16|1/4 punktiert|1/2|1/8 Triole" },
            { "fb", "Rückkopplung", 0, 95, 40, "%", false, nullptr }, { "mix", "Mix", 0, 100, 30, "%", false, nullptr },
            { "pp", "Ping-Pong", 0, 100, 0, "%", false, nullptr }, { "lc", "Low-Cut", 20, 2000, 120, "Hz", true, nullptr },
            { "hc", "High-Cut", 1000, 20000, 7000, "Hz", true, nullptr } } },
        { "reverb", "Hall", {
            { "sz", "Größe", 0, 100, 60, "%", false, nullptr }, { "dc", "Nachhall", 0.2f, 12, 2.5f, "s", true, nullptr },
            { "dm", "Dämpfung", 0, 100, 45, "%", false, nullptr }, { "wd", "Breite", 0, 100, 100, "%", false, nullptr },
            { "mix", "Mix", 0, 100, 30, "%", false, nullptr }, { "pd", "Pre-Delay", 0, 200, 15, "ms", false, nullptr },
            { "lc", "Low-Cut", 20, 1000, 150, "Hz", true, nullptr } } },
        { "filter", "Filter", {
            { "ty", "Typ", 0, 2, 0, "", false, "Tiefpass|Bandpass|Hochpass" }, { "fc", "Frequenz", 30, 18000, 2000, "Hz", true, nullptr },
            { "rs", "Resonanz", 0, 100, 20, "%", false, nullptr }, { "rt", "LFO-Tempo", 0.02f, 10, 0.5f, "Hz", true, nullptr },
            { "dp", "LFO-Tiefe", 0, 4, 0, "Okt", false, nullptr }, { "mix", "Mix", 0, 100, 100, "%", false, nullptr } } },
        { "crush", "Bitcrusher", {
            { "bt", "Bits", 2, 16, 8, "", false, nullptr }, { "ds", "Downsample", 1, 32, 4, "x", false, nullptr },
            { "mix", "Mix", 0, 100, 100, "%", false, nullptr } } },
        { "width", "Stereo", {
            { "wd", "Breite", 0, 200, 100, "%", false, nullptr }, { "pn", "Panorama", -100, 100, 0, "%", false, nullptr },
            { "out", "Ausgang", -24, 12, 0, "dB", false, nullptr } } },
        { "limit", "Limiter", {
            { "in", "Eingang", 0, 24, 0, "dB", false, nullptr }, { "cl", "Obergrenze", -12, 0, -0.3f, "dB", false, nullptr },
            { "re", "Release", 5, 500, 60, "ms", true, nullptr } } },
    };
    return t;
}

const FxType* findFxType (const std::string& id)
{
    for (auto& t : fxTypes()) if (id == t.id) return &t;
    return nullptr;
}

std::unique_ptr<Fx> createFx (const std::string& id)
{
    std::unique_ptr<Fx> f;
    if (id == "eq") f = std::make_unique<Eq>();
    else if (id == "comp") f = std::make_unique<Comp>();
    else if (id == "gate") f = std::make_unique<Gate>();
    else if (id == "dist") f = std::make_unique<Dist>();
    else if (id == "chorus") f = std::make_unique<Chorus>();
    else if (id == "phaser") f = std::make_unique<Phaser>();
    else if (id == "delay") f = std::make_unique<Echo>();
    else if (id == "reverb") f = std::make_unique<Hall>();
    else if (id == "filter") f = std::make_unique<Filter>();
    else if (id == "crush") f = std::make_unique<Crush>();
    else if (id == "width") f = std::make_unique<Width>();
    else if (id == "limit") f = std::make_unique<Limiter>();
    if (! f) return nullptr;
    f->type = findFxType (id);
    for (size_t i = 0; i < f->type->params.size(); ++i) f->p[i].store (f->type->params[i].def);
    return f;
}
} // namespace st
