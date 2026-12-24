#include "Split.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace song
{
namespace
{
constexpr int NF = 4096, HP = 1024, F = NF / 2 + 1;
enum { Pad, Chords, Lead, Free, kinds };
using Note = Nets::Note;

double hz (double midi) { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }
int binOf (double f) { return std::clamp (int (std::lround (f * NF / kRate)), 0, F - 1); }

template <class Fn> void eachFrame (int frames, Fn&& fn)
{
    constexpr int block = 32;
    parallel ((frames + block - 1) / block, [&] (int b) { for (int t = b * block, e = std::min (frames, t + block); t < e; ++t) fn (t); });
}

// A first cut by behaviour alone: what stands still, what is struck, what is noise. Shares of 0..1 per bin.
struct Rough { std::array<Mag, kinds> share; };
Rough rough (const Mag& A)
{
    Rough r;
    Mag open = A;
    meanTime (open, 5);
    const int n = int (std::lround (0.55 * kRate / HP)) | 1;
    minTime (open, n);
    maxTime (open, n);
    const Mag med = medianFreq (A, 31);
    const int T = A.frames;
    for (auto& s : r.share) s = Mag (F, T);
    constexpr int low = 48, tones = 60;             // C3 to B7
    Mag tone (tones, T);
    eachFrame (T, [&] (int t)
    {
        const float *a = A.at (t), *o = open.at (t), *m = med.at (t);
        float *pad = r.share[Pad].at (t), *hit = r.share[Chords].at (t), *noise = r.share[Free].at (t);
        for (int k = 0; k < F; ++k)
        {
            const float f = float (k) * kRate / NF, q = std::clamp (1.6f * m[k] / a[k], 0.0f, 1.0f);
            noise[k] = q * q * std::clamp ((f - 250.0f) / 500.0f, 0.0f, 1.0f);
            const float ton = 1.0f - noise[k];
            pad[k] = ton * std::pow (std::min (o[k], a[k]) / a[k], 1.5f);
            hit[k] = ton - pad[k];
        }
        for (int i = 0; i < tones; ++i)
            for (const auto& [h, w] : { std::pair { 1, 1.0f }, { 2, 0.6f }, { 3, 0.4f }, { 4, 0.3f } })
            {
                const double f0 = hz (low + i) * h;
                const int from = int (std::ceil (f0 * 0.97716 * NF / kRate)), to = std::max (from + 1, int (std::ceil (f0 * 1.02337 * NF / kRate)));
                float best = 0;
                for (int k = from; k < std::min (to, F); ++k) best = std::max (best, a[k] * hit[k]);
                tone.at (t)[i] += w * best;
            }
    });
    meanTime (tone, std::max (3, int (0.115 * kRate / HP)));
    // Is there one voice alone?
    Mono mono ((size_t) T);
    std::vector<int> top ((size_t) T);
    for (int t = 0; t < T; ++t)
    {
        const float* c = tone.at (t);
        const int b = int (std::max_element (c, c + tones) - c);
        top[(size_t) t] = b;
        float x = 0, y = 0;
        for (int i = 0; i < tones; ++i)
        {
            const int d = std::abs (i - b);
            if (d <= 1 || d == 12 || d == 19 || d == 24 || d == 28 || d == 31) continue;
            if (c[i] > x) { y = x; x = c[i]; } else y = std::max (y, c[i]);
        }
        mono[(size_t) t] = std::clamp ((0.62f - 0.5f * (x + y) / (c[b] + 1e-9f)) / 0.25f, 0.0f, 1.0f);
    }
    const Mono raw = mono;
    for (int t = 0; t < T; ++t)
    {
        std::array<float, 9> w {};
        for (int i = 0; i < 9; ++i) { const int at = t + i - 4; w[(size_t) i] = at >= 0 && at < T ? raw[(size_t) at] : 0.0f; }
        std::nth_element (w.begin(), w.begin() + 4, w.end());
        mono[(size_t) t] = w[4];
    }
    eachFrame (T, [&] (int t)
    {
        std::vector<float> comb ((size_t) F, 0.35f);
        const double f0 = hz (low + top[(size_t) t]);
        for (int h = 1; h < 9; ++h)
        {
            const double g = f0 * h, w = std::max (g * 0.03526, 1.6 * kRate / NF);
            for (int k = binOf (g - 3 * w); k <= binOf (g + 3 * w); ++k)
            {
                const double d = (double (k) * kRate / NF - g) / w;
                comb[(size_t) k] = std::max (comb[(size_t) k], float (std::exp (-0.5 * d * d)));
            }
        }
        float *ch = r.share[Chords].at (t), *le = r.share[Lead].at (t);
        for (int k = 0; k < F; ++k) { le[k] = ch[k] * mono[(size_t) t] * comb[(size_t) k]; ch[k] -= le[k]; }
    });
    for (auto& s : r.share) { meanTime (s, 3); meanFreq (s, 3); }
    return r;
}

std::vector<Note> joined (std::vector<Note> e, double gap)
{
    std::map<int, std::vector<Note>> by;
    for (auto& n : e) by[n.pitch].push_back (n);
    std::vector<Note> out;
    for (auto& [p, v] : by)
    {
        std::vector<Note> o;
        for (auto& n : v)
            if (! o.empty() && n.start - (o.back().start + o.back().length) < gap)
            {
                o.back().length = std::max (o.back().length, n.start + n.length - o.back().start);
                o.back().strength = std::max (o.back().strength, n.strength);
            }
            else o.push_back (n);
        out.insert (out.end(), o.begin(), o.end());
    }
    std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    return out;
}

// How strong the fundamental of a note is in A * share. Overtones give themselves away here.
struct Heard : Note { float level = 0; };
std::vector<Heard> levels (const std::vector<Note>& e, const Mag& A, const std::function<float (int, int)>& share)
{
    std::vector<Heard> out;
    for (auto& n : e)
    {
        const int from = std::clamp (int ((n.start + 0.02) * kRate / HP), 0, A.frames - 1), to = std::min (A.frames, from + std::max (2, int (std::min (n.length, 0.2) * kRate / HP)));
        const int a = binOf (hz (n.pitch - 0.4)), b = std::max (a, binOf (hz (n.pitch + 0.4)));
        double s = 0;
        for (int t = from; t < to; ++t) { float m = 0; for (int k = a; k <= b; ++k) m = std::max (m, A.at (t)[k] * share (t, k)); s += m; }
        Heard h;
        static_cast<Note&> (h) = n;
        h.level = float (s / std::max (1, to - from));
        out.push_back (h);
    }
    return out;
}

std::vector<Heard> withoutGhosts (const std::vector<Heard>& e, float rel)
{
    std::vector<Heard> out;
    for (auto& n : e)
    {
        bool ghost = false;
        for (auto& g : e)
        {
            const int d = n.pitch - g.pitch;
            if ((d == 12 || d == 19 || d == 24 || d == 28 || d == 31 || d == 34 || d == 36) && g.start <= n.start + 0.04
                && g.start + g.length > n.start + 0.03 && g.level * rel > n.level) { ghost = true; break; }
        }
        if (! ghost) out.push_back (n);
    }
    return out;
}

float highLevel (const std::vector<Heard>& e, const std::function<bool (size_t)>& take = {})
{
    Mono v;
    for (size_t i = 0; i < e.size(); ++i) if (! take || take (i)) v.push_back (e[i].level);
    return percentile (v, 90);
}

struct Voice { Heard n; int kind; };
std::vector<Voice> findNotes (const Stereo& x, const Mag& A, const Rough& r, double beat, Nets& nets, const Progress& progress)
{
    // Pad and struck notes are looked for apart: a standing chord hides what is played over it.
    const Mono mono = x.mono();
    auto part = [&] (const std::function<float (int, int)>& share)
    {
        auto s = stft (mono, NF, HP);
        eachFrame (s.frames, [&] (int t) { for (int k = 0; k < F; ++k) s.at (t)[k] *= share (t, k); });
        return istft (s, NF, HP, mono.size());
    };
    const auto padShare = [&] (int t, int k) { return r.share[Pad].at (t)[k]; };
    const auto hitShare = [&] (int t, int k) { return r.share[Chords].at (t)[k] + r.share[Lead].at (t)[k] + 0.7f * r.share[Free].at (t)[k]; };
    progress ("notes", 0.1f);
    auto standing = joined (nets.notes (part (padShare), { 0.35f, 0.22f, 0.25f }), 0.25);
    std::erase_if (standing, [&] (auto& n) { return n.length <= 1.5 * beat; });
    auto P = withoutGhosts (levels (standing, A, padShare), 0.55f);
    { const float q = 0.12f * highLevel (P); std::erase_if (P, [q] (auto& n) { return n.level <= q; }); }
    progress ("notes", 0.5f);
    auto S = withoutGhosts (levels (nets.notes (part (hitShare), { 0.5f, 0.3f, 0.06f }), A, hitShare), 0.7f);
    { const float q = 0.12f * highLevel (S); std::erase_if (S, [q] (auto& n) { return n.level <= q; }); }
    // Remains of the pad among the struck notes
    {
        const auto inPad = levels (std::vector<Note> (S.begin(), S.end()), A, padShare);
        std::vector<Heard> o;
        for (size_t i = 0; i < S.size(); ++i)
        {
            bool stands = false;
            for (auto& p : P) stands |= p.pitch == S[i].pitch && p.start < S[i].start - 0.08 && p.start + p.length > S[i].start + 0.05;
            if (! (stands && S[i].level < 0.8f * inPad[i].level)) o.push_back (S[i]);
        }
        S = std::move (o);
    }
    // Several notes at once are a chord, one alone is the lead.
    auto together = [&] (size_t i, double win, const std::function<bool (size_t)>& take)
    {
        std::vector<size_t> g;
        for (size_t j = i; j-- > 0 && S[i].start - S[j].start < win;) if (take (j)) g.push_back (j);
        for (size_t j = i; j < S.size() && S[j].start - S[i].start < win; ++j) if (take (j)) g.push_back (j);
        return g;
    };
    std::vector<int> npc (S.size()), kind (S.size());
    int three = 0;
    for (size_t i = 0; i < S.size(); ++i)
    {
        std::set<int> pc;
        for (const auto j : together (i, 0.05, [&] (size_t j) { return S[j].level > 0.25f * S[i].level; })) pc.insert (S[j].pitch % 12);
        npc[i] = int (pc.size());
        three += npc[i] >= 3;
    }
    const int need = double (three) > 0.2 * double (S.size()) ? 3 : 2;       // some songs only have two-note chords
    for (size_t i = 0; i < S.size(); ++i) kind[i] = npc[i] >= need || S[i].pitch < 52 ? Chords : Lead;
    auto pitches = [&] (int k) { Mono v; for (size_t i = 0; i < S.size(); ++i) if (kind[i] == k) v.push_back (float (S[i].pitch)); return v; };
    if (auto solo = pitches (Lead), ch = pitches (Chords); solo.size() > 8 && ch.size() > 8)
    {
        // Where the lead plays alone it shows its range; top notes of chords in that range belong to it.
        const float lo = percentile (solo, 25), c60 = percentile (ch, 60), c75 = percentile (ch, 75);
        const auto before = kind;
        for (size_t i = 0; i < S.size(); ++i)
            if (before[i] == Chords)
            {
                std::vector<int> p;
                for (const auto j : together (i, 0.05, [&] (size_t j) { return before[j] == Chords; })) p.push_back (S[j].pitch);
                std::sort (p.begin(), p.end());
                if (p.size() > 3 && S[i].pitch == p.back() && float (S[i].pitch) >= lo && p.back() - p[p.size() - 2] >= 4) kind[i] = Lead;
            }
            else if (float (S[i].pitch) < c60 && lo > c75) kind[i] = Chords;
    }
    const auto leads = std::count (kind.begin(), kind.end(), int (Lead));
    const float quiet = leads > 8 ? 0.12f * highLevel (S, [&] (size_t i) { return kind[i] == Lead; }) : 0.0f;
    std::vector<Voice> out;
    for (auto& n : P) out.push_back ({ n, Pad });
    for (size_t i = 0; i < S.size(); ++i) if (kind[i] != Lead || S[i].level > quiet) out.push_back ({ S[i], kind[i] });
    return out;
}
} // namespace

Synths splitSynths (const Stereo& x, double beat, Nets& nets, const Progress& progress)
{
    progress ("notes", 0.0f);
    Spec X[2] = { stft (x.l, NF, HP), stft (x.r, NF, HP) };
    const int T = X[0].frames;
    Mag V (F, T);
    eachFrame (T, [&] (int t)
    {
        for (int k = 0; k < F; ++k) V.at (t)[k] = std::sqrt (0.5f * (std::norm (X[0].at (t)[k]) + std::norm (X[1].at (t)[k]))) + 1e-7f;
    });
    const Rough ro = rough (V);
    const auto notes = findNotes (x, V, ro, beat, nets, progress);

    // Non-negative factors: one spectrum per kind and pitch, active only where its notes sound.
    struct Part { std::vector<float> w; int kind; int lo, hi; };
    std::vector<Part> parts;
    std::map<std::pair<int, int>, std::vector<const Voice*>> groups;
    for (auto& v : notes) groups[{ v.kind, v.n.pitch }].push_back (&v);
    double mean = 0;
    for (const float v : V.d) mean += v;
    mean /= double (std::max<size_t> (1, V.d.size()));
    Mono all = V.d;
    const float median = percentile (std::move (all), 50);
    std::vector<Mono> H;
    for (auto& [id, g] : groups)
    {
        Part p { std::vector<float> ((size_t) F), id.first, 0, F };
        const double f0 = hz (id.second);
        for (int h = 1; h <= 40 && h * f0 < 16000; ++h)
        {
            const double c = h * f0, s = std::max (1.1 * kRate / NF, c * 0.006);
            for (int k = binOf (c - 4 * s); k <= binOf (c + 4 * s); ++k)
            {
                const double d = (double (k) * kRate / NF - c) / s;
                const auto v = float (std::exp (-0.5 * d * d) / std::pow (h, 0.8));
                if (v >= 1e-3f) p.w[(size_t) k] = std::max (p.w[(size_t) k], v);
            }
        }
        Mono h ((size_t) T);
        const double tail = id.first == Pad ? 0.7 : 0.35;
        for (auto* v : g)
            for (int t = std::max (0, int ((v->n.start - 0.05) * kRate / HP) + 1); t < T; ++t)
            {
                const double s = double (t) * HP / kRate, over = s - v->n.start - v->n.length;
                if (over > tail) break;
                h[(size_t) t] = std::max (h[(size_t) t], float (v->n.strength * (over <= 0 ? 1.0 : std::exp (-over / (tail / 3)))));
            }
        parts.push_back (std::move (p));
        H.push_back (std::move (h));
    }
    for (int lo = 0; lo < F; lo += 128)     // takes the noise
    {
        Part p { std::vector<float> ((size_t) F), Free, lo, std::min (F, lo + 128) };
        std::fill (p.w.begin() + p.lo, p.w.begin() + p.hi, 1.0f);
        parts.push_back (std::move (p));
        H.push_back (Mono ((size_t) T, 0.15f * median));
    }
    const size_t K = parts.size();
    double sumH = 0;
    for (auto& h : H) for (const float v : h) sumH += v;
    const auto scale = float (mean * F / std::max (1.0, sumH / T));
    for (size_t k = 0; k < K; ++k)
    {
        float s = 1e-9f;
        for (const float v : parts[k].w) s += v;
        for (auto& v : parts[k].w) v /= s;
        for (auto& v : H[k]) v *= scale;
    }
    auto model = [&] (int t, float* r)
    {
        std::fill (r, r + F, 1e-7f);
        for (size_t k = 0; k < K; ++k)
            if (const float h = H[k][(size_t) t]; h > 0)
                for (int i = parts[k].lo; i < parts[k].hi; ++i) r[i] += parts[k].w[(size_t) i] * h;
        for (int i = 0; i < F; ++i) r[i] = V.at (t)[i] / r[i];
    };
    constexpr int rounds = 45, block = 128;
    const int blocks = (T + block - 1) / block;
    for (int round = 0; round < rounds; ++round)
    {
        progress ("timbre", float (round) / rounds);
        std::vector<float> sumW (K);
        for (size_t k = 0; k < K; ++k) { sumW[k] = 1e-9f; for (const float v : parts[k].w) sumW[k] += v; }
        std::vector<std::vector<float>> acc ((size_t) blocks);
        parallel (blocks, [&] (int b)
        {
            std::vector<float> r ((size_t) F);
            auto& a = acc[(size_t) b];
            a.assign (K * size_t (F), 0.0f);
            for (int t = b * block; t < std::min (T, (b + 1) * block); ++t)
            {
                model (t, r.data());
                for (size_t k = 0; k < K; ++k)
                    if (float& h = H[k][(size_t) t]; h > 0)
                    {
                        float s = 0;
                        for (int i = parts[k].lo; i < parts[k].hi; ++i) s += parts[k].w[(size_t) i] * r[(size_t) i];
                        h *= s / sumW[k];
                    }
                model (t, r.data());
                for (size_t k = 0; k < K; ++k)
                    if (const float h = H[k][(size_t) t]; h > 0 && parts[k].kind != Free)
                        for (int i = 0; i < F; ++i) a[k * size_t (F) + (size_t) i] += r[(size_t) i] * h;
            }
        });
        parallel (int (K), [&] (int ki)
        {
            const auto k = size_t (ki);
            if (parts[k].kind == Free) return;
            float sum = 1e-9f;
            for (const float v : H[k]) sum += v;
            float s = 1e-9f;
            for (int i = 0; i < F; ++i)
            {
                float n = 0;
                for (auto& a : acc) n += a[k * size_t (F) + (size_t) i];
                s += parts[k].w[(size_t) i] *= n / sum;
            }
            for (auto& v : parts[k].w) v /= s;
            for (auto& v : H[k]) v *= s;
            if (parts[k].kind == Pad && round % 5 == 4)      // pads change slowly
            {
                const Mono h = H[k];
                for (int t = 0; t < T; ++t)
                    if (h[(size_t) t] > 0)
                    {
                        float m = 0;
                        for (int d = -2; d <= 2; ++d) m += h[(size_t) std::clamp (t + d, 0, T - 1)];
                        H[k][(size_t) t] = m / 5;
                    }
            }
        });
    }
    progress ("timbre", 1.0f);

    // From the model to shares. What fits none of them goes to its neighbour, there is no effects track.
    Mag still = V;
    meanTime (still, 3);
    { const int n = int (std::lround (0.4 * kRate / HP)) | 1; minTime (still, n); maxTime (still, n); }
    std::array<Mag, 3> G;
    for (auto& g : G) g = Mag (F, T);
    constexpr float power = 1.6f;
    eachFrame (T, [&] (int t)
    {
        for (size_t k = 0; k < K; ++k)
            if (const float h = H[k][(size_t) t]; h > 0 && parts[k].kind != Free)
            {
                float* g = G[(size_t) parts[k].kind].at (t);
                for (int i = 0; i < F; ++i) g[i] += parts[k].w[(size_t) i] * h;
            }
        for (int i = 0; i < F; ++i)
        {
            const float s = std::clamp (still.at (t)[i] / V.at (t)[i], 0.0f, 1.0f);
            const float f[3] = { 0.25f + 1.5f * std::pow (s, 1.5f), 0.25f + 1.2f * (1 - s), 0.35f + 1.0f * (1 - s) };
            for (size_t c = 0; c < 3; ++c) G[c].at (t)[i] = std::pow (G[c].at (t)[i] * f[c], power);
        }
    });
    for (auto& g : G)
    {
        Mag near = g;
        meanFreq (near, 41);
        meanTime (near, 5);
        for (size_t i = 0; i < g.d.size(); ++i) g.d[i] += 0.03f * near.d[i] + 1e-12f;
    }
    eachFrame (T, [&] (int t)
    {
        for (int i = 0; i < F; ++i)
        {
            float g[3], r[3], sg = 0, sr = 0, s = 0;
            for (size_t c = 0; c < 3; ++c)
            {
                sg += g[c] = G[c].at (t)[i];
                sr += r[c] = std::pow (V.at (t)[i] * std::max (0.0f, ro.share[c].at (t)[i]), power) + 1e-12f;
            }
            for (size_t c = 0; c < 3; ++c) s += g[c] = std::sqrt ((g[c] / sg + 1e-3f) * (r[c] / sr + 1e-3f));
            for (size_t c = 0; c < 3; ++c) G[c].at (t)[i] = g[c] / s;
        }
    });
    Synths out;
    Stereo* to[3] = { &out.pad, &out.chords, &out.lead };
    for (size_t c = 0; c < 3; ++c)
        for (int ch = 0; ch < 2; ++ch)
        {
            Spec s = X[ch];
            for (size_t i = 0; i < s.d.size(); ++i) s.d[i] *= G[c].d[i];
            (ch == 0 ? to[c]->l : to[c]->r) = istft (s, NF, HP, x.size());
        }
    return out;
}
} // namespace song
