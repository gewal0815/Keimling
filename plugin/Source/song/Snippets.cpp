// Finds the beat, the notes and the cleanest places of every instrument and cuts them out.
#include "Song.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace song
{
namespace
{
double db (double x) { return 10.0 * std::log10 (x + 1e-14); }

// Rise of the spectrum in 48 bands, 172 values per second.
constexpr int kHop = 256;
Mono flux (const Mono& x, double low)
{
    const auto s = stft (x, 1024, kHop);
    constexpr int bands = 48;
    std::array<int, bands + 1> edge {};
    auto mel = [] (double f) { return 2595.0 * std::log10 (1.0 + f / 700.0); };
    for (int b = 0; b <= bands; ++b)
    {
        const double m = mel (low) + (mel (20000.0) - mel (low)) * b / bands;
        edge[(size_t) b] = std::max (b > 0 ? edge[(size_t) b - 1] + 1 : 1, int (700.0 * (std::pow (10.0, m / 2595.0) - 1.0) * 1024 / kRate));
    }
    Mag e (bands, s.frames);
    float top = 1e-12f;
    for (int t = 0; t < s.frames; ++t)
        for (int b = 0; b < bands; ++b)
        {
            float v = 0;
            for (int k = edge[(size_t) b]; k < std::min (513, edge[(size_t) b + 1]); ++k) v += std::norm (s.at (t)[k]);
            e.at (t)[b] = v;
            top = std::max (top, v);
        }
    for (auto& v : e.d) v = std::log (v / top + 1e-5f);
    Mono f ((size_t) s.frames);
    for (int t = 2; t < s.frames; ++t)
        for (int b = 0; b < bands; ++b) f[(size_t) t] += std::max (0.0f, e.at (t)[b] - e.at (t - 2)[b]) / bands;
    return f;
}

struct Event { double t = 0, length = 0, sound = 0; float force = 0; int step = 0; Pitch pitch; float score = 0; };

struct Setup { double low, apart; float rel; double longest; };
std::vector<Event> onsets (const Mono& m, const Setup& s, const Grid& g)
{
    const auto f = flux (m, s.low);
    const float height = 0.25f * percentile (f, 98);
    std::vector<Event> out;
    if (height <= 0) return out;
    Mono force;
    for (const int k : peaks (f, height, int (s.apart * kRate / kHop)))
    {
        Event e;
        e.t = double (k) * kHop / kRate;
        const auto a = size_t (e.t * kRate);
        e.force = float (rms (m.data() + a, std::min<size_t> (2205, m.size() - std::min (m.size(), a))));
        out.push_back (e);
        force.push_back (e.force);
    }
    const float least = s.rel * percentile (force, 95);
    std::erase_if (out, [least] (auto& e) { return e.force <= least; });
    // At most one per 16th
    std::vector<Event> grid;
    for (auto& e : out)
    {
        e.step = int (std::lround (g.at (e.t) * 4.0));
        if (grid.empty() || grid.back().step != e.step) grid.push_back (e);
    }
    for (size_t i = 0; i < grid.size(); ++i) grid[i].length = grid[i].sound = i + 1 < grid.size() ? grid[i + 1].t - grid[i].t : 1.0;
    return grid;
}

// A note goes on until it is really struck again: same pitch and no jump in level means it still sounds.
void sustain (std::vector<Event>& e, const Mono& m, bool pitched)
{
    auto level = [&] (double t) { const auto a = size_t (std::max (0.0, t) * kRate); return a + 1323 < m.size() ? rms (m.data() + a, 1323) + 1e-6 : 1e-6; };
    auto look = [&] (double t)
    {
        const auto a = std::min (m.size() - 1, size_t (std::max (0.0, t) * kRate));
        auto s = spectrum (m.data() + a, m.size() - a, 4096);
        s.resize (1500);
        for (auto& v : s) v = std::sqrt (v);
        return s;
    };
    for (size_t i = e.size(); i-- > 1;)
    {
        auto& a = e[i - 1];
        const double b = e[i].t, rise = 2.0 * db (level (b + 0.01) / level (b - 0.035));
        if (rise <= -6 || rise >= 2) continue;
        if (pitched && std::abs (a.pitch.midi - e[i].pitch.midi) > 0.5f) continue;
        const auto x = look (std::max (a.t + 0.01, b - 0.1)), y = look (b + 0.01);
        double xy = 0, xx = 1e-9, yy = 1e-9;
        for (size_t k = 0; k < x.size(); ++k) { xy += x[k] * y[k]; xx += x[k] * x[k]; yy += y[k] * y[k]; }
        if (xy / std::sqrt (xx * yy) > (pitched ? 0.8 : 0.9)) a.sound += e[i].sound;
    }
}

Stereo piece (const Stereo& x, double from, double seconds)
{
    const auto n = size_t (std::max (0.0, seconds) * kRate);
    const long long a = (long long) (from * kRate);
    Stereo y { Mono (n), Mono (n) };
    for (size_t i = 0; i < n; ++i)
        if (const long long k = a + (long long) i; k >= 0 && k < (long long) x.size()) { y.l[i] = x.l[(size_t) k]; y.r[i] = x.r[(size_t) k]; }
    return y;
}

void crop (Stereo& x, size_t from, size_t to)
{
    for (auto* c : { &x.l, &x.r }) { c->resize (std::min (to, c->size())); c->erase (c->begin(), c->begin() + long (std::min (from, c->size()))); }
}

void fade (Stereo& x, double in, double out)
{
    const size_t n = x.size(), a = std::min (n / 2, size_t (in * kRate)), b = std::min (n / 2, size_t (out * kRate));
    for (auto* c : { &x.l, &x.r })
    {
        for (size_t i = 0; i < a; ++i) (*c)[i] *= float (i) / float (a);
        for (size_t i = 0; i < b; ++i) (*c)[n - 1 - i] *= float (0.5 - 0.5 * std::cos (3.14159265 * double (i) / double (b)));
    }
}

// After the attack every band may only get quieter. That removes strangers from the tail.
void softTail (Stereo& x)
{
    constexpr int size = 1024, hop = 256, bands = 21;
    const size_t len = x.size();
    x.l.resize (len + size); x.r.resize (len + size);
    Spec X[2] = { stft (x.l, size, hop), stft (x.r, size, hop) };
    const int T = X[0].frames, bins = X[0].bins;
    std::vector<int> edge { 0 };
    for (int b = 0; b < bands; ++b)
        if (const int k = int (90.0 * std::pow (20000.0 / 90.0, double (b) / (bands - 1)) * size / kRate); k > edge.back()) edge.push_back (k);
    edge.push_back (bins);
    Mag G (bins, T, 1.0f);
    for (size_t q = 0; q + 1 < edge.size(); ++q)
    {
        std::vector<float> e ((size_t) T, 1e-14f);
        for (int t = 0; t < T; ++t)
            for (int k = edge[q]; k < edge[q + 1]; ++k) e[(size_t) t] += std::norm (X[0].at (t)[k]) + std::norm (X[1].at (t)[k]);
        const int look = std::clamp (int (0.09 * kRate / hop), 3, T), top = int (std::max_element (e.begin(), e.begin() + look) - e.begin());
        float c = e[(size_t) top];
        for (int t = top + 1; t < T; ++t)
        {
            const float v = e[(size_t) t];
            if (v > c * 1.7f) { for (int k = edge[q]; k < edge[q + 1]; ++k) G.at (t)[k] = std::max (0.05f, std::sqrt (c * 1.7f / v)); c *= 0.97f; }
            else c = std::max (std::min (c, v * 1.15f), v * 0.5f);
        }
    }
    meanTime (G, 5);
    for (auto& s : X) for (size_t i = 0; i < s.d.size(); ++i) s.d[i] *= G.d[i];
    x.l = istft (X[0], size, hop, len);
    x.r = istft (X[1], size, hop, len);
}

// Exactly from the attack to where it has died away.
Stereo oneShot (const Stereo& src, double t, double seconds, bool clean)
{
    auto x = piece (src, t - 0.012, seconds + 0.012);
    if (clean) softTail (x);
    const size_t n = x.size();
    if (n < 2000) return {};
    Mono e (n);
    double run = 0;
    for (size_t i = 0; i < n; ++i)
    {
        auto v = [&] (size_t k) { return double (std::max (std::abs (x.l[k]), std::abs (x.r[k]))); };
        run += v (i) - (i >= 32 ? v (i - 32) : 0.0);
        e[i] = float (run / 32);
    }
    const auto top = size_t (std::max_element (e.begin(), e.begin() + long (std::min (n, size_t (0.06 * kRate)))) - e.begin());
    size_t from = 0;
    for (size_t i = 0; i <= top; ++i) if (e[i] < 0.03f * e[top]) from = i;
    const float peak = *std::max_element (e.begin(), e.end());
    size_t to = n;
    while (to > from + 2205 && e[to - 1] < 0.004f * peak) --to;
    crop (x, from, to);
    return x;
}

// Can a part of it be repeated without being noticed? Then held notes hold.
void findLoop (Snippet& s, double shortest, double longest)
{
    auto& x = s.audio;
    const Mono m = x.mono();
    const size_t n = m.size(), win = size_t (0.03 * kRate);
    if (n < size_t (kRate / 6)) return;
    double peak = 1e-9;
    for (size_t i = 0; i + win < n; i += win) peak = std::max (peak, rms (m.data() + i, win));
    size_t end = n - std::min (n / 4, size_t (0.09 * kRate));          // before the fade
    while (end > n / 3 && rms (m.data() + end - win, win) < 0.45 * peak) end -= win / 2;
    if (end <= n / 3 || end < win * 3) return;
    const auto minLoop = size_t (std::max (0.04, shortest) * kRate), first = std::max (win, n / 6);
    if (end < first + minLoop) return;
    double best = 0;
    size_t at = 0;
    const size_t b = end;
    double eb = 1e-12;
    for (size_t i = 0; i < win; i += 2) eb += double (m[b - win + i]) * m[b - win + i];
    const size_t lowest = b > size_t (longest * kRate) + first ? b - size_t (longest * kRate) : first;
    for (size_t a = lowest; a + minLoop <= b; ++a)
    {
        double ab = 0, ea = 1e-12;
        for (size_t i = 0; i < win; i += 2) { const double p = m[a - win + i], q = m[b - win + i]; ab += p * q; ea += p * p; }
        const double c = ab / std::sqrt (ea * eb) - 0.15 * std::abs (std::log (ea / eb));
        if (c > best) { best = c; at = a; }
    }
    if (best < 0.8) return;
    // The end of the loop is blended into what comes before its beginning.
    for (auto* c : { &x.l, &x.r })
        for (size_t i = 0; i < win; ++i)
        {
            const float w = float (i + 1) / float (win);
            float& y = (*c)[b - win + i];
            y += ((*c)[at - win + i] - y) * w;
        }
    s.loopA = int (at);
    s.loopB = int (b);
}

std::array<float, 12> chromaOf (const Mono& m)
{
    std::array<float, 12> c {};
    constexpr int size = 16384;
    const size_t step = 8192;
    for (size_t a = 0; a == 0 || a + step < m.size(); a += step)
    {
        const auto s = spectrum (m.data() + a, m.size() - a, size);
        for (int k = int (90.0 * size / kRate); k < int (1800.0 * size / kRate); ++k)
        {
            const float v = s[(size_t) k];
            if (v < s[(size_t) k - 1] || v < s[(size_t) k + 1]) continue;
            const double midi = 69.0 + 12.0 * std::log2 (double (k) * kRate / size / 440.0);
            c[size_t (((int (std::lround (midi)) % 12) + 12) % 12)] += v * float (std::pow (0.5, std::max (0.0, midi - 66.0) / 18.0));
        }
    }
    const float top = *std::max_element (c.begin(), c.end());
    if (top > 0) for (auto& v : c) v /= top;
    return c;
}

const char* const kNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

void nameChord (Snippet& s)
{
    float best = -9;
    for (int r = 0; r < 12; ++r)
        for (const int third : { 3, 4 })
        {
            auto c = [&] (int i) { return s.chroma[size_t ((r + i) % 12)]; };
            float other = 0;
            for (int i = 0; i < 12; ++i) if (i != 0 && i != third && i != 7) other += c (i);
            const float v = 1.1f * c (0) + c (third) + c (7) - 0.35f * other;
            if (v > best) { best = v; s.root = float (48 + r); s.note = juce::String (kNames[r]) + (third == 3 ? "m" : ""); }
        }
    s.tonal = s.poly = true;
}

void finish (Snippet& s)
{
    float peak = 1e-9f;
    for (auto* c : { &s.audio.l, &s.audio.r }) for (const float v : *c) peak = std::max (peak, std::abs (v));
    for (auto* c : { &s.audio.l, &s.audio.r }) for (auto& v : *c) v *= 0.89f / peak;
    const size_t n = s.audio.size(), k = std::max<size_t> (1, n / 48);
    float top = 1e-9f;
    s.wave.clear();
    for (size_t i = 0; i < 48; ++i)
    {
        float v = 0;
        for (size_t j = i * k; j < std::min (n, (i + 1) * k); ++j) v = std::max (v, std::max (std::abs (s.audio.l[j]), std::abs (s.audio.r[j])));
        s.wave.push_back (v);
        top = std::max (top, v);
    }
    for (auto& v : s.wave) v = std::round (100.0f * v / top) / 100.0f;
}

// What it sounds like in 24 bands, without level: to tell sounds apart.
std::array<float, 24> face (const Mono& m, double t)
{
    std::array<float, 24> f {};
    const auto a = std::min (m.size(), size_t (t * kRate));
    const auto s = spectrum (m.data() + a, std::min<size_t> (m.size() - a, size_t (0.15 * kRate)), 8192);
    float mean = 0;
    for (size_t b = 0; b < f.size(); ++b)
    {
        const auto edge = [] (double i) { return size_t (40.0 * std::pow (400.0, i / 24.0) * 8192 / kRate) + 1; };
        float e = 1e-6f;
        for (size_t k = edge (double (b)); k < std::max (edge (double (b)) + 1, edge (double (b) + 1)) && k < s.size(); ++k) e += s[k] * s[k];
        f[b] = std::log (e);
        mean += f[b] / 24.0f;
    }
    for (auto& v : f) v -= mean;
    return f;
}

Groove grooveOf (const std::vector<Event>& e, bool phrases)
{
    Groove g;
    if (e.empty()) return g;
    std::array<float, 32> n {};
    std::vector<int> bars;
    Mono len, force;
    for (auto& x : e)
    {
        const auto s = size_t (((x.step % 32) + 32) % 32);
        n[s] += 1;
        g.force[s] += x.force;
        bars.push_back (int (std::floor (x.step / 32.0)));
        len.push_back (float (x.sound));
        force.push_back (x.force);
    }
    std::sort (bars.begin(), bars.end());
    const auto active = float (std::unique (bars.begin(), bars.end()) - bars.begin());
    const float top = std::max (1e-9f, percentile (force, 90));
    for (size_t s = 0; s < 32; ++s)
    {
        g.force[s] = n[s] > 0 ? std::clamp (g.force[s] / n[s] / top, 0.25f, 1.0f) : 0.6f;
        g.chance[s] = std::min (1.0f, n[s] / active);
    }
    g.length = percentile (len, phrases ? 60.0f : 50.0f);   // seconds here, turned into steps by the caller
    return g;
}
} // namespace

// ---------------------------------------------------------------------------
double Grid::at (double s) const
{
    if (beats.size() < 2) return s * bpm / 60.0;
    const auto it = std::upper_bound (beats.begin(), beats.end(), s);
    const auto i = std::clamp<long> (long (it - beats.begin()) - 1, 0, long (beats.size()) - 2);
    return double (i) + (s - beats[(size_t) i]) / (beats[(size_t) i + 1] - beats[(size_t) i]);
}

Grid findGrid (const Stereo& drums, const Stereo& music)
{
    Mono d = drums.mono();
    const Mono mu = music.mono();
    if (rms (d.data(), d.size()) < 0.05 * rms (mu.data(), mu.size()))       // no drums: the notes give the beat
        for (size_t i = 0; i < std::min (d.size(), mu.size()); ++i) d[i] += mu[i];
    Mono f = flux (d, 30);
    const double rate = double (kRate) / kHop;
    Grid g;
    double mean = 0, dev = 0;
    for (const float v : f) mean += v;
    mean /= double (std::max<size_t> (1, f.size()));
    for (const float v : f) dev += (v - mean) * (v - mean);
    dev = std::sqrt (dev / double (std::max<size_t> (1, f.size()))) + 1e-9;
    for (auto& v : f) v = float ((v - mean) / dev);

    // Tempo: where the rises repeat, 78 to 185 BPM, around 125 more likely
    double best = -1e9, period = rate * 60 / 120;
    auto ac = [&] (double lag)
    {
        double s = 0;
        size_t n = 0;
        for (double i = lag; i < double (f.size()) - 1; i += 1, ++n)
        {
            const double at = i - lag;
            const auto k = size_t (at);
            s += f[size_t (i)] * (f[k] + (f[k + 1] - f[k]) * (at - double (k)));
        }
        return n ? s / double (n) : 0.0;
    };
    for (double bpm = 78; bpm < 185; bpm *= 1.004)
    {
        const double lag = rate * 60 / bpm, o = std::log2 (bpm / 125.0) / 0.7;
        const double v = (ac (lag) + 0.5 * ac (2 * lag) + 0.25 * ac (4 * lag)) * std::exp (-0.5 * o * o);
        if (v > best) { best = v; period = lag; }
    }
    // The best path of beats, which may drift a little
    const int n = int (f.size());
    std::vector<double> score ((size_t) n);
    std::vector<int> from ((size_t) n, -1);
    for (int t = 0; t < n; ++t)
    {
        double b = 0;
        for (int d2 = int (period * 0.7); d2 <= int (period * 1.4) && d2 <= t; ++d2)
        {
            const double r = std::log (d2 / period), v = score[size_t (t - d2)] - 400.0 * r * r;
            if (v > b) { b = v; from[(size_t) t] = t - d2; }
        }
        score[(size_t) t] = f[(size_t) t] + b;
    }
    if (n == 0) return g;
    int t = n - 1;
    for (int i = std::max (0, n - int (period * 1.5)); i < n; ++i) if (score[(size_t) i] > score[(size_t) t]) t = i;
    std::vector<double> raw;
    for (; t >= 0; t = from[(size_t) t]) raw.push_back (double (t) / rate);
    std::reverse (raw.begin(), raw.end());
    if (raw.size() < 8) { for (double s = 0; s < double (n) / rate; s += period / rate) g.beats.push_back (s); g.bpm = 60 * rate / period; return g; }
    // A straight line through the neighbours takes the jitter out.
    for (int i = 0; i < int (raw.size()); ++i)
    {
        double sx = 0, sy = 0, sxx = 0, sxy = 0, w = 0;
        for (int k = std::max (0, i - 8); k <= std::min (int (raw.size()) - 1, i + 8); ++k) { const double x = k - i, y = raw[(size_t) k]; sx += x; sy += y; sxx += x * x; sxy += x * y; w += 1; }
        const double slope = (w * sxy - sx * sy) / (w * sxx - sx * sx);
        g.beats.push_back ((sy - slope * sx) / w);
    }
    g.bpm = 60.0 * double (g.beats.size() - 1) / (g.beats.back() - g.beats.front());

    // Where a two bar pattern begins: there the harmony changes most.
    std::vector<std::array<float, 12>> c;
    for (size_t i = 0; i + 1 < g.beats.size(); ++i)
    {
        const auto a = std::min (mu.size(), size_t (std::max (0.0, g.beats[i]) * kRate)), b = std::min (mu.size(), size_t (std::max (0.0, g.beats[i + 1]) * kRate));
        c.push_back (b > a + 2000 ? chromaOf (Mono (mu.begin() + long (a), mu.begin() + long (b))) : std::array<float, 12> {});
    }
    std::array<double, 8> change {};
    for (size_t i = 1; i < c.size(); ++i)
        for (size_t k = 0; k < 12; ++k) change[i % 8] += std::abs (c[i][k] - c[i - 1][k]);
    size_t bar = 0;
    for (size_t i = 0; i < 4; ++i) if (change[i] + change[i + 4] > change[bar] + change[bar + 4]) bar = i;
    const auto first = long (change[bar + 4] > change[bar] ? bar + 4 : bar);
    // Beats before it are kept as an upbeat: count from a place that is a multiple of 8 beats away.
    const double step = 60.0 / g.bpm;
    for (long k = first; k < 8 && first > 0; ++k) g.beats.insert (g.beats.begin(), g.beats.front() - step);
    return g;
}

Song makeSnippets (Tracks& tr, const Progress& progress)
{
    progress ("beat", 0.0f);
    Song song;
    if (tr.rest.size() == 0) tr.rest = { Mono (tr.drums.size()), Mono (tr.drums.size()) };
    Stereo music = tr.rest;
    for (auto* s : { &tr.bass, &tr.voice })
        for (size_t i = 0; i < std::min (music.size(), s->size()); ++i) { music.l[i] += s->l[i]; music.r[i] += s->r[i]; }
    const Grid grid = findGrid (tr.drums, music);
    song.bpm = std::round (grid.bpm * 100.0) / 100.0;
    const double beat = 60.0 / grid.bpm;

    const Mono mMusic = music.mono(), mRest = tr.rest.mono();
    const double loudest = [&] { Mono v; for (size_t a = 0; a + kRate < mMusic.size(); a += kRate) v.push_back (float (rms (mMusic.data() + a, kRate))); return v.empty() ? 1e-6 : double (percentile (v, 95)) + 1e-6; }();

    auto addSorted = [&] (std::vector<Snippet> list, int role)
    {
        int i = 0;
        for (auto& s : list)
        {
            s.role = role;
            s.id = juce::String (roleKey (role)) + "-" + juce::String (++i).paddedLeft ('0', 2);
            finish (s);
            song.snippets.push_back (std::move (s));
        }
    };
    // Struck instruments: score every note, keep the best ones that differ from each other.
    struct Job { int role; const Stereo* src; Setup set; float lowNote, highNote; };
    const Job jobs[] = { { Bass, &tr.bass, { 30, 0.09, 0.22f, 1.4 }, 24, 60 },
                         { Chords, &tr.chords, { 150, 0.1, 0.22f, 1.6 }, 0, 0 },
                         { Lead, &tr.lead, { 200, 0.09, 0.25f, 1.2 }, 48, 96 } };
    int done = 0;
    for (const auto& j : jobs)
    {
        progress ("cut", 0.1f + 0.2f * float (done++));
        const Mono m = j.src->mono();
        const bool pitched = j.highNote > 0;
        double top = 0;
        for (size_t a = 0; a + kRate < m.size(); a += kRate) top = std::max (top, rms (m.data() + a, kRate));
        if (top < 0.02 * loudest) continue;                                 // the song does not have it
        auto ev = onsets (m, j.set, grid);
        if (pitched)
        {
            Mono q = m;
            lowpass (q, j.role == Bass ? 700 : 3500, kRate);
            const int step = j.role == Bass ? 8 : 2;
            Mono z (q.size() / size_t (step));
            for (size_t i = 0; i < z.size(); ++i) z[i] = q[i * size_t (step)];
            parallel (int (ev.size()), [&] (int i)
            {
                auto& e = ev[(size_t) i];
                const double r = double (kRate) / step;
                const auto a = std::min (z.size(), size_t ((e.t + 0.02) * r));
                e.pitch = pitchOf (z.data() + a, std::min (z.size() - a, size_t (std::min (0.35, std::max (0.09, e.length - 0.02)) * r)), r, j.lowNote, j.highNote);
            });
        }
        sustain (ev, m, pitched);
        song.groove[(size_t) j.role] = grooveOf (ev, false);
        const Mono other = [&] { Mono o = mMusic; for (size_t i = 0; i < std::min (o.size(), m.size()); ++i) o[i] -= m[i]; return o; }();
        Mono forces;
        for (auto& e : ev) forces.push_back (e.force);
        const float strong = percentile (forces, 95) + 1e-9f;
        std::vector<std::array<float, 24>> look (ev.size());
        parallel (int (ev.size()), [&] (int i)
        {
            auto& e = ev[(size_t) i];
            const double d = std::min (j.set.longest, e.sound);
            const auto a = size_t (std::max (0.0, e.t) * kRate), n = std::min (m.size() - std::min (m.size(), a), size_t (d * kRate));
            const double alone = std::clamp (2.0 * db (rms (m.data() + a, n) / (rms (other.data() + a, n) + 1e-6)), -30.0, 12.0);
            e.score = float (0.35 * alone + (pitched ? 22.0 : 30.0) * std::sqrt (d / j.set.longest) + 0.9 * db (double (e.force) / strong) + (pitched ? 14.0 * e.pitch.clarity : 7.0));
            look[(size_t) i] = face (m, e.t);
        });
        std::vector<size_t> order (ev.size());
        std::iota (order.begin(), order.end(), size_t { 0 });
        std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return ev[a].score > ev[b].score; });
        std::vector<Snippet> list;
        std::vector<size_t> taken;
        for (const auto i : order)
        {
            if (list.size() >= 14) break;
            const auto& e = ev[i];
            if (pitched && e.pitch.clarity < 0.6f) continue;
            if (! list.empty() && e.score < ev[taken[0]].score - 24.0f) break;
            int samePitch = 0;
            bool twin = false;
            for (const auto k : taken)
            {
                double d = 0;
                for (size_t b = 0; b < 24; ++b) d += std::abs (look[i][b] - look[k][b]) / 24.0;
                const bool pitch = pitched && std::lround (ev[k].pitch.midi) == std::lround (e.pitch.midi);
                samePitch += pitch;
                twin |= d < (pitched ? (pitch ? 0.8 : 0.0) : 0.7);
            }
            if (twin || samePitch >= 2) continue;
            Snippet s;
            const double d = std::min (j.set.longest, e.sound - 0.004);
            // Where the instrument stands alone the cut comes from before the last split: no mask, no artefacts.
            const Stereo* src = j.src;
            if (j.role != Bass)
            {
                const auto a = size_t (std::max (0.0, e.t) * kRate), n = std::min (m.size() - std::min (m.size(), a), size_t (std::min (d, 0.25) * kRate));
                const auto x = spectrum (m.data() + a, n, 16384), y = spectrum (mRest.data() + a, n, 16384);
                double all = 1e-12, worst = 1;
                for (const float v : y) all += v * v;
                for (const auto& [lo, hi] : { std::pair { 30, 150 }, { 150, 500 }, { 500, 2000 }, { 2000, 6000 }, { 6000, 16000 } })
                {
                    double p = 0, q = 1e-14;
                    for (int k = lo * 16384 / kRate; k < hi * 16384 / kRate; ++k) { p += x[(size_t) k] * x[(size_t) k]; q += y[(size_t) k] * y[(size_t) k]; }
                    if (q > 6e-5 * all) worst = std::min (worst, p / q);
                }
                if (worst > 0.8) src = &tr.rest;
            }
            s.audio = oneShot (*src, e.t, d, true);
            if (s.audio.size() < size_t (0.09 * kRate)) continue;
            const Mono a = s.audio.mono();
            s.chroma = chromaOf (a);
            if (pitched)
            {
                s.tonal = true;
                s.root = e.pitch.midi;
                const int p = int (std::lround (s.root));
                s.note = juce::String (kNames[p % 12]) + juce::String (p / 12 - 1);
            }
            else nameChord (s);
            findLoop (s, pitched ? 0.05 : 0.15, pitched ? 0.5 : 0.8);
            fade (s.audio, 0.0007, std::min (0.09, 0.25 * s.seconds()));
            s.quality = std::clamp ((e.score - ev[order[0]].score + 24.0f) / 24.0f, 0.0f, 1.0f);
            taken.push_back (i);
            list.push_back (std::move (s));
        }
        addSorted (std::move (list), j.role);
    }

    // Standing sounds and whole bars: from the grid, not from attacks.
    auto bars = [&] (const Stereo& src, int role, double beats, size_t most, bool attack)
    {
        const Mono m = src.mono();
        struct Place { double t; double level, even; };
        std::vector<Place> all;
        Mono v;
        const auto n = size_t (beats * beat * kRate);
        for (size_t b = 0; b < grid.beats.size(); b += 4)
        {
            const double t = grid.beats[b];
            const auto a = size_t (std::max (0.0, t) * kRate);
            if (t < 0 || a + n >= m.size()) continue;
            Mono parts;
            for (size_t i = 0; i < 16; ++i) parts.push_back (float (rms (m.data() + a + i * n / 16, n / 16)));
            const double level = rms (m.data() + a, n);
            all.push_back ({ t, level, double (*std::min_element (parts.begin(), parts.end())) / (*std::max_element (parts.begin(), parts.end()) + 1e-9) });
            v.push_back (float (level));
        }
        if (v.empty()) return;
        const double top = percentile (v, 95) + 1e-9;
        if (top < 0.02 * loudest) return;
        std::stable_sort (all.begin(), all.end(), [&] (auto& a, auto& b) { return db (a.level / top) + (attack ? 0.0 : 6.0 * a.even) > db (b.level / top) + (attack ? 0.0 : 6.0 * b.even); });
        std::vector<Snippet> list;
        for (auto& p : all)
        {
            if (list.size() >= most || p.level < 0.3 * top) break;
            Snippet s;
            // A little more than the bar, so that its end can be blended into its beginning.
            constexpr double before = 0.003, blend = 0.05;
            s.audio = piece (src, p.t - before, before + blend + double (n) / kRate);
            s.chroma = chromaOf (s.audio.mono());
            bool twin = false;
            for (auto& o : list)
            {
                float d = 0;
                for (size_t k = 0; k < 12; ++k) d += std::abs (o.chroma[k] - s.chroma[k]);
                twin |= d < 1.3f;
            }
            if (twin) continue;
            nameChord (s);
            {
                const auto w = size_t (blend * kRate), a = size_t (before * kRate) + w, b = a + n;
                for (auto* c : { &s.audio.l, &s.audio.r })
                    for (size_t i = 0; i < w && b - w + i < c->size(); ++i)
                    {
                        const float x = float (i + 1) / float (w);
                        float& y = (*c)[b - w + i];
                        y = y * std::sqrt (1 - x) + (*c)[a - w + i] * std::sqrt (x);
                    }
                crop (s.audio, 0, b);
                s.loopA = int (a);
                s.loopB = int (std::min (b, s.audio.size()));
            }
            fade (s.audio, attack ? 0.003 : 0.02, 0.0);
            s.quality = float (std::clamp (p.level / top * (attack ? 1.0 : 0.5 + 0.5 * p.even), 0.0, 1.0));
            list.push_back (std::move (s));
        }
        addSorted (std::move (list), role);
    };
    progress ("cut", 0.7f);
    bars (tr.pad, Pad, 4, 8, false);
    bars (music, Harmony, 4, 8, true);
    song.groove[Pad].chance[0] = 1; song.groove[Pad].chance[16] = 0.6f; song.groove[Pad].length = float (4 * beat);
    song.groove[Pad].force.fill (0.8f);
    song.groove[Harmony] = song.groove[Pad];

    // The voice: phrases and single syllables
    progress ("cut", 0.85f);
    if (const Mono m = tr.voice.mono(); m.size() > kRate)
    {
        constexpr size_t hop = 441;
        Mono e (m.size() / hop);
        for (size_t i = 0; i < e.size(); ++i) { const size_t a = i * hop > 661 ? i * hop - 661 : 0; e[i] = float (rms (m.data() + a, std::min<size_t> (1323, m.size() - a))); }
        const float top = percentile (e, 98), on = std::max (0.16f * top, float (0.01 * loudest));
        if (top > 0.03 * loudest)
        {
            auto pitch = [&] (Snippet& s)
            {
                Mono x = s.audio.mono();
                lowpass (x, 1500, kRate);
                Mono z (x.size() / 4);
                for (size_t i = 0; i < z.size(); ++i) z[i] = x[i * 4];
                Mono found;
                for (size_t a = 0; a + 660 < z.size(); a += 330)
                    if (const auto p = pitchOf (z.data() + a, 660, kRate / 4.0, 40, 84); p.clarity > 0.8f) found.push_back (p.midi);
                s.chroma = chromaOf (s.audio.mono());
                if (found.size() < 3 || double (found.size()) < 0.3 * double (z.size()) / 330.0) return;
                s.tonal = true;
                s.root = percentile (found, 50);
                const int p = int (std::lround (s.root));
                s.note = juce::String (kNames[p % 12]) + juce::String (p / 12 - 1);
            };
            std::vector<Event> phrases;
            size_t from = 0;
            bool open = false;
            size_t quiet = 0;
            for (size_t i = 0; i <= e.size(); ++i)
            {
                const bool loud = i < e.size() && e[i] > on;
                if (loud) { if (! open) { open = true; from = i; } quiet = 0; }
                else if (open && (++quiet > 12 || i == e.size()))          // 0.12 s of silence end a phrase
                {
                    open = false;
                    const size_t to = i - quiet + 1;
                    Event p;
                    p.t = double (from) * hop / kRate;
                    p.sound = double (to - from) * hop / kRate;
                    p.force = float (rms (m.data() + from * hop, std::min (m.size(), to * hop) - from * hop));
                    p.step = int (std::lround (grid.at (p.t) * 4));
                    if (p.sound > 0.35) phrases.push_back (p);
                }
            }
            song.groove[Voice] = grooveOf (phrases, true);
            auto syl = onsets (m, { 150, 0.12, 0.35f, 0.5 }, grid);
            song.groove[Syllable] = grooveOf (syl, false);
            auto best = [&] (std::vector<Event> v, double shortest, double longest, size_t most, int role)
            {
                std::erase_if (v, [&] (auto& x) { return x.sound < shortest; });
                auto worth = [] (const Event& x) { return x.force * std::sqrt (std::min (2.0, x.sound)) + 1e-9; };
                std::stable_sort (v.begin(), v.end(), [&] (auto& a, auto& b) { return worth (a) > worth (b); });
                std::vector<Snippet> list;
                std::vector<std::array<float, 24>> look;
                for (auto& x : v)
                {
                    if (list.size() >= most) break;
                    const auto f = face (m, x.t + 0.03);
                    bool twin = false;
                    for (auto& o : look) { double d = 0; for (size_t b = 0; b < 24; ++b) d += std::abs (o[b] - f[b]) / 24.0; twin |= d < 0.55; }
                    if (twin) continue;
                    Snippet s;
                    s.audio = role == Voice ? piece (tr.voice, x.t - 0.03, std::min (longest, x.sound) + 0.06) : oneShot (tr.voice, x.t, std::min (longest, x.sound), false);
                    if (s.audio.size() < size_t (0.09 * kRate)) continue;
                    fade (s.audio, role == Voice ? 0.01 : 0.002, std::min (0.08, 0.25 * s.seconds()));
                    pitch (s);
                    s.quality = std::clamp (float (worth (x) / worth (v[0])), 0.0f, 1.0f);
                    look.push_back (f);
                    list.push_back (std::move (s));
                }
                addSorted (std::move (list), role);
            };
            best (phrases, 0.5, 8 * beat, 10, Voice);
            best (syl, 0.12, 0.5, 14, Syllable);
        }
    }
    for (auto& g : song.groove) g.length = std::max (0.5f, float (g.length / beat * 4.0));     // seconds -> 16ths
    progress ("cut", 1.0f);
    return song;
}
} // namespace song
