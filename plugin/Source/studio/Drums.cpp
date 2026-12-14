#include "Drums.h"
#include <algorithm>
#include <cmath>

namespace st
{
static constexpr float k2Pi = 6.28318530718f;

const char* Drums::paramName (int i)
{
    static const char* n[] = { "Stimmung", "Ausklang", "Helligkeit", "Punch", "Lautstärke" };
    return n[i];
}
float Drums::paramDefault (int i) { static const float d[] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.8f }; return d[i]; }

Drums::Drums() { for (int i = 0; i < NumParams; ++i) p[(size_t) i].store (paramDefault (i)); }

void Drums::prepare (double rate) { sr = rate; allOff(); }
void Drums::allOff() { for (auto& x : v) x.kind = None; }

float Drums::noise() { rng = rng * 1664525u + 1013904223u; return (float) (rng >> 8) / 8388608.0f - 1.0f; }

void Drums::noteOn (int note, float vel)
{
    Kind k = None; float f = 0, d = 0.3f, pan = 0;
    const float tune = std::pow (2.0f, (p[Tune].load() - 0.5f) * 1.0f);   // ±1/2 Oktave
    const float dec = std::pow (2.0f, (p[Decay].load() - 0.5f) * 2.0f);
    switch (note)
    {
        case 35: case 36: k = Kick; f = 52; d = 0.45f; break;
        case 38: case 40: k = Snare; f = 185; d = 0.2f; break;
        case 39: k = Clap; d = 0.25f; pan = 0.1f; break;
        case 42: case 44: k = HatC; d = note == 44 ? 0.07f : 0.05f; pan = 0.25f; break;
        case 46: k = HatO; d = 0.4f; pan = 0.25f; break;
        case 41: case 43: case 45: case 47: case 48: case 50:
        {
            static const int notes[] = { 41, 43, 45, 47, 48, 50 };
            static const float freqs[] = { 82, 98, 116, 138, 165, 196 };
            for (int i = 0; i < 6; ++i) if (notes[i] == note) { f = freqs[i]; pan = -0.4f + i * 0.16f; }
            k = Tom; d = 0.45f; break;
        }
        case 37: k = Rim; f = 820; d = 0.05f; break;
        case 49: case 57: case 52: case 55: k = Crash; d = 1.6f; pan = note == 49 ? -0.3f : 0.3f; break;
        case 51: case 53: case 59: k = Ride; d = 1.4f; pan = 0.35f; break;
        case 56: k = Bell; f = 560; d = 0.25f; break;
        default: return;
    }
    if (k == HatC) for (auto& x : v) if (x.kind == HatO) x.decay = std::min (x.decay, x.t + 0.01f);   // geschlossene Hi-Hat stoppt die offene
    Voice& x = v[next]; next = (next + 1) % numVoices;
    x = Voice {};
    x.kind = k; x.vel = vel; x.freq = f * tune; x.decay = d * dec; x.pan = pan;
    static const float ratios[6] = { 2.0f, 3.0f, 4.16f, 5.43f, 6.79f, 8.21f };
    for (int i = 0; i < 6; ++i) x.mph[i] = ratios[i] * 0.123f;
}

void Drums::render (float* L, float* R, int n)
{
    std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f);
    const float dt = (float) (1.0 / sr), tone = p[Tone].load(), punch = p[Punch].load(), lvl = p[Level].load();
    const float hpC = std::exp (-k2Pi * (5000.0f + 4000.0f * tone) / (float) sr);
    for (auto& x : v)
    {
        if (x.kind == None) continue;
        const float gl = std::cos ((x.pan + 1) * 0.785398f), gr = std::sin ((x.pan + 1) * 0.785398f);
        for (int i = 0; i < n; ++i)
        {
            const float t = x.t; float s = 0;
            switch (x.kind)
            {
                case Kick:
                {
                    const float pf = x.freq * (1 + (2.2f + punch * 2) * std::exp (-t * 35));
                    x.ph += pf * dt; x.ph -= std::floor (x.ph);
                    s = std::sin (k2Pi * x.ph) * std::exp (-t / x.decay * 3.5f);
                    s += noise() * std::exp (-t * 600) * 0.4f * punch;   // Klick
                    s = std::tanh (s * (1.2f + punch));
                    break;
                }
                case Snare: case Rim:
                {
                    x.ph += x.freq * (1 + 0.5f * std::exp (-t * 60)) * dt; x.ph -= std::floor (x.ph);
                    const float body = std::sin (k2Pi * x.ph) * std::exp (-t * (x.kind == Rim ? 80 : 25));
                    const float nz = noise(); x.hp = hpC * (x.hp + nz - x.lpS); x.lpS = nz;
                    const float snap = x.hp * std::exp (-t / x.decay * 4) * (0.6f + tone * 0.6f);
                    s = x.kind == Rim ? body * 0.8f + snap * 0.5f : body * (0.5f + punch * 0.4f) + snap;
                    break;
                }
                case Clap:
                {
                    const float nz = noise();
                    x.bp1 += (nz - x.bp1) * 0.35f; x.bp2 += (x.bp1 - x.bp2) * 0.35f;
                    const float band = x.bp1 - x.bp2;
                    float env = 0;
                    for (int b = 0; b < 3; ++b) { const float tb = t - b * 0.011f; if (tb >= 0) env += std::exp (-tb * 180); }
                    env += std::exp (-t / x.decay * 3) * 0.6f * (t > 0.022f);
                    s = band * env * 2.0f;
                    break;
                }
                case HatC: case HatO: case Crash: case Ride:
                {
                    float m = 0;   // metallisches Gemisch aus Rechtecken plus Rauschen
                    const float base = (x.kind == Ride ? 420.0f : 330.0f) * std::pow (2.0f, (p[Tune].load() - 0.5f));
                    for (int k = 0; k < 6; ++k) { x.mph[k] += base * (k + 1.37f * k * 0.5f + 1) * dt; x.mph[k] -= std::floor (x.mph[k]); m += x.mph[k] < 0.5f ? 1 : -1; }
                    const float nz = noise() * (x.kind == Ride ? 0.6f : 1.0f) + m * 0.15f;
                    x.hp = hpC * (x.hp + nz - x.lpS); x.lpS = nz;
                    const float env = std::exp (-t / x.decay * 4);
                    s = x.hp * env * (x.kind == Crash ? 0.7f : x.kind == Ride ? 0.45f : 0.55f);
                    if (x.kind == Ride) s += std::sin (k2Pi * 2.3f * base * t) * env * 0.1f;
                    break;
                }
                case Tom:
                {
                    x.ph += x.freq * (1 + 0.6f * std::exp (-t * 25)) * dt; x.ph -= std::floor (x.ph);
                    s = std::sin (k2Pi * x.ph) * std::exp (-t / x.decay * 3.5f) + noise() * std::exp (-t * 300) * 0.15f;
                    break;
                }
                case Bell:
                {
                    x.ph += x.freq * dt; x.ph -= std::floor (x.ph); x.ph2 += x.freq * 1.48f * dt; x.ph2 -= std::floor (x.ph2);
                    s = ((x.ph < 0.5f ? 1 : -1) + (x.ph2 < 0.5f ? 1 : -1)) * 0.25f * std::exp (-t / x.decay * 4);
                    break;
                }
                default: break;
            }
            s *= x.vel * lvl;
            L[i] += s * gl; R[i] += s * gr;
            x.t += dt;
            if (x.t > x.decay * 2.5f + 0.05f) { x.kind = None; break; }
        }
    }
}
} // namespace st
