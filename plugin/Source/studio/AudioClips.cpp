#include "AudioClips.h"
#include "Engine.h"
#include <algorithm>
#include <cmath>

namespace st
{
juce::File audioDir()
{
    auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Keimling").getChildFile ("Audio");
    d.createDirectory();
    return d;
}

juce::File audioFile (const std::string& name)
{
    // Namen kommen auch aus fremden Projektdateien: nur Dateien direkt im Audio-Ordner
    const juce::String n (name);
    if (n.isEmpty() || n != juce::File::createLegalFileName (n) || n.contains ("..") || ! n.endsWith (".wav")) return {};
    return audioDir().getChildFile (n);
}

static std::string newFileName() { return (juce::Uuid().toDashedString() + ".wav").toStdString(); }
static juce::File peakFile (const std::string& name) { return audioFile (name).withFileExtension ("peaks"); }

static std::unique_ptr<juce::AudioFormatWriter> wavWriter (const juce::File& f, double rate, int channels, bool floats)
{
    if (f == juce::File()) return {};
    auto fs = std::make_unique<juce::FileOutputStream> (f);
    if (! fs->openedOk()) return {};
    std::unique_ptr<juce::OutputStream> os = std::move (fs);
    using O = juce::AudioFormatWriterOptions;
    return juce::WavAudioFormat().createWriterFor (os, O {}.withSampleRate (rate).withNumChannels (channels)
                                                          .withBitsPerSample (floats ? 32 : 24)
                                                          .withSampleFormat (floats ? O::SampleFormat::floatingPoint : O::SampleFormat::integral));
}

// ======================================================================
// Quelle
// ======================================================================
AudioSource::AudioSource (std::string n, std::unique_ptr<juce::AudioFormatReader> r, double er) : name (std::move (n)), reader (std::move (r)) { setRate (er); }
AudioSource::~AudioSource() { for (int i = 0; i < numChunks; ++i) delete table[(size_t) i].load(); }

void AudioSource::setRate (double r)
{
    for (int i = 0; i < numChunks; ++i) delete table[(size_t) i].load();
    engineRate = r;
    frames = (juce::int64) std::ceil ((double) reader->lengthInSamples * r / reader->sampleRate);
    numChunks = (int) ((frames + chunkFrames - 1) / chunkFrames);
    table = std::make_unique<std::atomic<Chunk*>[]> ((size_t) numChunks);
    for (int i = 0; i < numChunks; ++i) table[(size_t) i].store (nullptr);
    used.assign ((size_t) numChunks, 0);
}

bool AudioSource::has (juce::int64 f) const { return f < 0 || f >= frames || table[(size_t) (f / chunkFrames)].load() != nullptr; }

bool AudioSource::add (juce::int64 f, int n, const float* gain, float* L, float* R) const
{
    bool complete = true;
    for (int i = 0; i < n;)
    {
        if (f + i < 0) { i = (int) std::min<juce::int64> (n, -f); continue; }
        if (f + i >= frames) break;
        const auto at = (int) ((f + i) % chunkFrames);
        const int len = std::min (n - i, chunkFrames - at);
        if (const auto* c = table[(size_t) ((f + i) / chunkFrames)].load())
        {
            const float* l = c->l.data() + at; const float* r = c->r.empty() ? l : c->r.data() + at;
            for (int k = 0; k < len; ++k) { L[i + k] += l[k] * gain[i + k]; R[i + k] += r[k] * gain[i + k]; }
        }
        else complete = false;
        i += len;
    }
    return complete;
}

// Ein Stück lesen; bei anderer Samplerate mit gefenstertem Sinc umrechnen
std::unique_ptr<AudioSource::Chunk> AudioSource::load (int index)
{
    auto c = std::make_unique<Chunk>();
    const int ch = std::min (2, (int) reader->numChannels);
    const juce::int64 first = (juce::int64) index * chunkFrames;
    c->l.assign (chunkFrames, 0.0f); if (ch > 1) c->r.assign (chunkFrames, 0.0f);
    float* out[2] = { c->l.data(), ch > 1 ? c->r.data() : nullptr };
    const double step = reader->sampleRate / engineRate;
    if (std::abs (step - 1) < 1e-9) { reader->read (out, ch, first, chunkFrames); return c; }

    constexpr int zeros = 16, res = 512;
    static const std::vector<float> kernel = [] {
        std::vector<float> k ((size_t) (zeros * res + 2), 0.0f);
        for (int i = 0; i <= zeros * res; ++i)
        {
            const double x = (double) i / res, w = juce::MathConstants<double>::pi * x / zeros;
            const double win = 0.42 + 0.5 * std::cos (w) + 0.08 * std::cos (2 * w);
            k[(size_t) i] = (float) (win * (i == 0 ? 1.0 : std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x)));
        }
        return k;
    }();
    const double cut = std::min (1.0, 1.0 / step), reach = zeros / cut;       // beim Herunterrechnen tiefer filtern
    const auto lo = (juce::int64) std::floor ((double) first * step - reach) - 1;
    const auto num = (int) ((juce::int64) std::ceil ((double) (first + chunkFrames) * step + reach) + 1 - lo);
    juce::AudioBuffer<float> in (ch, num);
    reader->read (in.getArrayOfWritePointers(), ch, lo, num);                 // außerhalb der Datei: Stille
    for (int i = 0; i < chunkFrames; ++i)
    {
        const double p = (double) (first + i) * step - (double) lo;
        const int a = std::max (0, (int) std::ceil (p - reach)), b = std::min (num - 1, (int) std::floor (p + reach));
        float sum[2] = { 0, 0 };
        for (int k = a; k <= b; ++k)
        {
            const double x = std::abs (p - k) * cut * res; const auto xi = (size_t) x;
            const float g = kernel[xi] + (kernel[xi + 1] - kernel[xi]) * (float) (x - (double) xi);
            for (int q = 0; q < ch; ++q) sum[q] += in.getReadPointer (q)[k] * g;
        }
        for (int q = 0; q < ch; ++q) out[q][i] = sum[q] * (float) cut;
    }
    return c;
}

// ======================================================================
// Aufnahme
// ======================================================================
Recorder::Recorder (std::string n, std::string t, int ch, double r) : name (std::move (n)), track (std::move (t)), channels (ch), rate (r)
{
    bl.assign ((size_t) fifo.getTotalSize(), 0.0f);
    if (ch > 1) br = bl;
    writer = wavWriter (audioFile (name), rate, ch, false);
}

void Recorder::write (const float* l, const float* r, int n, double b0, double b1)
{
    if (n <= 0) return;
    if (std::abs (b0 - expect) > 1e-6)
    {
        int s1, n1, s2, n2; markFifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 + n2 > 0) markBuf[(size_t) (n1 > 0 ? s1 : s2)] = { count, b0 };
        markFifo.finishedWrite (n1 + n2);
    }
    expect = b1;
    int s1, n1, s2, n2; fifo.prepareToWrite (n, s1, n1, s2, n2);
    if (n1 + n2 < n) lost.store (true);
    auto put = [&] (const float* x, std::vector<float>& d)
    {
        if (x) { std::copy (x, x + n1, d.begin() + s1); std::copy (x + n1, x + n1 + n2, d.begin() + s2); }
        else { std::fill (d.begin() + s1, d.begin() + s1 + n1, 0.0f); std::fill (d.begin() + s2, d.begin() + s2 + n2, 0.0f); }
    };
    put (l, bl); if (channels > 1) put (r, br);
    fifo.finishedWrite (n1 + n2);
    count += n1 + n2;
}

void Recorder::drain()
{
    int s1, n1, s2, n2;
    markFifo.prepareToRead (256, s1, n1, s2, n2);
    for (int i = 0; i < n1; ++i) marks.push_back (markBuf[(size_t) (s1 + i)]);
    for (int i = 0; i < n2; ++i) marks.push_back (markBuf[(size_t) (s2 + i)]);
    markFifo.finishedRead (n1 + n2);
    fifo.prepareToRead (fifo.getNumReady(), s1, n1, s2, n2);
    const int per = std::max (1, (int) (rate / AudioPool::peaksPerSecond));
    auto part = [&] (int s, int n)
    {
        if (n <= 0 || ! writer) return;
        const float* ch[2] = { bl.data() + s, channels > 1 ? br.data() + s : nullptr };
        if (! writer->writeFromFloatArrays (ch, channels, n)) lost.store (true);
        for (int i = 0; i < n; ++i)
        {
            peak = std::max (peak, std::max (std::abs (ch[0][i]), ch[1] ? std::abs (ch[1][i]) : 0.0f));
            if (++peakN == per) { peaks.push_back (peak); peak = 0; peakN = 0; }
        }
        frames += n;
    };
    part (s1, n1); part (s2, n2);
    fifo.finishedRead (n1 + n2);
    if (writer && frames - flushed > (juce::int64) (rate * 5)) { writer->flush(); flushed = frames; }    // nach einem Absturz bleibt die Datei lesbar
}

void Recorder::close() { drain(); writer.reset(); }

// ======================================================================
// Pool
// ======================================================================
AudioPool::AudioPool (Engine& e) : juce::Thread ("Keimling Audio-Dateien"), eng (e) { formats.registerBasicFormats(); }

AudioPool::~AudioPool()
{
    signalThreadShouldExit(); importer.signalThreadShouldExit(); notify(); importer.notify();
    importer.stopThread (10000); stopThread (10000);
}

void AudioPool::setRate (double r)
{
    const std::lock_guard<std::mutex> g (io), l (lock);
    if (r == rate) return;
    rate = r;
    old.clear();
    for (auto& [n, w] : sources) if (auto s = w.lock()) s->setRate (r);
    bytes.store (0);
}

std::shared_ptr<AudioSource> AudioPool::source (const std::string& name)
{
    {
        const std::lock_guard<std::mutex> l (lock);
        if (auto s = sources[name].lock()) return s;
        sources.erase (name);
    }
    const auto f = audioFile (name);
    if (! f.existsAsFile()) return nullptr;
    std::unique_ptr<juce::AudioFormatReader> r (juce::WavAudioFormat().createReaderFor (f.createInputStream().release(), true));
    if (! r || r->lengthInSamples <= 0 || r->sampleRate <= 0 || r->numChannels < 1) return nullptr;
    const std::lock_guard<std::mutex> g (io), l (lock);
    auto s = std::make_shared<AudioSource> (name, std::move (r), rate);
    sources[name] = s;
    return s;
}

std::shared_ptr<const AudioPlan> AudioPool::plan (const Track& t, double bpm)
{
    if (t.inst != Inst::Audio) return nullptr;
    auto p = std::make_shared<AudioPlan>();
    for (auto& c : t.clips)
    {
        if (c.file.empty() || c.mute) continue;
        auto src = source (c.file);
        if (! src) continue;
        AudioRegion n;
        n.start = n.clipStart = n.anchorBeat = c.start; n.end = n.clipEnd = c.start + c.len; n.anchorSec = c.offset;
        n.gain = c.gain; n.fadeIn = c.fadeIn; n.fadeOut = c.fadeOut; n.src = std::move (src);
        // dieser Clip verdeckt, was schon da ist
        std::vector<AudioRegion> next;
        for (auto& r : p->regions)
        {
            if (r.end <= n.start || r.start >= n.end) { next.push_back (r); continue; }
            if (r.start < n.start) { next.push_back (r); next.back().end = n.start; }
            if (r.end > n.end) { next.push_back (r); next.back().start = n.end; }
        }
        next.push_back (std::move (n));
        p->regions = std::move (next);
    }
    if (p->regions.empty()) return nullptr;
    std::sort (p->regions.begin(), p->regions.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    // Geteilte Clips laufen samplegenau weiter, trotz gerundeter Zahlen
    for (size_t i = 1; i < p->regions.size(); ++i)
    {
        auto& a = p->regions[i - 1]; auto& b = p->regions[i];
        if (a.src != b.src || std::abs (a.end - b.start) > 1e-4) continue;
        const double cont = a.anchorSec + (b.anchorBeat - a.anchorBeat) * 60.0 / bpm;
        if (std::abs (cont - b.anchorSec) < 0.0005) { a.end = b.start; b.anchorBeat = a.anchorBeat; b.anchorSec = a.anchorSec; }
    }
    return p;
}

void AudioPool::setPlans (std::vector<std::shared_ptr<const AudioPlan>> p)
{
    p.erase (std::remove (p.begin(), p.end(), nullptr), p.end());
    const bool any = ! p.empty();
    { const std::lock_guard<std::mutex> l (lock); plans = std::move (p); }
    if (any && ! isThreadRunning()) startThread (Priority::high);
    notify();
}

void AudioPool::run()
{
    while (! threadShouldExit())
    {
        std::vector<std::shared_ptr<Recorder>> recs;
        { const std::lock_guard<std::mutex> l (lock); recs = recorders; }
        { const std::lock_guard<std::mutex> g (io); for (auto& r : recs) if (r->ok()) r->drain(); }
        recs.clear();
        const bool more = stream();
        if (! more) { evict(); wait (10); }
    }
}

static juce::int64 nowMs() { return (juce::int64) juce::Time::getMillisecondCounterHiRes(); }

// Das dringendste fehlende Stück laden
bool AudioPool::stream()
{
    std::vector<std::shared_ptr<const AudioPlan>> ps;
    { const std::lock_guard<std::mutex> l (lock); ps = plans; }
    const std::lock_guard<std::mutex> g (io);
    pass = nowMs();
    const double perBeat = 60.0 / std::max (1.0, eng.bpm.load());
    const double seek = eng.seekTo.load(), pos = seek >= 0 ? seek : eng.position.load();
    AudioSource* best = nullptr; int bestChunk = 0; double bestTime = 1e9;
    for (auto& p : ps)
        for (auto& r : p->regions)
        {
            auto want = [&] (double beat, double ahead, double penalty)
            {
                const double a = std::max (r.start, beat - 0.1 / perBeat), b = std::min (r.end, beat + ahead / perBeat);
                if (b <= a) return;
                auto& s = *r.src;
                const double sec = r.anchorSec + (a - r.anchorBeat) * perBeat;
                const auto f0 = (juce::int64) std::floor (sec * s.engineRate) - 4, f1 = f0 + (juce::int64) std::ceil ((b - a) * perBeat * s.engineRate) + 8;
                for (auto k = std::max<juce::int64> (0, f0 / AudioSource::chunkFrames); k < s.numChunks && k * AudioSource::chunkFrames < f1; ++k)
                {
                    s.used[(size_t) k] = pass;
                    if (s.table[(size_t) k].load() != nullptr) continue;
                    const double when = (a - beat) * perBeat + penalty + (double) std::max<juce::int64> (0, k * AudioSource::chunkFrames - f0) / s.engineRate;
                    if (when < bestTime) { bestTime = when; best = &s; bestChunk = (int) k; }
                }
            };
            want (pos, 4.0, 0);
            if (eng.loopOn.load()) want (eng.loopStart.load(), 1.5, 1.0);        // für den Cycle-Sprung
        }
    if (! best) return false;
    best->table[(size_t) bestChunk].store (best->load (bestChunk).release());
    bytes += sizeof (float) * AudioSource::chunkFrames * (size_t) std::min (2, (int) best->reader->numChannels);
    return true;
}

// Stücke entladen, die niemand mehr braucht; freigeben erst, wenn der Audio-Thread sie sicher nicht mehr liest
void AudioPool::evict()
{
    std::vector<std::shared_ptr<AudioSource>> all;
    {
        const std::lock_guard<std::mutex> l (lock);
        for (auto it = sources.begin(); it != sources.end();) { if (auto s = it->second.lock()) { all.push_back (std::move (s)); ++it; } else it = sources.erase (it); }
    }
    const std::lock_guard<std::mutex> g (io);
    size_t sum = 0;
    for (auto& s : all)
        for (int i = 0; i < s->numChunks; ++i)
        {
            auto& t = s->table[(size_t) i];
            if (t.load() == nullptr) continue;
            if (pass - s->used[(size_t) i] > 1000)         // eine Sekunde nicht gebraucht
            {
                std::unique_ptr<AudioSource::Chunk> c (t.exchange (nullptr));
                old.push_back ({ std::move (c), eng.cycleStamp() });
            }
            else sum += sizeof (float) * AudioSource::chunkFrames * (size_t) std::min (2, (int) s->reader->numChannels);
        }
    bytes.store (sum);
    old.erase (std::remove_if (old.begin(), old.end(), [this] (const Old& o) { return eng.released (o.stamp); }), old.end());
}

bool AudioPool::ready (double beat, double bpm)
{
    const std::lock_guard<std::mutex> l (lock);
    const double perBeat = 60.0 / bpm;
    for (auto& p : plans)
        for (auto& r : p->regions)
            if (r.start < beat + 1.0 / perBeat && r.end > beat)
            {
                const auto f = (juce::int64) ((r.anchorSec + (std::max (beat, r.start) - r.anchorBeat) * perBeat) * r.src->rate());
                if (! r.src->has (f) || ! r.src->has (f + (juce::int64) (r.src->rate() * 0.5))) return false;
            }
    return true;
}

// ---------- Aufnahme ----------
std::shared_ptr<Recorder> AudioPool::startRecording (const std::string& track, int channels, double r)
{
    auto rec = std::make_shared<Recorder> (newFileName(), track, channels, r);
    if (! rec->ok()) return nullptr;
    { const std::lock_guard<std::mutex> l (lock); recorders.push_back (rec); }
    if (! isThreadRunning()) startThread (Priority::high);
    return rec;
}

void AudioPool::finish (Recorder& r)
{
    { const std::lock_guard<std::mutex> l (lock); recorders.erase (std::remove_if (recorders.begin(), recorders.end(), [&] (auto& x) { return x.get() == &r; }), recorders.end()); }
    const std::lock_guard<std::mutex> g (io);
    r.close();
    if (r.frames == 0) audioFile (r.name).deleteFile(); else writePeaks (r.name, r.peaks);
}

// ---------- Import und Wellenformen ----------
void AudioPool::writePeaks (const std::string& name, const std::vector<float>& p)
{
    juce::MemoryBlock mb (p.size());
    for (size_t i = 0; i < p.size(); ++i) mb[i] = (char) (uint8_t) juce::jlimit (0, 255, (int) std::lround (255.0f * std::sqrt (std::min (1.0f, p[i]))));
    peakFile (name).replaceWithData (mb.getData(), mb.getSize());
}

juce::MemoryBlock AudioPool::peaks (const std::string& name)
{
    juce::MemoryBlock mb;
    if (! audioFile (name).existsAsFile()) return mb;
    if (peakFile (name).loadFileAsData (mb) && mb.getSize() > 0) return mb;
    const std::lock_guard<std::mutex> l (lock);
    if (std::find (peakJobs.begin(), peakJobs.end(), name) == peakJobs.end())
    {
        peakJobs.push_back (name);
        Job j; j.file = audioFile (name); j.peaksOnly = true; j.name = name;
        jobs.push_back (std::move (j));
        if (! importer.isThreadRunning()) importer.startThread (Priority::low);
        importer.notify();
    }
    return {};
}

void AudioPool::import (const juce::File& f, const juce::String& title, bool deleteAfter, std::function<void (const Imported&)> done)
{
    ++pending;
    const std::lock_guard<std::mutex> l (lock);
    Job j; j.file = f; j.title = title; j.deleteAfter = deleteAfter; j.done = std::move (done);
    jobs.push_back (std::move (j));
    if (! importer.isThreadRunning()) importer.startThread (Priority::normal);
    importer.notify();
}

void AudioPool::Importer::run()
{
    while (! threadShouldExit())
    {
        Job j; bool got = false;
        { const std::lock_guard<std::mutex> l (p.lock); if (! p.jobs.empty()) { j = std::move (p.jobs.front()); p.jobs.pop_front(); got = true; } }
        if (! got) { wait (500); continue; }
        auto r = p.doImport (j);
        if (j.deleteAfter) j.file.deleteFile();
        const std::lock_guard<std::mutex> l (p.lock);
        if (j.peaksOnly) p.peakJobs.erase (std::remove (p.peakJobs.begin(), p.peakJobs.end(), j.name), p.peakJobs.end());
        else p.finished.push_back (std::move (r));
    }
}

AudioPool::Imported AudioPool::doImport (const Job& j)
{
    Imported r; r.title = j.title.toStdString(); r.done = j.done;
    std::unique_ptr<juce::AudioFormatReader> in (formats.createReaderFor (j.file));
    if (! in || in->lengthInSamples <= 0 || in->sampleRate <= 0) { r.error = "Format wird nicht unterstützt"; return r; }
    const int ch = std::min (2, (int) in->numChannels);
    r.name = j.peaksOnly ? j.name : newFileName();
    std::unique_ptr<juce::AudioFormatWriter> out;
    if (! j.peaksOnly)
    {
        out = wavWriter (audioFile (r.name), in->sampleRate, ch, in->usesFloatingPointData);
        if (! out) { r.error = "Datei kann nicht geschrieben werden"; return r; }
    }
    juce::AudioBuffer<float> buf (ch, 65536);
    std::vector<float> pk; float peak = 0; double next = in->sampleRate / peaksPerSecond; juce::int64 n = 0;
    bool ok = true;
    for (juce::int64 pos = 0; pos < in->lengthInSamples && ok; pos += buf.getNumSamples())
    {
        const auto len = (int) std::min<juce::int64> (buf.getNumSamples(), in->lengthInSamples - pos);
        ok = in->read (buf.getArrayOfWritePointers(), ch, pos, len) && ! importer.threadShouldExit();
        if (ok && out) ok = out->writeFromAudioSampleBuffer (buf, 0, len);
        for (int i = 0; i < len; ++i)
        {
            for (int c = 0; c < ch; ++c) peak = std::max (peak, std::abs (buf.getReadPointer (c)[i]));
            if ((double) ++n >= next) { pk.push_back (peak); peak = 0; next += in->sampleRate / peaksPerSecond; }
        }
    }
    pk.push_back (peak);
    out.reset();
    if (! ok) { if (! j.peaksOnly) audioFile (r.name).deleteFile(); r.error = "Datei konnte nicht vollständig gelesen werden"; return r; }
    writePeaks (r.name, pk);
    r.seconds = (double) in->lengthInSamples / in->sampleRate;
    r.ok = true;
    return r;
}

void AudioPool::deliver()
{
    std::vector<Imported> f;
    { const std::lock_guard<std::mutex> l (lock); f.swap (finished); }
    for (auto& x : f) { --pending; if (x.done) x.done (x); }
}
} // namespace st
