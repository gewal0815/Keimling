#pragma once
#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace st
{
inline constexpr int maxFxParams = 10;

struct FxParam
{
    const char* key;
    const char* name;
    float min, max, def;
    const char* unit;       // "dB", "Hz", "ms", "%", "x", ""
    bool log;               // logarithmische Skala am Regler
    const char* choices;    // "A|B|C" für Auswahl, sonst nullptr
};

struct FxType
{
    const char* id;
    const char* name;
    std::vector<FxParam> params;
};

const std::vector<FxType>& fxTypes();
const FxType* findFxType (const std::string& id);

// Eingebauter Effekt. Parameter werden vom Message-Thread atomar gesetzt
// und im Audio-Thread gelesen. process() alloziert nie.
class Fx
{
public:
    virtual ~Fx() = default;
    virtual void prepare (double sampleRate, int maxBlock) = 0;
    virtual void reset() = 0;
    virtual void process (float* L, float* R, int n) = 0;

    const FxType* type = nullptr;
    std::array<std::atomic<float>, maxFxParams> p {};
    std::atomic<bool> bypass { false };
    const float* key = nullptr;  // Sidechain: Pegel der anderen Spur (Betrag je Sample), pro Block gesetzt; nur der Kompressor hört darauf
    double bpm = 120.0;          // für tempo-synchrone Effekte, pro Block gesetzt
    float get (int i) const { return p[(size_t) i].load (std::memory_order_relaxed); }
};

std::unique_ptr<Fx> createFx (const std::string& id);   // nullptr bei unbekannter id
} // namespace st
