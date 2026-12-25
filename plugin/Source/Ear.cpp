#include "Ear.h"
#include "Synth.h"

#include <algorithm>
#include <complex>
#include <memory>

namespace km
{
namespace
{
constexpr int rate = 32000, frame = 4096, hop = 1024;

void fft (std::vector<std::complex<float>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const auto step = std::polar (1.0f, -6.2831853f / (float) len);
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<float> w (1.0f, 0.0f);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= step;
            }
        }
    }
}

float deviation (const std::vector<float>& x)
{
    if (x.size() < 3) return 0.0f;
    float mean = 0, dev = 0;
    for (const float v : x) mean += v;
    mean /= (float) x.size();
    for (const float v : x) dev += (v - mean) * (v - mean);
    return std::sqrt (dev / (float) x.size());
}
} // namespace

Heard listen (const Genome& g, int note, float held)
{
    Heard h;
    auto syn = std::make_unique<Synth>();
    syn->prepare (rate);
    syn->setPatch (g);
    syn->provide();
    const int on = (int) (held * rate) / hop * hop, all = on + 2 * rate / hop * hop;
    std::vector<float> L ((size_t) all), R ((size_t) all);
    syn->noteOn (note, 0.75f);
    for (int i = 0; i < all; i += hop)
    {
        if (i == on) syn->noteOff (note);
        syn->render (L.data() + i, R.data() + i, hop);
    }
    // Level per hop
    std::vector<float> lev;
    double mid = 0, side = 0;
    for (int i = 0; i < all; i += hop)
    {
        double sum = 0;
        for (int k = i; k < i + hop; ++k)
        {
            const float l = L[(size_t) k], r = R[(size_t) k];
            if (! std::isfinite (l) || ! std::isfinite (r)) { h.finite = false; return h; }
            sum += 0.5 * (double (l) * l + double (r) * r);
            mid += 0.25 * double (l + r) * double (l + r);
            side += 0.25 * double (l - r) * double (l - r);
        }
        lev.push_back ((float) std::sqrt (sum / hop));
    }
    h.width = (float) std::sqrt (side / std::max (1e-12, mid + side));
    const size_t onHops = (size_t) (on / hop);
    const auto top = std::max_element (lev.begin(), lev.begin() + (long) onHops);
    const float peak = std::max (*top, 1e-7f);
    h.level = 20.0f * std::log10 (peak);
    size_t a = 0;
    while (a < onHops && lev[a] < 0.8f * peak) ++a;
    h.attack = (float) a * hop / rate;
    h.sustain = std::min (1.0f, lev[onHops - 1] / peak);
    size_t t = onHops;
    while (t < lev.size() && lev[t] > 0.01f * peak) ++t;
    h.tail = (float) (t - onHops) * hop / rate;

    // Spectrum, weighted by energy over the held note
    std::vector<float> window ((size_t) frame), power ((size_t) frame / 2, 0.0f), centres, levels;
    for (int i = 0; i < frame; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (6.2831853f * (float) i / frame);
    std::vector<std::complex<float>> buf ((size_t) frame);
    const float bin = (float) rate / frame;
    for (int at = 0; at + frame <= on; at += hop * 2)
    {
        for (int i = 0; i < frame; ++i) buf[(size_t) i] = 0.5f * (L[(size_t) (at + i)] + R[(size_t) (at + i)]) * window[(size_t) i];
        fft (buf);
        double sum = 1e-12, centre = 0;
        for (size_t k = 2; k < power.size(); ++k)
        {
            const float p = std::norm (buf[k]);
            power[k] += p;
            sum += std::sqrt (p);
            centre += std::sqrt (p) * (double) k * bin;
        }
        const float l = lev[(size_t) (at / hop) + 1];
        if (l > 0.05f * peak) { centres.push_back (std::log2 (std::max (20.0f, (float) (centre / sum)))); levels.push_back (l / peak); }
    }
    double total = 1e-12, amp = 1e-12, centre = 0, lows = 0, logs = 0, shapeSum = 1e-12;
    for (size_t k = 2; k < power.size(); ++k)
    {
        const double f = (double) k * bin, m = std::sqrt (power[k]);
        total += power[k];
        amp += m;
        centre += m * f;
        if (f < 150.0) lows += power[k];
        logs += std::log (power[k] + 1e-12);
        const int band = (int) std::floor (std::log2 (f / 60.0));
        if (band >= 0) { h.shape[(size_t) std::min (7, band)] += (float) m; shapeSum += m; }
    }
    for (auto& s : h.shape) s /= (float) shapeSum;
    h.bright = (float) (centre / amp);
    h.low = (float) (lows / total);
    const double n = (double) power.size() - 2.0;
    h.noise = (float) std::clamp ((10.0 * std::log10 (std::exp (logs / n) / (total / n) + 1e-12) + 60.0) / 60.0, 0.0, 1.0);
    h.movement = std::clamp (deviation (centres) * 0.7f + deviation (levels) * 0.7f, 0.0f, 1.0f);

    // Does it sound the note that was played? Partials of the note and of the octave
    // below count, up to four times the note; beyond that nearly everything would match.
    const double f0 = 440.0 * std::pow (2.0, (note - 69) / 12.0) * 0.5;
    double in = 0, range = 1e-12;
    for (size_t k = 2; k < power.size(); ++k)
    {
        const double f = (double) k * bin;
        if (f < f0 * 0.45 || f > f0 * 8.5) continue;
        const double near = f < 0.75 * f0 ? 0.5 * f0 : std::max (1.0, std::round (f / f0)) * f0;
        range += power[k];
        if (std::abs (f - near) <= std::max (2.2 * bin, 0.021 * near)) in += power[k];
    }
    h.tune = (float) (in / range);
    return h;
}

float distance (const Heard& a, const Heard& b)
{
    float shape = 0;
    for (size_t i = 0; i < a.shape.size(); ++i) shape += std::abs (a.shape[i] - b.shape[i]);
    auto far = [] (float x, float y, float unit) { return std::min (1.0f, std::abs (x - y) / unit); };
    auto lg = [] (float s) { return std::log2 (std::max (0.01f, s)); };
    return 0.55f * std::min (1.5f, shape) + 0.25f * far (std::log2 (a.bright), std::log2 (b.bright), 1.5f)
         + 0.2f * far (lg (a.attack), lg (b.attack), 3.0f) + 0.2f * far (a.sustain, b.sustain, 0.6f)
         + 0.12f * far (lg (a.tail), lg (b.tail), 3.0f) + 0.15f * far (a.movement, b.movement, 0.3f)
         + 0.15f * far (a.noise, b.noise, 0.3f) + 0.08f * far (a.width, b.width, 0.5f);
}
} // namespace km
