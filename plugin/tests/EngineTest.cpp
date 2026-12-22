// Prüft die Klangerzeugung, Äste, Undo/Redo und die Samen-Bibliothek ohne Oberfläche.
#include "Synth.h"
#include "SoundSeed.h"
#include <cstdio>
#include <vector>

using namespace km;
static int fails = 0;
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FEHLER: %s\n", msg); ++fails; } else std::printf ("ok: %s\n", msg); } while (0)

static float renderNote (const Genome& g, int note, float secs, float* peakOut = nullptr, bool* finite = nullptr)
{
    Synth s; s.prepare (48000); s.setPatch (g);
    s.noteOn (note, 0.9f);
    const int n = 256; float L[n], R[n]; double sum = 0; float peak = 0; bool ok = true;
    int blocks = (int) (secs * 48000 / n);
    for (int b = 0; b < blocks; ++b)
    {
        if (b == blocks / 2) s.noteOff (note);
        s.render (L, R, n);
        for (int i = 0; i < n; ++i)
        {
            if (! std::isfinite (L[i]) || ! std::isfinite (R[i])) ok = false;
            sum += L[i] * L[i] + R[i] * R[i];
            peak = std::max (peak, std::max (std::abs (L[i]), std::abs (R[i])));
        }
    }
    if (peakOut) *peakOut = peak;
    if (finite) *finite = ok;
    return (float) std::sqrt (sum / (blocks * n * 2));
}

int main()
{
    float peak; bool fin;
    float rms = renderNote (initGenome(), 60, 1.0f, &peak, &fin);
    std::printf ("Init-Samen: RMS %.4f, Spitze %.3f\n", rms, peak);
    CHECK (rms > 0.01f && fin && peak <= 1.0f, "Init-Samen klingt, endliche Werte, kein Clipping");

    // Viele zufällige Äste durchspielen
    juce::Random r (42);
    int silent = 0, bad = 0, over = 0;
    const int trials = 300;
    for (int k = 0; k < trials; ++k)
    {
        Seed s = makeInitSeed();
        s.branchSeed = (juce::uint32) r.nextInt (1 << 30) + 1;
        auto br = makeBranches (s.branchSeed);
        auto g = patchAt (s.genes, s.locks, br, k % numBranches, r.nextFloat());
        float pk; bool f;
        float rr = renderNote (g, 36 + r.nextInt (48), 0.6f, &pk, &f);
        if (! f) ++bad;
        if (pk > 1.0f) ++over;
        if (rr < 1e-4f) ++silent;
    }
    std::printf ("Zufallsäste: %d stumm, %d ungültig, %d über 0 dBFS von %d\n", silent, bad, over, trials);
    CHECK (bad == 0, "keine NaN/Inf auf zufälligen Ästen");
    CHECK (over == 0, "Ausgang bleibt unter 0 dBFS");
    CHECK (silent < trials / 4, "die meisten Mutationen sind hörbar");

    // Volle Polyphonie
    {
        Synth s; s.prepare (44100); s.setPatch (initGenome());
        for (int nn = 0; nn < 24; ++nn) s.noteOn (40 + nn, 0.8f);
        float L[512], R[512]; s.render (L, R, 512);
        CHECK (s.activeVoices() == Synth::numVoices, "Stimmenklau bei mehr als 16 Noten");
    }

    // Äste: Sperren und Lautstärke-Gen bleiben unverändert
    {
        Seed s = makeInitSeed(); s.locks[F1C] = true;
        auto br = makeBranches (777);
        auto g = patchAt (s.genes, s.locks, br, 3, 1.0f);
        CHECK (g[F1C] == s.genes[F1C], "gesperrtes Gen mutiert nicht");
        CHECK (g[VO] == s.genes[VO], "Lautstärke mutiert nicht");
        bool changed = false; for (int i = 0; i < NG; ++i) if (g[i] != s.genes[i]) changed = true;
        CHECK (changed, "Ast verändert das Erbgut");
        auto br2 = makeBranches (777);
        CHECK (br2[2].d == br[2].d, "Äste sind reproduzierbar");
    }

    // Regler wirken in klingenden Noten, ohne Knackser
    {
        Synth s; s.prepare (48000);
        auto g = initGenome(); g[F1C] = 0.95f; g[O1W] = 0.0f; g[AS] = 1.0f; s.setPatch (g);
        s.noteOn (48, 0.8f);
        std::vector<float> L (48000), R (48000);
        s.render (L.data(), R.data(), 24000);
        auto level = [&] (int a, int n) { double x = 0; for (int i = a; i < a + n; ++i) x += L[(size_t) i] * L[(size_t) i]; return std::sqrt (x / n); };
        const double before = level (16000, 8000);
        float step0 = 0; for (int i = 16000; i < 23999; ++i) step0 = std::max (step0, std::abs (L[(size_t) i + 1] - L[(size_t) i]));
        g[F1C] = 0.05f; g[O1L] = 0.4f; s.setPatch (g);
        s.render (L.data() + 24000, R.data() + 24000, 24000);
        float step1 = 0; for (int i = 23999; i < 47999; ++i) step1 = std::max (step1, std::abs (L[(size_t) i + 1] - L[(size_t) i]));
        std::printf ("Regler in klingender Note: %.4f -> %.4f, größter Sprung %.4f / %.4f\n", before, level (40000, 8000), step0, step1);
        CHECK (level (40000, 8000) < before * 0.5, "Filter schließt in der klingenden Note");
        CHECK (step1 < step0 * 1.5f, "Reglerbewegung knackst nicht");
    }

    // Spielhilfen und Schlafen
    {
        Synth s; s.prepare (48000);
        auto g = initGenome(); g[O1W] = 0.0f; g[F1C] = 1.0f; g[EM] = 0.5f; g[DFT] = 0.0f; g[AR] = 0.05f; s.setPatch (g);
        std::vector<float> L (48000), R (48000);
        auto crossings = [&] { int c = 0; for (int i = 24001; i < 48000; ++i) c += L[(size_t) i - 1] < 0 && L[(size_t) i] >= 0; return c; };
        g[EM] = 0.0f; s.setPatch (g);
        s.noteOn (69, 0.8f); s.render (L.data(), R.data(), 48000);
        const int c0 = crossings();
        s.setBend (12.0f); s.render (L.data(), R.data(), 48000);
        std::printf ("Pitchbend: %d -> %d Schwingungen je halbe Sekunde\n", c0, crossings());
        CHECK (std::abs (c0 - 220) <= 2 && std::abs (crossings() - 440) <= 3, "Pitchbend stimmt");
        s.setSustain (true); s.noteOff (69); s.render (L.data(), R.data(), 48000);
        CHECK (std::abs (L[47000]) + std::abs (L[47020]) > 0.001f, "Haltepedal hält die Note");
        s.setSustain (false);
        for (int i = 0; i < 6; ++i) s.render (L.data(), R.data(), 48000);
        CHECK (s.silent(), "nach dem Ausklingen schläft der Synth");
        s.noteOn (60, 0.8f); s.render (L.data(), R.data(), 48000);
        CHECK (! s.silent() && std::abs (L[20000]) + std::abs (L[20040]) > 0.001f, "und wacht mit der nächsten Note auf");
    }

    // Undo/Redo, 3 Stufen
    {
        History h; Seed cur = makeInitSeed();
        for (int i = 1; i <= 5; ++i) { h.push (cur); cur.genes[O1L] = i * 0.1f; }
        CHECK (h.undoCount() == 3, "Undo hält 3 Stufen");
        h.undo (cur); h.undo (cur); h.undo (cur);
        CHECK (std::abs (cur.genes[O1L] - 0.2f) < 1e-6f, "3x Undo stellt richtig wieder her");
        CHECK (! h.undo (cur), "kein 4. Undo");
        h.redo (cur); h.redo (cur);
        CHECK (std::abs (cur.genes[O1L] - 0.4f) < 1e-6f, "Redo funktioniert");
    }

    // Bibliothek mit UUID
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("keimling-test-lib");
        dir.deleteRecursively();
        SeedLibrary lib (dir);
        Seed s = makeInitSeed(); s.name = "Testsamen"; s.genes[FM] = 0.33f; s.locks[NL] = true;
        CHECK (isValidUuid (s.uuid), "neue UUID ist gültig");
        CHECK (lib.save (s), "Speichern");
        Seed t; CHECK (lib.load (s.uuid, t), "Laden per UUID");
        CHECK (t.name == "Testsamen" && std::abs (t.genes[FM] - 0.33f) < 1e-6f && t.locks[NL], "Inhalt stimmt");
        CHECK (lib.list().size() == 1, "Liste");
        CHECK (! lib.load ("../../etc/passwd", t), "ungültige UUID abgelehnt");
        CHECK (lib.remove (s.uuid) && lib.list().isEmpty(), "Löschen");
        // ältere Datei ohne neue Gene → Grundwerte
        juce::var v = seedToVar (s); v["genes"].getDynamicObject()->removeProperty ("ch");
        Seed u; seedFromVar (v, u);
        CHECK (u.genes[CH] == geneDefs()[CH].init, "fehlendes Gen bekommt Grundwert");
        dir.deleteRecursively();
    }

    std::printf (fails ? "\n%d Fehler\n" : "\nAlle Tests bestanden\n", fails);
    return fails ? 1 : 0;
}
