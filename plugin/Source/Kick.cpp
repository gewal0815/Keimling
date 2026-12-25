#include "Kick.h"
#include "KickSamples.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>

namespace km
{
const std::vector<KickSample>& kickSamples()
{
    static const std::vector<KickSample> list = []
    {
        struct File { const char *id, *name, *group, *data; int size; };
        const File files[] = {
            { "909-klassisch", "909 Klassisch", "909", KickSamples::kick909_klassisch_wav, KickSamples::kick909_klassisch_wavSize },
            { "909-kurz", "909 Kurz", "909", KickSamples::kick909_kurz_wav, KickSamples::kick909_kurz_wavSize },
            { "909-hart", "909 Hart", "909", KickSamples::kick909_hart_wav, KickSamples::kick909_hart_wavSize },
            { "909-lang", "909 Lang", "909", KickSamples::kick909_lang_wav, KickSamples::kick909_lang_wavSize },
            { "808-rund", "808 Rund", "808", KickSamples::kick808_rund_wav, KickSamples::kick808_rund_wavSize },
            { "808-kurz", "808 Kurz", "808", KickSamples::kick808_kurz_wav, KickSamples::kick808_kurz_wavSize },
            { "808-lang", "808 Lang", "808", KickSamples::kick808_lang_wav, KickSamples::kick808_lang_wavSize },
            { "808-tief", "808 Tief", "808", KickSamples::kick808_tief_wav, KickSamples::kick808_tief_wavSize },
        };
        std::vector<KickSample> out;
        juce::WavAudioFormat wav;
        for (const auto& f : files)
        {
            KickSample s { f.id, f.name, f.group, {}, 44100.0 };
            std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (new juce::MemoryInputStream (f.data, (size_t) f.size, false), true));
            if (r != nullptr)
            {
                juce::AudioBuffer<float> b (1, (int) r->lengthInSamples);
                r->read (&b, 0, b.getNumSamples(), 0, true, false);
                s.audio.assign (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
                s.rate = r->sampleRate;
            }
            out.push_back (std::move (s));
        }
        return out;
    }();
    return list;
}

const KickSample* kickSample (const std::string& id)
{
    for (const auto& s : kickSamples()) if (id == s.id) return &s;
    return &kickSamples().front();
}

void KickPlayer::noteOn (float velocity)
{
    if (sample == nullptr || sample->audio.size() < 4) return;
    hits[last].fade = juce::jmax (hits[last].fade, 1.0e-6f);
    last ^= 1;
    auto& h = hits[last];
    h = {};
    h.s = sample;
    h.inc = sample->rate / sr * std::exp2 (double (tune) / 12.0);
    h.gain = 0.75f * velocity;
    h.hold = int (0.03 * sr);
    if (decay < 0.995f) h.fall = float (std::exp (-1.0 / (sr * (0.02 + 0.7 * double (decay) * double (decay)))));
}

void KickPlayer::render (float* L, float* R, int n)
{
    juce::FloatVectorOperations::clear (L, n);
    const float step = float (1.0 / (0.004 * sr));
    for (auto& h : hits)
    {
        if (h.s == nullptr) continue;
        const auto& x = h.s->audio;
        for (int i = 0; i < n; ++i)
        {
            const auto k = size_t (h.pos);
            if (k + 1 >= x.size() || h.fade >= 1.0f || h.env < 1.0e-4f) { h.s = nullptr; break; }
            const float t = float (h.pos - double (k));
            L[i] += (x[k] + t * (x[k + 1] - x[k])) * h.gain * h.env * (1.0f - h.fade);
            h.pos += h.inc;
            if (h.hold > 0) --h.hold; else h.env *= h.fall;
            if (h.fade > 0.0f) h.fade += step;
        }
    }
    juce::FloatVectorOperations::copy (R, L, n);
}
} // namespace km
