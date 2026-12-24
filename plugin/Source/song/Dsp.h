// Signal helpers for taking a song apart: spectra, filters along time or frequency, threads.
// Nothing here runs on the audio thread.
#pragma once

#include <complex>
#include <cstddef>
#include <functional>
#include <stdexcept>
#include <vector>

namespace song
{
using Mono = std::vector<float>;
struct Stereo
{
    Mono l, r;
    size_t size() const { return l.size(); }
    Mono mono() const;
};
inline constexpr int kRate = 44100;             // everything is taken apart at this rate

struct Cancelled : std::runtime_error { Cancelled() : std::runtime_error ("cancelled") {} };

// Runs f(0) .. f(n - 1) on several threads. The first exception is passed on.
void parallel (int n, const std::function<void (int)>& f);

// One frame after the other, `bins` values each.
template <class T> struct Frames
{
    int bins = 0, frames = 0;
    std::vector<T> d;
    Frames() = default;
    Frames (int b, int f, T v = {}) : bins (b), frames (f), d (size_t (b) * size_t (f), v) {}
    T* at (int f) { return d.data() + size_t (f) * size_t (bins); }
    const T* at (int f) const { return d.data() + size_t (f) * size_t (bins); }
};
using Spec = Frames<std::complex<float>>;
using Mag = Frames<float>;

// Hann window, centred frames, reflected edges (as librosa and torch do it).
Spec stft (const Mono&, int size, int hop);
Mono istft (const Spec&, int size, int hop, size_t length);
std::vector<float> hann (int size);             // periodic

// Magnitudes of one windowed piece, `size` a power of two (zero-padded).
Mono spectrum (const float* x, size_t n, int size);

Mono resample (const Mono&, double from, double to);
void lowpass (Mono&, double hz, double rate);   // 4th order

// Filters along time for every bin; `n` is made odd.
void meanTime (Mag&, int n);
void minTime (Mag&, int n);
void maxTime (Mag&, int n);
void meanFreq (Mag&, int n);
Mag medianFreq (const Mag&, int n);

float percentile (Mono, float p);               // p 0..100
double rms (const float* x, size_t n);
// Local maxima at least `height` high and `distance` apart, the higher one wins.
std::vector<int> peaks (const Mono&, float height, int distance);

// Pitch of a single note (normalised autocorrelation). clarity 0..1, below 0.5 there is no clear note.
struct Pitch { float midi = 0, clarity = 0; };
Pitch pitchOf (const float* x, size_t n, double rate, float lowMidi, float highMidi);
} // namespace song
