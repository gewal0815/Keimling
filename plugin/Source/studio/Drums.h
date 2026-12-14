#pragma once
#include <array>
#include <atomic>
#include <cstdint>

namespace st
{
// Eingebautes Schlagzeug auf GM-Noten (36 Kick, 38 Snare, 39 Clap, 42/44/46 Hi-Hat,
// 41-50 Toms, 37 Rimshot, 49/57 Crash, 51 Ride, 56 Cowbell). Rein synthetisch.
class Drums
{
public:
    enum Param { Tune, Decay, Tone, Punch, Level, NumParams };
    static const char* paramName (int i);
    static float paramDefault (int i);

    void prepare (double sampleRate);
    void noteOn (int note, float vel);
    void allOff();
    void render (float* L, float* R, int n);    // überschreibt
    std::array<std::atomic<float>, NumParams> p {};
    Drums();

private:
    enum Kind { Kick, Snare, Clap, HatC, HatO, Tom, Rim, Crash, Ride, Bell, None };
    struct Voice
    {
        Kind kind = None; float vel = 0, t = 0, ph = 0, ph2 = 0, freq = 0, decay = 0.3f, pan = 0;
        float hp = 0, lpS = 0, bp1 = 0, bp2 = 0; float mph[6] {};
    };
    float noise();
    static constexpr int numVoices = 24;
    Voice v[numVoices];
    double sr = 44100;
    uint32_t rng = 12345;
    int next = 0;
};
} // namespace st
