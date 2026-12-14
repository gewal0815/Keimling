// Small built-in synth so Keimling makes sound on its own. Each layer has its
// own timbre (MIDI channel 1 = bass, 2 = pad, 3 = arp). The same notes also go
// to the MIDI output, so any other instrument can play them instead.
// [ANNAHME] Sound design is a placeholder: saw/square/triangle + low-pass + ADSR.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <cmath>

namespace keimling {

// Set by the processor once per block from the current stage.
struct VoiceParams {
    std::atomic<float> attackMs{10.0f};
    std::atomic<float> releaseMs{300.0f};
    std::atomic<float> brightness{0.5f};
};

class KeimlingSound : public juce::SynthesiserSound {
public:
    bool appliesToNote(int) override { return true; }
    bool appliesToChannel(int) override { return true; }
};

class KeimlingVoice : public juce::SynthesiserVoice {
public:
    explicit KeimlingVoice(const VoiceParams& p) : params_(p) {}

    bool canPlaySound(juce::SynthesiserSound* s) override { return dynamic_cast<KeimlingSound*>(s) != nullptr; }

    void startNote(int note, float velocity, juce::SynthesiserSound*, int) override {
        layer_ = isPlayingChannel(1) ? 0 : isPlayingChannel(3) ? 2 : 1;
        const double freq = juce::MidiMessage::getMidiNoteInHertz(note);
        const double sr = getSampleRate();
        inc_ = freq / sr;
        inc2_ = inc_ * 1.0035;  // slight detune for the pad
        phase_ = 0.0;
        phase2_ = 0.37;
        gain_ = velocity * (layer_ == 0 ? 0.55f : layer_ == 1 ? 0.16f : 0.22f);

        const float bright = params_.brightness.load();
        // [ANNAHME] Brightness 0..1 -> cutoff 300 Hz .. 12 kHz, tracks the note a little.
        double cutoff = 300.0 * std::pow(40.0, double(bright)) * std::pow(freq / 261.6, 0.3);
        if (layer_ == 0) cutoff *= 0.5;
        setCutoff(juce::jlimit(40.0, sr * 0.45, cutoff));
        ic1_ = ic2_ = 0.0;

        juce::ADSR::Parameters a;
        const float att = params_.attackMs.load() / 1000.0f;
        const float rel = params_.releaseMs.load() / 1000.0f;
        if (layer_ == 0) { a = {0.003f, 0.25f, 0.7f, std::min(rel, 0.25f)}; }
        else if (layer_ == 1) { a = {std::max(att, 0.01f), 0.5f, 0.8f, std::max(rel, 0.05f)}; }
        else { a = {0.002f, 0.18f, 0.35f, std::min(std::max(rel * 0.5f, 0.03f), 0.6f)}; }
        adsr_.setSampleRate(sr);
        adsr_.setParameters(a);
        adsr_.noteOn();
    }

    void stopNote(float, bool allowTailOff) override {
        if (allowTailOff) {
            adsr_.noteOff();
        } else {
            adsr_.reset();
            clearCurrentNote();
        }
    }

    void pitchWheelMoved(int) override {}
    void controllerMoved(int, int) override {}

    void renderNextBlock(juce::AudioBuffer<float>& out, int start, int num) override {
        if (!isVoiceActive()) return;
        const int chans = out.getNumChannels();
        for (int i = 0; i < num; ++i) {
            double osc = 0.0;
            switch (layer_) {
                case 0:  // bass: saw + sine sub
                    osc = 0.6 * saw(phase_, inc_) + 0.5 * std::sin(phase_ * juce::MathConstants<double>::twoPi);
                    break;
                case 1:  // pad: two detuned saws
                    osc = 0.5 * (saw(phase_, inc_) + saw(phase2_, inc2_));
                    break;
                default:  // arp: square-ish triangle blend
                    osc = 0.6 * triangle(phase_) + 0.4 * square(phase_, inc_);
                    break;
            }
            phase_ += inc_;
            if (phase_ >= 1.0) phase_ -= 1.0;
            phase2_ += inc2_;
            if (phase2_ >= 1.0) phase2_ -= 1.0;

            const float s = float(lowpass(osc)) * gain_ * adsr_.getNextSample();
            for (int c = 0; c < chans; ++c) out.addSample(c, start + i, s);

            if (!adsr_.isActive()) {
                clearCurrentNote();
                break;
            }
        }
    }

private:
    // PolyBLEP keeps the saw/square from aliasing too much.
    static double blep(double t, double dt) {
        if (t < dt) { t /= dt; return t + t - t * t - 1.0; }
        if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
        return 0.0;
    }
    static double saw(double p, double dt) { return 2.0 * p - 1.0 - blep(p, dt); }
    static double square(double p, double dt) {
        double v = p < 0.5 ? 1.0 : -1.0;
        v += blep(p, dt);
        double q = p + 0.5;
        if (q >= 1.0) q -= 1.0;
        return v - blep(q, dt);
    }
    static double triangle(double p) { return 4.0 * std::abs(p - 0.5) - 1.0; }

    // TPT state-variable low-pass (Zavalishin), stable at any cutoff.
    void setCutoff(double hz) {
        const double g = std::tan(juce::MathConstants<double>::pi * hz / getSampleRate());
        const double k = 1.2;  // mild resonance
        a1_ = 1.0 / (1.0 + g * (g + k));
        a2_ = g * a1_;
        a3_ = g * a2_;
    }
    double lowpass(double x) {
        const double v3 = x - ic2_;
        const double v1 = a1_ * ic1_ + a2_ * v3;
        const double v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
        ic1_ = 2.0 * v1 - ic1_;
        ic2_ = 2.0 * v2 - ic2_;
        return v2;
    }

    const VoiceParams& params_;
    juce::ADSR adsr_;
    int layer_ = 1;
    double phase_ = 0.0, phase2_ = 0.0, inc_ = 0.0, inc2_ = 0.0;
    float gain_ = 0.0f;
    double a1_ = 1.0, a2_ = 0.0, a3_ = 0.0, ic1_ = 0.0, ic2_ = 0.0;
};

}  // namespace keimling
