#include "Dsp.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <mutex>
#include <numeric>
#include <thread>

namespace song
{
static constexpr double kPi = 3.14159265358979323846;

Mono Stereo::mono() const
{
    Mono m (l.size());
    for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (l[i] + r[i]);
    return m;
}

void parallel (int n, const std::function<void (int)>& f)
{
    const int workers = std::min (n, std::clamp (int (std::thread::hardware_concurrency()), 1, 16));
    std::atomic<int> next { 0 };
    std::exception_ptr error;
    std::mutex m;
    auto run = [&]
    {
        try { for (int i; (i = next++) < n;) f (i); }
        catch (...) { next = n; const std::lock_guard<std::mutex> g (m); if (! error) error = std::current_exception(); }
    };
    std::vector<std::thread> t;
    for (int i = 1; i < workers; ++i) t.emplace_back (run);
    run();
    for (auto& x : t) x.join();
    if (error) std::rethrow_exception (error);
}

// In blocks: starting a thread per frame would cost more than the work.
static void inBlocks (int n, const std::function<void (int, int)>& f)
{
    constexpr int block = 64;
    parallel ((n + block - 1) / block, [&] (int b) { f (b * block, std::min (n, (b + 1) * block)); });
}

std::vector<float> hann (int size)
{
    std::vector<float> w ((size_t) size);
    for (int i = 0; i < size; ++i) w[(size_t) i] = float (0.5 - 0.5 * std::cos (2.0 * kPi * i / size));
    return w;
}

static int orderOf (int size) { int o = 0; while ((1 << o) < size) ++o; return o; }

Spec stft (const Mono& x, int size, int hop)
{
    const int bins = size / 2 + 1, half = size / 2, len = int (x.size());
    if (len == 0) return Spec (bins, 0);
    Spec s (bins, 1 + len / hop);
    const auto w = hann (size);
    auto sample = [&] (int i)
    {
        if (len == 1) return x[0];
        const int period = 2 * (len - 1);
        i = ((i % period) + period) % period;
        return x[size_t (i < len ? i : period - i)];
    };
    inBlocks (s.frames, [&] (int from, int to)
    {
        juce::dsp::FFT fft (orderOf (size));
        std::vector<float> b (size_t (size) * 2);
        for (int f = from; f < to; ++f)
        {
            const int start = f * hop - half;
            std::fill (b.begin(), b.end(), 0.0f);
            if (start >= 0 && start + size <= len)
                for (int i = 0; i < size; ++i) b[(size_t) i] = x[size_t (start + i)] * w[(size_t) i];
            else
                for (int i = 0; i < size; ++i) b[(size_t) i] = sample (start + i) * w[(size_t) i];
            fft.performRealOnlyForwardTransform (b.data(), true);
            std::memcpy (static_cast<void*> (s.at (f)), b.data(), size_t (bins) * sizeof (std::complex<float>));
        }
    });
    return s;
}

Mono istft (const Spec& s, int size, int hop, size_t length)
{
    const auto w = hann (size);
    const int half = size / 2, block = 64;
    const size_t total = size_t (s.frames) * size_t (hop) + size_t (size);
    Mono out (total), norm (total);
    std::mutex m;
    parallel ((s.frames + block - 1) / block, [&] (int k)
    {
        const int from = k * block, to = std::min (s.frames, from + block);
        juce::dsp::FFT fft (orderOf (size));
        std::vector<float> b (size_t (size) * 2);
        Mono part (size_t ((to - from) * hop + size)), pn (part.size());
        for (int f = from; f < to; ++f)
        {
            std::fill (b.begin(), b.end(), 0.0f);
            std::memcpy (b.data(), s.at (f), size_t (s.bins) * sizeof (std::complex<float>));
            fft.performRealOnlyInverseTransform (b.data());
            const auto at = size_t ((f - from) * hop);
            for (size_t i = 0; i < size_t (size); ++i) { part[at + i] += b[i] * w[i]; pn[at + i] += w[i] * w[i]; }
        }
        const std::lock_guard<std::mutex> g (m);
        const auto at = size_t (from) * size_t (hop);
        for (size_t i = 0; i < part.size() && at + i < total; ++i) { out[at + i] += part[i]; norm[at + i] += pn[i]; }
    });
    Mono y (length);
    for (size_t i = 0; i < length && i + size_t (half) < total; ++i)
        if (const float n = norm[i + size_t (half)]; n > 1e-6f) y[i] = out[i + size_t (half)] / n;
    return y;
}

Mono spectrum (const float* x, size_t n, int size)
{
    juce::dsp::FFT fft (orderOf (size));
    std::vector<float> b (size_t (size) * 2);
    n = std::min (n, size_t (size));
    for (size_t i = 0; i < n; ++i) b[i] = x[i] * float (0.5 - 0.5 * std::cos (2.0 * kPi * double (i) / double (n)));
    fft.performRealOnlyForwardTransform (b.data(), true);
    Mono m (size_t (size / 2 + 1));
    for (size_t i = 0; i < m.size(); ++i) m[i] = std::hypot (b[2 * i], b[2 * i + 1]);
    return m;
}

Mono resample (const Mono& x, double from, double to)
{
    if (from == to || x.empty()) return x;
    // Windowed sinc, 24 zero crossings each side of the lower of both rates.
    const double ratio = from / to, cut = std::min (1.0, to / from) * 0.97;
    const auto len = size_t (std::floor (double (x.size()) / ratio));
    const double reach = 24.0 / cut;
    Mono y (len);
    // The kernel from a table, linearly interpolated.
    constexpr int perUnit = 512;
    std::vector<float> table (size_t (std::ceil (reach)) * perUnit + 2);
    for (size_t i = 0; i < table.size(); ++i)
    {
        const double t = double (i) / perUnit;
        const double s = t == 0.0 ? cut : std::sin (kPi * t * cut) / (kPi * t);
        table[i] = t >= reach ? 0.0f : float (s * (0.5 + 0.5 * std::cos (kPi * t / reach)));
    }
    constexpr size_t block = 16384;
    parallel (int ((len + block - 1) / block), [&] (int b)
    {
        for (size_t i = size_t (b) * block, end = std::min (len, i + block); i < end; ++i)
        {
            const double p = double (i) * ratio;
            const auto a = std::max<long long> (0, (long long) std::ceil (p - reach)), z = std::min<long long> ((long long) x.size() - 1, (long long) std::floor (p + reach));
            double sum = 0.0;
            for (auto k = a; k <= z; ++k)
            {
                const double t = std::abs (p - double (k)) * perUnit;
                const auto ti = size_t (t);
                if (ti + 1 >= table.size()) continue;
                sum += double (x[size_t (k)]) * (table[ti] + (table[ti + 1] - table[ti]) * (t - double (ti)));
            }
            y[i] = float (sum);
        }
    });
    return y;
}

void lowpass (Mono& x, double hz, double rate)
{
    for (const double q : { 0.5412, 1.3066 })
    {
        const double w = 2.0 * kPi * hz / rate, al = std::sin (w) / (2.0 * q), c = std::cos (w), a0 = 1.0 + al;
        const double b0 = (1.0 - c) / 2.0 / a0, b1 = (1.0 - c) / a0, a1 = -2.0 * c / a0, a2 = (1.0 - al) / a0;
        double z1 = 0, z2 = 0;
        for (auto& s : x) { const double in = s, y = b0 * in + z1; z1 = b1 * in - a1 * y + z2; z2 = b0 * in - a2 * y; s = float (y); }
    }
}

// ---- Filters ----
static void movingMean (const float* in, float* out, int len, int n)   // edges repeat
{
    const int h = n / 2;
    auto v = [&] (int i) { return in[std::clamp (i, 0, len - 1)]; };
    double sum = 0;
    for (int i = -h; i <= h; ++i) sum += v (i);
    for (int i = 0; i < len; ++i) { out[i] = float (std::max (0.0, sum / n)); sum += double (v (i + h + 1)) - double (v (i - h)); }
}

static void movingMax (const float* in, float* out, int len, int n, float sign)
{
    const int h = n / 2;
    std::vector<int> q ((size_t) len + 1);
    int head = 0, tail = 0;
    for (int i = 0; i < len + h; ++i)
    {
        if (i < len)
        {
            while (tail > head && in[q[(size_t) tail - 1]] * sign <= in[i] * sign) --tail;
            q[(size_t) tail++] = i;
        }
        const int c = i - h;
        if (c < 0) continue;
        while (q[(size_t) head] < c - h) ++head;
        out[c] = in[q[(size_t) head]];
    }
}

template <class F> static void alongTime (Mag& m, F&& f)
{
    if (m.frames == 0) return;
    inBlocks (m.bins, [&] (int from, int to)
    {
        Mono a ((size_t) m.frames), b ((size_t) m.frames);
        for (int k = from; k < to; ++k)
        {
            for (int t = 0; t < m.frames; ++t) a[(size_t) t] = m.at (t)[k];
            f (a.data(), b.data(), m.frames);
            for (int t = 0; t < m.frames; ++t) m.at (t)[k] = b[(size_t) t];
        }
    });
}

void meanTime (Mag& m, int n) { n |= 1; alongTime (m, [n] (const float* a, float* b, int len) { movingMean (a, b, len, n); }); }
void minTime (Mag& m, int n) { n |= 1; alongTime (m, [n] (const float* a, float* b, int len) { movingMax (a, b, len, n, -1.0f); }); }
void maxTime (Mag& m, int n) { n |= 1; alongTime (m, [n] (const float* a, float* b, int len) { movingMax (a, b, len, n, 1.0f); }); }

void meanFreq (Mag& m, int n)
{
    n |= 1;
    inBlocks (m.frames, [&] (int from, int to)
    {
        Mono b ((size_t) m.bins);
        for (int t = from; t < to; ++t) { movingMean (m.at (t), b.data(), m.bins, n); std::copy (b.begin(), b.end(), m.at (t)); }
    });
}

Mag medianFreq (const Mag& m, int n)
{
    n |= 1;
    Mag out (m.bins, m.frames);
    inBlocks (m.frames, [&] (int from, int to)
    {
        const int h = n / 2;
        Mono s ((size_t) n);
        for (int t = from; t < to; ++t)
        {
            const float* in = m.at (t);
            auto v = [&] (int i) { return in[std::clamp (i, 0, m.bins - 1)]; };
            for (int i = 0; i < n; ++i) s[(size_t) i] = v (i - h);
            std::sort (s.begin(), s.end());
            for (int k = 0; k < m.bins; ++k)
            {
                out.at (t)[k] = s[(size_t) h];
                // One value leaves the sorted window, one comes in.
                const float old = v (k - h), now = v (k + h + 1);
                auto i = size_t (std::lower_bound (s.begin(), s.end(), old) - s.begin());
                if (now > old) for (; i + 1 < s.size() && s[i + 1] < now; ++i) s[i] = s[i + 1];
                else for (; i > 0 && s[i - 1] > now; --i) s[i] = s[i - 1];
                s[i] = now;
            }
        }
    });
    return out;
}

float percentile (Mono v, float p)
{
    if (v.empty()) return 0;
    const double at = double (p) / 100.0 * double (v.size() - 1);
    const auto i = size_t (at);
    std::nth_element (v.begin(), v.begin() + long (i), v.end());
    const float a = v[i];
    if (i + 1 >= v.size()) return a;
    const float b = *std::min_element (v.begin() + long (i) + 1, v.end());
    return a + (b - a) * float (at - double (i));
}

double rms (const float* x, size_t n)
{
    double s = 0;
    for (size_t i = 0; i < n; ++i) s += double (x[i]) * x[i];
    return n ? std::sqrt (s / double (n)) : 0.0;
}

std::vector<int> peaks (const Mono& x, float height, int distance)
{
    std::vector<int> c;
    for (int i = 1; i + 1 < int (x.size()); ++i)
        if (x[(size_t) i] >= height && x[(size_t) i] > x[(size_t) i - 1] && x[(size_t) i] >= x[(size_t) i + 1]) c.push_back (i);
    std::vector<size_t> order (c.size());
    std::iota (order.begin(), order.end(), size_t { 0 });
    std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return x[(size_t) c[a]] > x[(size_t) c[b]]; });
    std::vector<char> gone (c.size());
    for (const auto k : order)
    {
        if (gone[k]) continue;
        for (size_t j = k; j-- > 0 && c[k] - c[j] < distance;) gone[j] = 1;
        for (size_t j = k + 1; j < c.size() && c[j] - c[k] < distance; ++j) gone[j] = 1;
    }
    std::vector<int> out;
    for (size_t i = 0; i < c.size(); ++i) if (! gone[i]) out.push_back (c[i]);
    return out;
}

Pitch pitchOf (const float* x, size_t n, double rate, float lowMidi, float highMidi)
{
    auto hz = [] (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); };
    const int longest = int (rate / hz (lowMidi - 0.6)) + 2, shortest = std::max (2, int (rate / hz (highMidi + 0.6)));
    if (n < size_t (longest) * 2) { if (n < size_t (shortest) * 4) return {}; }
    const int top = std::min (longest, int (n / 2));
    std::vector<double> nsdf ((size_t) top + 2);
    for (int lag = std::max (1, shortest - 1); lag <= top; ++lag)
    {
        double ac = 0, e = 1e-12;
        for (size_t i = 0; i + size_t (lag) < n; ++i) { const double a = x[i], b = x[i + size_t (lag)]; ac += a * b; e += a * a + b * b; }
        nsdf[(size_t) lag] = 2.0 * ac / e;
    }
    double best = 0;
    std::vector<int> cand;
    for (int lag = shortest; lag < top; ++lag)
        if (nsdf[(size_t) lag] > 0 && nsdf[(size_t) lag] >= nsdf[(size_t) lag - 1] && nsdf[(size_t) lag] >= nsdf[(size_t) lag + 1]) { cand.push_back (lag); best = std::max (best, nsdf[(size_t) lag]); }
    for (const int lag : cand)
    {
        const double b = nsdf[(size_t) lag];
        if (b < 0.9 * best) continue;               // the first strong one is the note, later ones are octaves below
        const double a = nsdf[(size_t) lag - 1], c = nsdf[(size_t) lag + 1], den = a - 2 * b + c;
        const double exact = lag + (den < 0 ? std::clamp (0.5 * (a - c) / den, -0.5, 0.5) : 0.0);
        return { float (69.0 + 12.0 * std::log2 (rate / exact / 440.0)), float (b) };
    }
    return {};
}
} // namespace song
