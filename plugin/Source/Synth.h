#pragma once
#include "Genes.h"
#include "Sampled.h"
#include <atomic>
#include <bitset>
#include <memory>
#include <vector>
#include <cstdint>

namespace km
{
struct Mapped { float m[NG]; };
Mapped mapGenome (const Genome&);

// Klangerzeugung: 16 Stimmen mit 3 Oszillatoren (der erste auch als aufgenommenes Instrument), Sub,
// Rauschen und Anschlag-Klick, Wellenfalter, mitschwingender Saite, 2 Filtern und Vokalfilter,
// 3 Hüllkurven, 2 LFOs, danach Sättigung, Chorus, Echo, Lautstärke.
// Speicher für Echo, Chorus, Saite und Instrument gibt es erst, wenn ein Klang ihn braucht: setPatch
// meldet den Bedarf, provide() holt ihn außerhalb des Audio-Threads.
class Synth
{
public:
    static constexpr int numVoices = 16;
    void prepare (double sampleRate);
    void provide();                                 // nicht im Audio-Thread
    bool lacking() const { return wants.load (std::memory_order_relaxed) != 0; }
    // Stufenlose Gene gleiten in wenigen Millisekunden auf den neuen Wert, auch in
    // klingenden Noten. Schalter (Oktave, Unison, Filtertyp ...) gelten ab der nächsten Note.
    void setPatch (const Genome&);
    // A snippet instead of the oscillators, null = oscillators. cross 0..1 blends to its crossed version, also in
    // notes that sound already. The caller keeps every body alive until nobody else holds it any more, so that
    // nothing is ever freed on the audio thread.
    void setBody (const std::shared_ptr<const Body>& b, float cross) { if (body != b) body = b; crossTo = cross; }
    void setBend (float semitones) { bend = semitones; }
    void setMod (float x) { mod = x; }              // 0..1: zusätzliches Vibrato
    void setPressure (float x) { pressure = x; }    // 0..1: öffnet Filter 1
    void setSustain (bool on);
    void noteOn (int note, float velocity);
    void noteOff (int note);
    void allNotesOff();
    void render (float* L, float* R, int numSamples);   // addiert nicht, überschreibt
    int activeVoices() const;
    bool silent() const { return idle; }        // nichts klingt mehr, auch kein Echo

private:
    struct Env
    {
        int st = 0; float v = 0, ai = 0, dc = 0, rc = 0, s = 0;
        void set (float A, float D, float S, float R, float rate);
        void on()  { st = 1; }
        void off() { if (st) st = 4; }
        float tick();
    };
    struct Svf
    {
        float g = 0, k = 2, a1 = 0, a2 = 0, a3 = 0, s1[2] {}, s2[2] {};
        float fcNow = -1, resNow = -1;
        void set (float fc, float res, float sr);
        float proc (float x, int ch, int type);
    };
    struct Voice
    {
        bool active = false, held = false; int note = 0; float vel = 0; uint64_t age = 0;
        Mapped p {};
        float ph1[7] {}, ph2 = 0, ph3 = 0, phs = 0;
        float inc1[7] {}, inc2 = 0, inc3 = 0, incs = 0, fmIdx = 0;
        float w1 = 0, w2 = 0, w3 = 0;
        float uL[7] {}, uR[7] {}, uNorm = 1;
        float pitch = 60, l1ph = 0, l2ph = 0, l1v = 0, l2v = 0, sh1 = 0, sh2 = 0;
        float ampMod = 1, panL = 1, panR = 1, velGain = 1, nlp = 0;
        int ctr = 0; uint32_t rng = 1;
        Env amp, fenv, menv; Svf f1, f1b, f2;
        float drift[3] {}, driftFix[3] {};
        std::shared_ptr<const Body> body;       // of the note, stays when the synth gets another one
        double pos = 0, inc = 0;                // place in the snippet
        float shift = 0;                        // semitones it is moved
        std::bitset<128> keys;                  // a chord snippet: the keys that hold it
        int age16 = 0;                          // control steps since the start
        bool inst = false, mono = true;         // body is an instrument in place of osc 1; both channels are the same
        float spread = -1, detune = -1;         // what uL, uR and uRatio were computed for
        float uRatio[7] {};
        float click = 0, clickFall = 0, clickLp = 0;
        float foldX[2] {}, driveX[2] {}, driveF[2] {}, top[2][2] {};
        int strPos = 0;                         // the string: a delay as long as one period, fed back
        float strLen = 100, strBack = 0, strCut = 1, strLp = 0, strIn = 1, strBow = 1;
        Svf vowel[3];
    };

    void control (Voice&);
    void renderVoices (float* L, float* R, int n);
    void renderFx (float* L, float* R, int n);
    void setEnvs (Voice&);
    void start (int note, float velocity, const std::bitset<128>& keys);
    void need();
    void startChord();                          // the notes that came together play a chord snippet once
    void glide();                               // ein Schritt Richtung Zielpatch
    void snap();                                // Zielpatch sofort übernehmen
    float lfoShape (int shape, float ph, float& sh, uint32_t& rng, bool wrapped);
    float randf (uint32_t& s) { s = s * 1664525u + 1013904223u; return (float) (s >> 8) / 16777216.0f; }

    double sr = 44100;
    Genome tgt = initGenome(), now = initGenome();
    Mapped cur {};
    bool moving = false;
    float bend = 0, mod = 0, pressure = 0, vibPh = 0, vib = 0;
    bool sustain = false, idle = true;
    int quiet = 0;                              // stille Samples am Stück
    Voice voices[numVoices];
    uint64_t counter = 0;
    std::shared_ptr<const Body> body;           // a snippet
    std::shared_ptr<const Body> inst;           // the instrument of gene INS
    int instNo = 0;
    float crossTo = 0, crossNow = 0;
    std::bitset<128> waiting;                   // keys of a chord that is just being struck
    float waitingVel = 0;
    float lastPitch = -1;

    // Effekte
    enum Need { wantEcho = 1, wantChorus = 2, wantString = 4, wantInstrument = 8 };
    std::atomic<int> wants { 0 };
    std::atomic<int> wantedInst { 0 };
    struct Lazy                                 // written once by provide(), freed only in prepare()
    {
        std::unique_ptr<float[]> own; std::atomic<float*> now { nullptr }; int size = 0;
        float* get() const { return now.load (std::memory_order_acquire); }
        void drop (int n) { now.store (nullptr); own.reset(); size = n; }
        void fetch (int times) { if (get() == nullptr) { own = std::make_unique<float[]> ((size_t) size * (size_t) times); now.store (own.get(), std::memory_order_release); } }
    };
    Lazy chMem, echoMem, strMem;                // both channels or all voices in one piece
    bool echoFresh = true;
    float outX[2] {}, outF[2] {};
    int chPos = 0, echoPos = 0;
    float chPh = 0, echoTime = 0, echoLp[2] {};
};
} // namespace km
