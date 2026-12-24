#include "Grow.h"

#include <algorithm>
#include <cmath>

namespace song
{
using keimling::PlayNote;
using keimling::seq_detail::hash01;

const char* twistName (int t)
{
    static const char* const n[numTwists] = { "Bewegung", "Rückwärts-Anlauf", "Formanten", "Stotterer", "Oktav-Schimmer" };
    return n[(size_t) juce::jlimit (0, numTwists - 1, t)];
}

Match matchFor (const Song& s, int role, int branch, juce::uint32 seed)
{
    std::vector<int> have;
    for (int r = 0; r < numRoles; ++r)
        if (r != role && std::any_of (s.snippets.begin(), s.snippets.end(), [r] (auto& x) { return x.role == r; })) have.push_back (r);
    Match m;
    m.partner = have.empty() ? role : have[size_t (hash01 (seed, 101 + uint64_t (branch)) * double (have.size()))];
    m.twist = int (hash01 (seed, 301 + uint64_t (branch)) * numTwists);
    return m;
}

// ---------------------------------------------------------------------------
// Sound
// ---------------------------------------------------------------------------
namespace
{
constexpr int kSize = 2048, kStep = 512, kBands = 28;

int edgeOf (int b) { return std::min (kSize / 2 + 1, int (40.0 * std::pow (450.0, double (b) / kBands) * kSize / kRate) + b / 4); }

Mag bandsOf (const Spec& a, const Spec& b)
{
    Mag e (kBands, a.frames);
    for (int t = 0; t < a.frames; ++t)
        for (int k = 0; k < kBands; ++k)
        {
            const int from = edgeOf (k), to = std::max (from + 1, edgeOf (k + 1));
            float s = 0;
            for (int i = from; i < std::min (to, a.bins); ++i) s += std::norm (a.at (t)[i]) + std::norm (b.at (t)[i]);
            e.at (t)[k] = s / float (to - from);
        }
    return e;
}

double power (const Mono& a, const Mono& b)
{
    double s = 1e-12;
    for (size_t i = 0; i < a.size(); ++i) s += double (a[i]) * a[i] + double (b[i]) * b[i];
    return s / double (std::max<size_t> (1, 2 * a.size()));
}

// The body of `a` with the movement of `b`: how b's tone colour changes over time is laid over a.
// The phases of a stay, so both versions can be blended without holes.
Stereo moveLike (const Stereo& a, const Stereo& b, int formants)
{
    Spec A[2] = { stft (a.l, kSize, kStep), stft (a.r, kSize, kStep) };
    const Spec B[2] = { stft (b.l, kSize, kStep), stft (b.r, kSize, kStep) };
    const Mag ea = bandsOf (A[0], A[1]), eb = bandsOf (B[0], B[1]);
    const int T = ea.frames;
    float topA = 1e-12f, topB = 1e-12f;
    for (const float v : ea.d) topA = std::max (topA, v);
    for (const float v : eb.d) topB = std::max (topB, v);
    Mag g (kBands, T);
    for (int t = 0; t < T; ++t)
    {
        const double at = double (t) * (eb.frames - 1) / std::max (1, T - 1);
        const int f = int (at), n = std::min (f + 1, eb.frames - 1);
        const auto w = float (at - f);
        for (int k = 0; k < kBands; ++k)
        {
            const int q = std::clamp (k + formants, 0, kBands - 1);
            const float want = ((1 - w) * eb.at (f)[q] + w * eb.at (n)[q]) / topB, is = ea.at (t)[k] / topA;
            // Where the snippet itself has nothing there is nothing to bring out.
            const float most = is < 1e-6f ? 1.0f : 6.0f;
            g.at (t)[k] = std::clamp (std::pow ((want + 1e-7f) / (is + 1e-7f), 0.42f), 0.06f, most);
        }
    }
    meanTime (g, 3);
    for (int t = 0; t < T; ++t)
        for (int k = 0, b0 = 0; k < A[0].bins; ++k)
        {
            while (b0 + 1 < kBands && edgeOf (b0 + 1) <= k) ++b0;
            const int from = edgeOf (b0), to = std::max (from + 1, edgeOf (b0 + 1));
            const float w = std::clamp (float (k - from) / float (to - from), 0.0f, 1.0f);
            const float v = g.at (t)[b0] * (1 - w) + g.at (t)[std::min (b0 + 1, kBands - 1)] * w;
            A[0].at (t)[k] *= v;
            A[1].at (t)[k] *= v;
        }
    return { istft (A[0], kSize, kStep, a.size()), istft (A[1], kSize, kStep, a.size()) };
}
} // namespace

std::shared_ptr<const km::Body> makeBody (const Song& song, const Snippet& s, const Snippet* partner, int twist)
{
    auto out = std::make_shared<km::Body>();
    auto& o = *out;
    const size_t n = s.audio.size();
    Stereo x = partner != nullptr ? moveLike (s.audio, partner->audio, twist == 2 ? 4 : 0) : s.audio;
    auto both = [&x] (const auto& f) { f (x.l); f (x.r); };
    if (twist == 1)         // it first grows backwards out of nothing
    {
        const size_t m = std::min (n / 2, size_t (0.35 * kRate));
        both ([&] (Mono& c)
        {
            Mono back (m);
            for (size_t i = 0; i < m; ++i) back[i] = c[m - 1 - i] * float (double (i) / double (m));
            const Mono old = c;
            for (size_t i = 0; i < n; ++i)
            {
                const float w = std::clamp (float (i) / float (m) * 1.4f - 0.4f, 0.0f, 1.0f);
                c[i] = i < m ? back[i] * (1 - w * w) + old[i] * w * w : old[i];
            }
        });
    }
    else if (twist == 3)    // cut into 16ths, every third one stays shut
    {
        const double step = 60.0 / song.bpm / 4 * kRate;
        both ([&] (Mono& c)
        {
            for (size_t i = 0; i < n; ++i)
            {
                const double p = double (i) / step, in = p - std::floor (p);
                const float open = int (p) % 3 == 2 ? 0.12f : 1.0f;
                c[i] *= open * float (std::clamp ((1.0 - in) * 6.0, 0.0, 1.0) * std::clamp (in * 40.0 + (p < 1 ? 1.0 : 0.0), 0.0, 1.0));
            }
        });
    }
    else if (twist == 4)    // the octave above joins in
        both ([&] (Mono& c)
        {
            const Mono up = resample (c, 2.0 * kRate, kRate);       // half as long, an octave higher
            for (size_t i = 0; i < n; ++i)
            {
                const size_t k = up.empty() ? 0 : i % up.size();
                const float edge = up.empty() ? 0.0f : std::clamp (float (std::min (k, up.size() - 1 - k)) / 600.0f, i < 600 ? 1.0f : 0.0f, 1.0f);
                c[i] = 0.75f * c[i] + 0.6f * (up.empty() ? 0.0f : up[k]) * edge;
            }
        });
    // As loud as the snippet itself, and the loop has to close again.
    const double p = power (s.audio.l, s.audio.r);
    float g = float (std::min (4.0, std::sqrt (p / power (x.l, x.r)))), peak = 1e-9f;
    both ([&] (Mono& c) { for (const float v : c) peak = std::max (peak, std::abs (v)); });
    g = std::min (g, 1.2f / peak);
    both ([&] (Mono& c) { for (auto& v : c) v = std::isfinite (v) ? v * g : 0.0f; });
    if (s.loopA >= 0)
    {
        const int w = std::min (s.loopA, std::min (1323, (s.loopB - s.loopA) / 2));
        both ([&] (Mono& c)
        {
            for (int i = 0; i < w; ++i)
            {
                float& y = c[size_t (s.loopB - w + i)];
                y += (c[size_t (s.loopA - w + i)] - y) * float (i + 1) / float (w);
            }
        });
    }
    o.own[0] = s.audio.l; o.own[1] = s.audio.r;
    o.cross[0] = std::move (x.l); o.cross[1] = std::move (x.r);
    o.rate = kRate;
    o.root = s.root;
    o.tonal = s.tonal;
    o.poly = s.poly;
    o.reach = s.role == Bass || s.role == Lead ? 12.0f : 6.0f;
    o.loopA = s.loopA;
    o.loopB = s.loopB;
    o.chroma = s.chroma;
    // Loudest quarter of a second
    double loud = 1e-6;
    const size_t w = std::min (n, size_t (kRate / 4));
    for (size_t a = 0; a + w <= n; a += w / 2 + 1) loud = std::max (loud, std::sqrt (0.5 * (std::pow (rms (o.own[0].data() + a, w), 2) + std::pow (rms (o.own[1].data() + a, w), 2))));
    o.gain = float (std::clamp (0.2 / loud, 0.25, 2.0));
    return out;
}

// ---------------------------------------------------------------------------
// Notes
// ---------------------------------------------------------------------------
std::vector<PlayNote> weave (const keimling::PlaySnapshot& snap, const Song& song, const Snippet& sn, int partner, float cross, int branch, uint64_t dice)
{
    std::vector<PlayNote> out;
    const int role = sn.role, steps = int (std::lround (snap.loopLengthBeats * 4));
    if (steps <= 0) return out;
    const Groove &own = song.groove[(size_t) role], &other = song.groove[(size_t) partner];
    const bool slow = role == Pad || role == Harmony, phrase = role == Voice;
    const uint64_t id = dice ^ (uint64_t (branch + 1) * 0x9E3779B97F4A7C15ull);
    // Early phases stay sparse, later ones fill up.
    const float full = std::array<float, 3> { 0.7f, 0.9f, 1.1f }[(size_t) snap.stage];

    // A motif of two bars. Each step decides once which parent it listens to, so moving along the branch
    // changes one step after the other instead of throwing everything again.
    auto motif = [&] (uint64_t version)
    {
        std::array<float, 32> hit {};
        for (size_t s = 0; s < 32; ++s)
        {
            const bool crossed = hash01 (id, 1000 + s) < double (cross);
            const Groove& g = crossed ? other : own;
            float p = g.chance[s] * full;
            if (slow && crossed) p *= 0.6f;                         // chords in the partner's rhythm, but not all of it
            if (phrase) p = crossed ? 0.3f * g.chance[s] : p * 1.6f;
            else if (! slow) p = std::pow (std::min (1.0f, p), 0.75f);
            // The version only throws some of the steps again.
            const uint64_t v = hash01 (id + version * 77, 3000 + s) < 0.3 ? version : 0;
            if (hash01 (id + v * 131, 2000 + s) < double (p)) hit[s] = g.force[s];
        }
        if (std::all_of (hit.begin(), hit.end(), [] (float h) { return h == 0; }))
        {
            const auto& c = cross > 0.5f ? other.chance : own.chance;
            const auto best = size_t (std::max_element (c.begin(), c.end()) - c.begin());
            hit[best] = 0.8f;
        }
        return hit;
    };
    const std::array<std::array<float, 32>, 3> m { motif (0), motif (1), motif (2) };
    static constexpr int form[4] = { 0, 1, 0, 2 };                  // statement, answer, statement, turn

    // The chord that sounds or sounded last at a place, from the pad and the bass of the loop.
    auto chordAt = [&] (double beat)
    {
        std::vector<int> now;
        double latest = -1;
        for (const auto& n : snap.notes)
        {
            if (n.part != keimling::Part::Pad) continue;
            if (n.startBeat > beat + 0.01) break;
            if (n.startBeat > latest + 0.3) { now.clear(); latest = n.startBeat; }
            now.push_back (n.pitch);
        }
        if (now.empty())
            for (const auto& c : snap.arrangement.chords)
                if (c.startBeat <= beat + 0.01) now.assign (c.chord.notes.begin(), c.chord.notes.end());
        std::sort (now.begin(), now.end());
        now.erase (std::unique (now.begin(), now.end()), now.end());
        return now;
    };
    auto bassAt = [&] (double beat, const std::vector<int>& chord)
    {
        int b = chord.empty() ? 48 : chord[0];
        for (const auto& n : snap.notes) { if (n.startBeat > beat + 0.01) break; if (n.part == keimling::Part::Bass) b = n.pitch; }
        return b;
    };
    const int root = int (std::lround (sn.root));
    auto closest = [root] (int pc) { int p = root + ((pc - root) % 12 + 12) % 12; if (p - root > 6) p -= 12; return std::clamp (p, 12, 115); };

    struct Hit { int step; float force; };
    std::vector<Hit> hits;
    int free = 0;
    for (int s = 0; s < steps; ++s)
    {
        const auto& h = m[(size_t) form[(s / 32) % 4]];
        if (h[size_t (s % 32)] <= 0 || s < free) continue;
        hits.push_back ({ s, h[size_t (s % 32)] });
        if (phrase) free = s + std::max (8, int (std::ceil (sn.seconds() * song.bpm / 15.0)));   // let it finish
    }
    int contour = int (hash01 (id, 5) * 3);
    for (size_t i = 0; i < hits.size(); ++i)
    {
        const auto& h = hits[i];
        const double at = h.step * 0.25, next = (i + 1 < hits.size() ? hits[i + 1].step : steps) * 0.25;
        const double want = phrase ? sn.seconds() * song.bpm / 60.0 : slow ? 16.0 : 0.25 * double ((1 - cross) * own.length + cross * other.length);
        const double len = std::max (0.12, std::min (next - at, std::max (want, 0.25)) - 0.02);
        const auto chord = chordAt (at);
        if (chord.empty()) continue;
        const int vel = std::clamp (int (std::lround (127.0 * (0.45 + 0.5 * double (h.force)))), 1, 127);
        const auto part = keimling::Part::Pad;                       // not used, the branch has a voice of its own
        if (sn.poly)
        {
            for (const int p : chord) out.push_back ({ p, at, len, vel, part });
            continue;
        }
        int pc = chord[0];
        if (role == Bass) pc = bassAt (at, chord);
        else if (role == Lead || role == Syllable)
        {
            const double r = hash01 (id, 7000 + uint64_t (h.step % 64));
            contour += r < 0.35 ? 1 : r < 0.6 ? -1 : r < 0.75 ? 2 : 0;
            pc = chord[size_t (((contour % int (chord.size())) + int (chord.size())) % int (chord.size()))];
        }
        else if (role == Voice && ! chord.empty())                   // the chord tone that is closest to how it was sung
            for (const int c : chord) if (std::abs (closest (c) - root) < std::abs (closest (pc) - root)) pc = c;
        out.push_back ({ closest (pc), at, len, vel, part });
    }
    return out;
}

Key keyOf (const Song& s)
{
    std::array<double, 12> c {};
    for (auto& x : s.snippets)
    {
        const double w = (x.role == Harmony ? 2.0 : x.role == Voice || x.role == Syllable ? 0.0 : 1.0) * (0.2 + double (x.quality)) * std::min (2.0, x.seconds());
        for (size_t i = 0; i < 12; ++i) c[i] += w * double (x.chroma[i]);
    }
    static constexpr double major[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static constexpr double minor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    Key best;
    double top = -1e9;
    double mean = 0;
    for (const double v : c) mean += v / 12;
    for (int m = 0; m < 2; ++m)
        for (int k = 0; k < 12; ++k)
        {
            const double* t = m ? minor : major;
            double xy = 0, tt = 0;
            for (int i = 0; i < 12; ++i) { const double y = t[i] - (m ? 3.71 : 3.48); xy += (c[size_t ((i + k) % 12)] - mean) * y; tt += y * y; }
            const double v = xy / std::sqrt (tt);
            if (v > top) { top = v; best = { k, m == 1 }; }
        }
    // Fifths and fourths find the tonic. For the mode the third, sixth and seventh count, without the overtones that
    // tonic and fifth put there themselves: their fifth partial makes every open fifth look like major.
    auto at = [&] (int i) { return c[size_t ((best.pc + i) % 12)]; };
    best.minor = at (3) + at (8) + at (10) > at (4) - 0.2 * at (0) + at (9) + at (11) - 0.2 * at (7);
    return best;
}
} // namespace song
