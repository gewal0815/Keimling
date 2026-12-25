#include "Grow.h"
#include "Synth.h"

#include <thread>

namespace km
{
const char* traitName (int t)
{
    static const char* const n[] = { "brightness", "warmth", "soft_attack", "length", "motion", "grit", "stereo_width", "air", "metallic", "space" };
    return n[std::clamp (t, 0, numTraits - 1)];
}
int layerNote (int layer) { return layer == 0 ? 41 : layer == 1 ? 62 : 76; }

float layerLevel (int layer) { return layer == 0 ? -20.9f : layer == 1 ? -22.5f : -21.9f; }

Character characterOf (int layer, const Genome& dna, const keimling::Seed& s, juce::uint32 dice)
{
    keimling::Rng r (dice * 0x9E3779B1ull + (juce::uint32) layer * 13u + 5u);
    auto g = [&] (int i) { return std::clamp (dna[(size_t) i], 0.0f, 1.0f); };
    const Character plant {
        0.7f * g (F1C) + 0.3f * g (O1W), 1.0f - 0.7f * g (F1C) - 0.3f * g (F1R), std::min (1.0f, 2.0f * g (AA)), 0.5f * g (AS) + 0.5f * g (AR),
        std::min (1.0f, g (L1C) + g (L2W) * 0.7f + g (L2N) * 0.3f), std::min (1.0f, g (DR) + 0.6f * g (F1D) + 0.3f * g (F1R)),
        0.5f * g (SP) + 0.5f * g (CH), 1.5f * g (NL), g (FM), g (EM) };
    Character set;   // what the settings of the seed ask for, below 0 = nothing
    set.fill (-1.0f);
    const auto& st = s.stage (s.currentStage);
    set[Bright] = 0.8f * st.brightness + 0.2f * st.velocity;
    if (layer == 1)
    {
        const int rhythm = keimling::detail::geneIndex (s.genome[keimling::gene::PadRhythm], 7);
        const bool held = rhythm == 3 || rhythm == 4;   // whole and half notes
        set[Soft] = held ? 0.75f : 0.15f;
        set[Long] = held ? 0.8f : 0.35f;
    }
    if (layer == 2) { set[Soft] = 0.1f; set[Long] = 0.15f + 0.6f * s.genome[keimling::gene::ArpGate]; }
    if (layer == 0) set[Soft] = 0.15f;
    Character c;
    for (size_t t = 0; t < c.size(); ++t)
    {
        const float thrown = (float) r.uniform();
        c[t] = set[t] < 0.0f ? 0.35f * plant[t] + 0.65f * thrown : 0.25f * plant[t] + 0.3f * set[t] + 0.45f * thrown;
        c[t] = std::clamp (0.5f + 1.35f * (c[t] - 0.5f), 0.0f, 1.0f);   // mixing pulls to the middle, this gives the range back
    }
    c[Metal] = r.chance (0.35) ? c[Metal] : 0.3f * c[Metal];
    c[Air] *= 0.7f;
    return c;
}

// Kept as they were grown, not as a difference: pitch, switches and level.
static bool absolute (int gene)
{
    switch (gene)
    {
        case O1F: case O2F: case O3F: case O1D: case MP: case L1P: case GL: case FM: case MF: case VO: return true;
        default: return geneDefs()[(size_t) gene].map == Map::Step;
    }
}

Genome grow (int layer, const Genome& dna, const Character& c, juce::uint32 dice)
{
    keimling::Rng r (dice * 2654435761ull + (juce::uint32) layer * 97u + 1u);
    const auto& d = geneDefs();
    Genome g = initGenome();
    auto in = [&] (float lo, float hi) { return lo + (hi - lo) * (float) r.uniform(); };
    auto put = [&] (int i, float real) { g[(size_t) i] = unmapGene (d[(size_t) i], real); };
    auto own = [&] (int i, float share) { g[(size_t) i] += (dna[(size_t) i] - g[(size_t) i]) * share; };
    const bool bass = layer == 0, pad = layer == 1, arp = layer == 2;

    // ---- What makes the tone: the wave shapes come half from the DNA, the build is thrown ----
    const float edge = std::clamp (0.15f + 0.55f * c[Bright] + 0.3f * c[Grit] - 0.25f * c[Warm], 0.0f, 1.0f);
    for (const int w : { O1W, O2W, O3W }) { put (w, std::clamp (3.0f * edge + in (-1.1f, 1.1f), 0.0f, 3.0f)); own (w, 0.45f); }
    const int build = c[Metal] > 0.55f ? (r.chance (0.35) ? 5 : 0) : r.range (0, bass ? 6 : 8);   // FM, stack, pair, sub, thick, string, folded, voice, recorded
    put (O1L, in (0.65f, 0.95f));
    put (O1O, bass ? -1.0f : arp && r.chance (0.3) ? 1.0f : 0.0f);
    const float o1 = bass ? -1.0f : mapGene (d[O1O], g[O1O]);
    if (build == 0)
    {
        put (O1W, in (0.0f, 0.5f));
        put (O2W, in (0.0f, 0.4f));
        put (O2O, o1 + (float) r.range (0, 2));
        put (O2L, r.chance (0.5) ? 0.0f : in (0.05f, 0.25f));
        put (FM, in (0.15f, 0.5f) + 0.9f * c[Metal]);
        put (MF, in (0.05f, 0.2f) + 0.25f * c[Metal]);
        put (MD, in (0.08f, 0.5f) + 1.2f * c[Long]);
    }
    else if (build == 1)
    {
        put (O2O, o1 + 1.0f); put (O2L, in (0.2f, 0.6f)); put (O2F, in (-7.0f, 7.0f));
        put (O3O, o1 + (float) (bass ? 0 : r.range (-1, 2))); put (O3L, in (0.1f, 0.45f)); put (O3F, in (-5.0f, 5.0f));
    }
    else if (build == 2)
    {
        put (O2O, o1); put (O2F, in (4.0f, 11.0f)); put (O2L, in (0.4f, 0.8f));
        if (! bass && r.chance (0.35)) { put (O3O, o1); put (O3S, 7.0f); put (O3L, in (0.12f, 0.3f)); }
    }
    else if (build == 3)
    {
        put (SUB, in (0.2f, bass ? 0.7f : 0.3f)); put (O2O, o1 + 1.0f); put (O2L, in (0.0f, 0.35f));
    }
    else
    {
        put (O1U, (float) r.range (3, bass ? 4 : 7)); put (O1D, in (7.0f, bass ? 14.0f : 25.0f));
        put (O2O, o1 + (bass ? 0.0f : 1.0f)); put (O2L, in (0.0f, 0.3f));
    }
    // Builds of the newer core. 4 goes on as the thick one above.
    if (build == 5)         // a struck or bowed string
    {
        const bool bowed = pad || c[Soft] > 0.6f;
        put (O1L, bowed ? in (0.35f, 0.6f) : in (0.0f, 0.3f)); put (O2L, 0.0f);
        put (CK, bowed ? in (0.0f, 0.3f) : in (0.6f, 1.0f));
        put (RS, in (0.65f, 0.95f)); put (RD, 0.3f + 3.5f * c[Long]); put (RB, 0.25f + 0.7f * c[Bright]);
    }
    else if (build == 6)    // folded, many partials from a soft wave
    {
        put (O1W, in (0.0f, 1.2f)); put (O2O, o1); put (O2F, in (3.0f, 8.0f)); put (O2L, in (0.1f, 0.5f));
        put (FO, in (0.12f, 0.3f) + 0.3f * c[Grit]);
    }
    else if (build == 7)    // a voice that sings vowels
    {
        put (O1W, in (1.9f, 2.6f)); put (O1U, (float) r.range (1, pad ? 5 : 3)); put (O1D, in (6.0f, 16.0f)); put (O2L, 0.0f);
        put (VW, in (0.55f, 0.9f)); put (VV, in (0.0f, 4.0f));
    }
    else if (build == 8)    // a recorded instrument with a synth under it
    {
        // Pads take the ones that hold, the others those that are struck.
        static constexpr int held[] = { 9, 10, 11, 14 }, hit[] = { 1, 2, 3, 4, 5, 7, 8, 12 };
        put (INS, (float) (pad ? held[r.range (0, 3)] : hit[r.range (0, 7)]));
        put (O2O, o1 + (float) r.range (0, 1)); put (O2L, in (0.0f, 0.3f)); put (O2F, in (-5.0f, 5.0f));
    }
    else if (r.chance (0.25)) put (PW, in (0.15f, 0.5f));
    if (! bass && build != 5 && r.chance (0.2)) put (CK, in (0.1f, 0.4f));
    if (bass && build != 3) put (SUB, in (0.1f, 0.45f));
    put (NL, 0.18f * c[Air] * c[Air] + (r.chance (0.2) ? in (0.0f, 0.03f) : 0.0f));
    put (NC, 0.3f + 0.6f * c[Bright]);
    put (DFT, in (0.05f, 0.2f) + 0.25f * c[Warm]);

    // ---- Filter ----
    const float cut = (bass ? 190.0f : pad ? 480.0f : 700.0f) * std::pow (2.0f, 4.2f * c[Bright] - 0.7f * c[Warm] + in (-0.5f, 0.5f));
    put (F1C, std::clamp (cut, 120.0f, 14000.0f));
    if (! bass && r.chance (0.12)) { put (F1T, 1.0f); put (F1C, in (450.0f, 1300.0f)); }
    put (F1R, in (0.05f, 0.35f) + 0.35f * c[Grit] * in (0.3f, 1.0f));
    put (F1S, r.chance (0.5) ? 1.0f : 0.0f);
    put (F1K, in (0.3f, 0.8f));
    put (F1E, (pad ? in (0.0f, 1.8f) : in (0.8f, 3.6f)) * (1.0f - 0.45f * c[Soft]));
    if (r.chance (0.25)) { put (F2T, (float) r.range (0, 1)); put (F2C, in (400.0f, 1300.0f)); put (F2M, in (0.15f, 0.5f)); }
    put (F1D, 0.7f * c[Grit] * in (0.5f, 1.0f));

    // ---- Course ----
    const float soft = c[Soft], len = c[Long];
    put (AA, bass ? 0.002f + 0.03f * soft : pad ? 0.01f + 0.75f * soft * soft + 0.12f * soft : 0.001f + 0.05f * soft);
    put (AD, (bass ? 0.18f : pad ? 0.8f : 0.12f) + (pad ? 1.8f : 0.7f) * len * in (0.6f, 1.2f));
    put (AS, std::clamp (pad ? 0.55f + 0.45f * len : bass ? 0.15f + 0.8f * len : 0.65f * len - 0.12f, 0.0f, 1.0f));
    put (AR, pad ? 0.35f + 2.2f * len : (bass ? 0.06f : 0.1f) + 0.7f * len * len);
    put (FA, pad ? 0.02f + 1.2f * soft * in (0.3f, 1.0f) : 0.001f + 0.04f * soft);
    put (FD, (pad ? 0.7f : 0.08f) + (pad ? 2.0f : 0.6f) * len * in (0.5f, 1.2f));
    put (FS, in (0.0f, pad ? 0.6f : 0.35f));
    put (FR, 0.1f + 0.8f * len);
    put (VEL, in (0.45f, 0.8f));
    put (VF, in (0.1f, 0.5f));

    // ---- Motion and room ----
    const float mo = c[Motion];
    put (L1R, pad ? in (0.08f, 0.6f) + 3.0f * mo * mo : in (0.3f, 1.0f) + 6.0f * mo * mo);
    put (L1S, (float) r.range (0, mo > 0.7f ? 4 : 1));
    put (L1C, 1.7f * mo * in (0.4f, 1.0f));
    put (L1A, r.chance (0.3) ? 0.5f * mo : 0.0f);
    put (L1P, r.chance (0.4) && ! bass ? in (0.0f, 9.0f) : 0.0f);
    put (L2R, in (0.05f, 0.5f) + 1.5f * mo);
    put (L2W, 0.6f * mo * in (0.0f, 1.0f));
    put (L2N, bass ? 0.0f : 0.5f * c[Wide] * mo);
    put (SP, bass ? 0.15f * c[Wide] : c[Wide]);
    put (CH, (bass ? 0.2f : 0.65f) * c[Wide] * in (0.3f, 1.0f));
    put (DR, 0.45f * c[Grit] * in (0.3f, 1.0f));
    put (EM, bass ? 0.0f : (arp ? 0.45f : 0.3f) * c[Space]);
    put (ET, (float) std::array { 187, 250, 375, 500 }[(size_t) r.range (0, 3)]);
    put (EF, 0.15f + 0.4f * c[Space]);

    // The plant colours everything that is not pitch.
    for (const int i : { F1R, F1E, F1K, F1D, FS, L1R, L1C, L2R, L2W, DR, CH, NC, VF, VEL }) own (i, 0.3f);

    Genome role = initGenome();
    for (const int i : { INS, PW, FO, CK, RS, VW }) role[(size_t) i] = g[(size_t) i];
    if (build == 5) role[O1L] = g[O1L];
    role[O1O] = g[O1O]; role[AA] = g[AA]; role[F1C] = bass ? g[F1C] : role[F1C];
    if (bass) { role[SUB] = 1.0f; }
    return inTune (role, g);
}

static float taste (const Heard& h, const Character& c, int layer)
{
    // Expected brightness for the layer, half an octave is fine.
    const float want = (layer == 0 ? 130.0f : layer == 1 ? 500.0f : 1000.0f) * std::pow (2.0f, 3.0f * c[Bright]);
    float s = 1.0f - 0.25f * std::min (2.0f, std::max (0.0f, std::abs (std::log2 (std::max (30.0f, h.bright) / want)) - 0.5f));
    s -= h.tune < 0.85f ? 1.5f * (0.85f - h.tune) + 0.3f : 0.0f;
    s -= 0.8f * std::max (0.0f, h.noise - (0.35f + 0.4f * c[Air] + 0.2f * c[Bright]));
    s -= h.level < -32.0f ? 0.05f * (-32.0f - h.level) : 0.0f;
    if (layer == 0) s -= 0.4f * std::max (0.0f, 0.5f - h.low);
    else s -= 0.8f * h.low * (layer == 2 ? 1.0f : 0.4f);
    s -= 0.15f * std::abs (std::min (1.0f, h.movement * 2.0f) - c[Motion]);
    return h.finite ? s : -10.0f;
}

Genome growBest (int layer, const Genome& dna, const Character& c, juce::uint32 dice, const std::vector<Heard>& avoid)
{
    Genome best {};
    float bestScore = -100.0f;
    const int note = layerNote (layer);
    for (juce::uint32 k = 0; k < (layer == 1 ? 6u : 8u); ++k)
    {
        Genome g = grow (layer, dna, c, dice + k * 7919u);
        const auto h = listen (g, note, layer == 1 ? 1.4f : 0.7f);
        float s = taste (h, c, layer);
        for (const auto& a : avoid) s -= 0.6f * std::max (0.0f, 0.6f - distance (h, a));
        if (s <= bestScore) continue;
        bestScore = s;
        best = g;
        // Common loudness, as for the factory sounds
        best[VO] = std::clamp (g[VO] * std::pow (10.0f, (layerLevel (layer) - h.level) / 40.0f), 0.1f, 1.0f);
    }
    return best;
}

std::array<std::string, 3> growLayers (const Genome& dna, const std::array<Character, 3>& c, juce::uint32 dice, const std::array<Genome, 3>& avoid)
{
    std::array<std::string, 3> out;
    auto one = [&] (int i)
    {
        const auto n = (size_t) i;
        const auto old = listen (avoid[n], layerNote (i), i == 1 ? 1.4f : 0.7f);
        out[n] = grownText (growBest (i, dna, c[n], dice + (juce::uint32) i * 104729u, { old }), dna);
    };
    std::thread a (one, 0), b (one, 2);
    one (1);
    a.join();
    b.join();
    return out;
}

std::string grownText (const Genome& sound, const Genome& dna)
{
    static const char* const hex = "0123456789abcdef";
    std::string s = "dna:";
    for (int i = 0; i < NG; ++i)
    {
        const float v = absolute (i) ? sound[(size_t) i] : 0.5f + 0.5f * (sound[(size_t) i] - dna[(size_t) i]);
        const int b = std::clamp ((int) std::lround (v * 254.0f), 0, 254);
        s += hex[b >> 4];
        s += hex[b & 15];
    }
    return s;
}

Grown parseGrown (const std::string& s)
{
    Grown g;
    if (s.size() < 6 || s.compare (0, 4, "dna:") != 0) return g;
    auto digit = [] (char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    const auto init = initGenome();
    for (size_t i = 0; i < (size_t) NG; ++i)
    {
        g.add[i] = absolute ((int) i) ? init[i] : 0.0f;    // genes that came later stay neutral
        if (4 + 2 * i + 1 >= s.size()) continue;
        const int a = digit (s[4 + 2 * i]), b = digit (s[5 + 2 * i]);
        if (a < 0 || b < 0) return {};
        const float v = std::min (1.0f, (float) (a * 16 + b) / 254.0f);
        g.add[i] = absolute ((int) i) ? v : 2.0f * v - 1.0f;
    }
    g.on = true;
    return g;
}

Genome grownSound (const Grown& g, const Genome& dna)
{
    Genome out;
    for (int i = 0; i < NG; ++i)
        out[(size_t) i] = absolute (i) ? g.add[(size_t) i] : std::clamp (dna[(size_t) i] + g.add[(size_t) i], 0.0f, 1.0f);
    // Quite another DNA may have come in since: it colours the sound, but the layer stays audible and in tune.
    const bool low = mapGene (geneDefs()[O1O], out[O1O]) < 0.0f;
    const int f1 = (int) mapGene (geneDefs()[F1T], out[F1T]), f2 = (int) mapGene (geneDefs()[F2T], out[F2T]);
    auto keep = [&out] (int i, float lo, float hi) { out[(size_t) i] = std::clamp (out[(size_t) i], lo, hi); };
    if (out[RS] < 0.5f) keep (O1L, 0.5f, 1.0f);     // a struck string needs no wave of its own
    keep (FO, 0.0f, 0.65f);
    keep (VW, 0.0f, 0.92f);
    keep (NL, 0.0f, 0.4f);
    keep (F1C, f1 == 2 ? 0.0f : low ? 0.24f : 0.44f, f1 == 0 ? 1.0f : f1 == 1 ? 0.62f : 0.3f);
    keep (F2C, f2 == 2 ? 0.0f : low ? 0.3f : 0.44f, f2 == 0 ? 1.0f : f2 == 1 ? 0.62f : 0.3f);
    keep (F1R, 0.0f, 0.75f);
    keep (F1E, 0.46f, 1.0f);
    keep (AA, 0.0f, 0.45f);
    keep (AD, 0.1f, 1.0f);
    keep (L1A, 0.0f, 0.6f);
    keep (L1C, 0.0f, 0.63f);
    return out;
}
} // namespace km
