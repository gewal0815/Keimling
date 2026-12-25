#include "Kick.h"
#include "KickSamples.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>

namespace km
{
static void read (const char* data, int size, std::vector<float>& to, double& rate)
{
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (new juce::MemoryInputStream (data, (size_t) size, false), true));
    if (r == nullptr) return;
    juce::AudioBuffer<float> b (1, (int) r->lengthInSamples);
    r->read (&b, 0, b.getNumSamples(), 0, true, false);
    to.assign (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
    rate = r->sampleRate;
}

// The note a kick settles on, from the crossings through zero once the knock is over.
static float noteOf (const std::vector<float>& x, double rate)
{
    const auto from = (size_t) (0.09 * rate);
    double first = -1, last = -1;
    int crossings = 0;
    for (size_t i = from; i + 1 < x.size() && i < (size_t) (0.45 * rate); ++i)
    {
        if (x[i] >= 0.0f || x[i + 1] < 0.0f || x[i + 1] - x[i] < 1.0e-5f) continue;
        const double at = double (i) + double (x[i] / (x[i] - x[i + 1]));
        if (first < 0) first = at; else ++crossings;
        last = at;
    }
    const double f = crossings > 0 ? rate * crossings / (last - first) : 50.0;
    return float (69.0 + 12.0 * std::log2 (juce::jlimit (30.0, 90.0, f) / 440.0));
}

const std::vector<KickSample>& kickSamples()
{
    static const std::vector<KickSample> list = []
    {
        struct File { const char *id, *name, *group; int piece; const char* data; int size; const char* open; int openSize; };
        const File files[] = {
            { "909-klassisch", "909 Klassisch", "909", -1, KickSamples::kick909_klassisch_wav, KickSamples::kick909_klassisch_wavSize, nullptr, 0 },
            { "909-kurz", "909 Kurz", "909", -1, KickSamples::kick909_kurz_wav, KickSamples::kick909_kurz_wavSize, nullptr, 0 },
            { "909-hart", "909 Hart", "909", -1, KickSamples::kick909_hart_wav, KickSamples::kick909_hart_wavSize, nullptr, 0 },
            { "909-lang", "909 Lang", "909", -1, KickSamples::kick909_lang_wav, KickSamples::kick909_lang_wavSize, nullptr, 0 },
            { "808-rund", "808 Rund", "808", -1, KickSamples::kick808_rund_wav, KickSamples::kick808_rund_wavSize, nullptr, 0 },
            { "808-kurz", "808 Kurz", "808", -1, KickSamples::kick808_kurz_wav, KickSamples::kick808_kurz_wavSize, nullptr, 0 },
            { "808-lang", "808 Lang", "808", -1, KickSamples::kick808_lang_wav, KickSamples::kick808_lang_wavSize, nullptr, 0 },
            { "808-tief", "808 Tief", "808", -1, KickSamples::kick808_tief_wav, KickSamples::kick808_tief_wavSize, nullptr, 0 },
            { "hat-909", "909", "909", 0, KickSamples::hat909_zu_wav, KickSamples::hat909_zu_wavSize, KickSamples::hat909_auf_wav, KickSamples::hat909_auf_wavSize },
            { "hat-808", "808", "808", 0, KickSamples::hat808_zu_wav, KickSamples::hat808_zu_wavSize, KickSamples::hat808_auf_wav, KickSamples::hat808_auf_wavSize },
            { "hat-becken", "Becken", "Akustisch", 0, KickSamples::hatbecken_zu_wav, KickSamples::hatbecken_zu_wavSize, KickSamples::hatbecken_auf_wav, KickSamples::hatbecken_auf_wavSize },
            { "shaker-808", "808 Maracas", "808", 1, KickSamples::shaker808_wav, KickSamples::shaker808_wavSize, nullptr, 0 },
            { "shaker-klein", "Kleiner Shaker", "Akustisch", 1, KickSamples::shaker_klein_wav, KickSamples::shaker_klein_wavSize, nullptr, 0 },
            { "shaker-gross", "Großer Shaker", "Akustisch", 1, KickSamples::shaker_gross_wav, KickSamples::shaker_gross_wavSize, nullptr, 0 },
            { "shaker-cabasa", "Cabasa", "Akustisch", 1, KickSamples::shaker_cabasa_wav, KickSamples::shaker_cabasa_wavSize, nullptr, 0 },
            { "clap-909", "909", "909", 2, KickSamples::clap909_wav, KickSamples::clap909_wavSize, nullptr, 0 },
            { "clap-808", "808", "808", 2, KickSamples::clap808_wav, KickSamples::clap808_wavSize, nullptr, 0 },
            { "clap-haende", "Hände", "Akustisch", 2, KickSamples::clap_haende_wav, KickSamples::clap_haende_wavSize, nullptr, 0 },
        };
        std::vector<KickSample> out;
        for (const auto& f : files)
        {
            KickSample s;
            s.id = f.id; s.name = f.name; s.group = f.group; s.piece = f.piece;
            read (f.data, f.size, s.audio, s.rate);
            if (f.open != nullptr) read (f.open, f.openSize, s.open, s.rate);
            if (f.piece < 0) s.note = noteOf (s.audio, s.rate);
            out.push_back (std::move (s));
        }
        return out;
    }();
    return list;
}

const KickSample* kickSample (const std::string& id, int piece)
{
    const KickSample* first = nullptr;
    for (const auto& s : kickSamples())
    {
        if (s.piece != piece) continue;
        if (id == s.id) return &s;
        if (first == nullptr) first = &s;
    }
    return first;
}

float keyShift (const KickSample& s, int keyPc)
{
    float best = 100.0f;
    for (const float target : { float (keyPc), float (keyPc + 7) })
    {
        const float d = std::remainder (target - s.note, 12.0f);
        if (std::abs (d) < std::abs (best)) best = d;
    }
    return best;
}

void KickPlayer::noteOn (float velocity, bool open)
{
    if (sample == nullptr) return;
    const auto& audio = open && ! sample->open.empty() ? sample->open : sample->audio;
    if (audio.size() < 4) return;
    hits[last].fade = juce::jmax (hits[last].fade, 1.0e-6f);
    last ^= 1;
    auto& h = hits[last];
    h = {};
    h.x = &audio;
    h.inc = sample->rate / sr * std::exp2 (double (tune) / 12.0);
    h.gain = 0.75f * velocity;
    h.hold = int (0.03 * sr);
    if (decay < 0.995f) h.fall = float (std::exp (-1.0 / (sr * (0.02 + 0.7 * double (decay) * double (decay)))));
}

void KickPlayer::render (float* L, int n)
{
    juce::FloatVectorOperations::clear (L, n);
    const float step = float (1.0 / (0.004 * sr));
    for (auto& h : hits)
    {
        if (h.x == nullptr) continue;
        const auto& x = *h.x;
        for (int i = 0; i < n; ++i)
        {
            const auto k = size_t (h.pos);
            if (k + 1 >= x.size() || h.fade >= 1.0f || h.env < 1.0e-4f) { h.x = nullptr; break; }
            const float t = float (h.pos - double (k));
            L[i] += (x[k] + t * (x[k + 1] - x[k])) * h.gain * h.env * (1.0f - h.fade);
            h.pos += h.inc;
            if (h.hold > 0) --h.hold; else h.env *= h.fall;
            if (h.fade > 0.0f) h.fade += step;
        }
    }
}
} // namespace km
