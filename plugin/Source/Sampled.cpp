#include "Sampled.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace km
{
float Body::shiftFor (int note) const
{
    if (! tonal) return 0;
    const float fine = std::round (root) - root;        // a recording is seldom exactly in tune
    float d = float (note) - std::round (root);
    if (d > reach) d -= 12 * std::ceil ((d - reach) / 12);
    if (d < -reach) d += 12 * std::ceil ((-reach - d) / 12);
    return d + fine;
}

const std::shared_ptr<const Body>* Body::zoneFor (int note) const
{
    const std::shared_ptr<const Body>* best = nullptr;
    for (const auto& z : zones)
        if (best == nullptr || std::abs (z->root - (float) note) < std::abs ((*best)->root - (float) note)) best = &z;
    return best;
}

float Body::shiftFor (unsigned pcs, int lowest) const
{
    if (! tonal) return 0;
    if ((pcs & (pcs - 1)) == 0) return shiftFor (lowest);
    float best = -1e9f;
    int shift = 0;
    for (int k = -6; k <= 5; ++k)
    {
        float v = -0.02f * float (std::abs (k));
        for (int i = 0; i < 12; ++i) v += chroma[(size_t) i] * ((pcs >> ((i + k + 12) % 12)) & 1u ? 1.0f : -0.45f);
        if (v > best) { best = v; shift = k; }
    }
    return float (shift);
}

Genome sampledPatch (const Genome& g)
{
    static const Genome init = initGenome();
    struct Rule { int gene; float at, k, lo, hi; };     // value at the start, how much of a change counts, limits
    static constexpr Rule rules[] = {
        { F1C, 1.0f, 0.75f, 0.5f, 1.0f }, { F1R, 0.0f, 0.6f, 0.0f, 0.6f }, { F1D, 0.0f, 0.45f, 0.0f, 0.5f }, { F1K, 0.0f, 0.0f, 0.0f, 0.0f },
        { AA, 0.0f, 0.4f, 0.0f, 0.45f }, { AD, 0.45f, 0.6f, 0.2f, 1.0f }, { AS, 1.0f, 0.8f, 0.25f, 1.0f }, { AR, 0.28f, 0.5f, 0.12f, 0.8f },
        { L1P, 0.0f, 0.3f, 0.0f, 0.3f }, { L1C, 0.0f, 0.6f, 0.0f, 0.5f }, { L1A, 0.0f, 0.6f, 0.0f, 0.55f }, { L2N, 0.0f, 0.6f, 0.0f, 0.7f },
        { GL, 0.0f, 0.3f, 0.0f, 0.2f }, { DR, 0.0f, 0.4f, 0.0f, 0.4f }, { CH, 0.0f, 0.7f, 0.0f, 0.8f }, { EM, 0.0f, 0.6f, 0.0f, 0.5f },
        { EF, 0.4f, 0.8f, 0.0f, 0.7f }, { DFT, 0.0f, 0.4f, 0.0f, 0.4f }, { VF, 0.0f, 0.5f, 0.0f, 0.5f }, { VO, 0.7f, 1.0f, 0.0f, 1.0f } };
    Genome out = g;
    for (const auto& r : rules)
        out[(size_t) r.gene] = std::clamp (r.at + r.k * (g[(size_t) r.gene] - init[(size_t) r.gene]), r.lo, r.hi);
    // A low-pass keeps the body of a snippet, other filter types would hollow it out.
    out[F1T] = 0;
    out[F2M] = 0;
    out[MP] = init[MP];
    out[F1E] = init[F1E];
    out[FS] = 0;
    // Once the filter moves, it needs room to move.
    if (out[L1C] > 0.05f) out[F1C] = std::min (out[F1C], 0.85f);
    return out;
}
} // namespace km
