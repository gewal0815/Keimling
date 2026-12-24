#include "Nets.h"
#include "SongModels.h"

#include <juce_cryptography/juce_cryptography.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <dlfcn.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace song
{
using juce::File;
using juce::String;

// ---------------------------------------------------------------------------
// Download
// ---------------------------------------------------------------------------
namespace
{
struct Download { const char* url; const char* sha; juce::int64 size; };

// BS-RoFormer SW, six stems, 16 bit weights. The address names a fixed version, the checksum is tested.
const Download model { "https://huggingface.co/elicwhite/bs-roformer-sw-6stem-onnx/resolve/a744f80957374e1735ad70fa122670b7961da8cc/bs_roformer_sw_6stem_fp16.onnx",
                       "d3d2bac77a7023282cb5f35a5807179e34076b60589867b572275f1a8ec36444", 352778874 };

#if JUCE_WINDOWS && (defined (_M_X64) || defined (__x86_64__))
const Download runtime { "https://files.pythonhosted.org/packages/07/45/5d3717a5400f50923584d3ee2c4a18bc637965d2ce535e71f9e29cce94b2/openvino-2026.5.1-23908-cp313-cp313-win_amd64.whl",
                         "1640e3b5c5c9b43c74ad75b6bd04da657b1302f3bab6cdb46372b3a362bb6b6d", 87603846 };
const char* const library = "openvino_c.dll";
#elif JUCE_MAC && JUCE_ARM
const Download runtime { "https://files.pythonhosted.org/packages/a2/d3/54bdcf32dfa424da4f2b88d1bcd817f99e93e2b02bbef1131c5f6852d8a5/openvino-2026.5.1-23908-cp313-cp313-macosx_11_0_arm64.whl",
                         "aef6556c2417a8d49d9928b4cb141c27a1af941670936277d71f01d4cd27b5ae", 34493938 };
const char* const library = "libopenvino_c.2651.dylib";
#elif JUCE_MAC
const Download runtime { "https://files.pythonhosted.org/packages/66/13/b00fa1dc7c6829b10c595031ad9cf883ba0f3af0ebbb4f0c39eec74587b1/openvino-2025.4.1-20426-cp313-cp313-macosx_10_15_x86_64.whl",
                         "526578080e4f593361b2beb03c3549a6a4446b7acfad19ff8b43b27837fa0fc7", 37709495 };
const char* const library = "libopenvino_c.2541.dylib";
#elif JUCE_LINUX && defined (__x86_64__)
const Download runtime { "https://files.pythonhosted.org/packages/96/64/af9e527e236ab98e420230743bded3dcb059e6d11f244e928982a4b1689a/openvino-2026.5.1-23908-cp313-cp313-manylinux_2_28_x86_64.whl",
                         "8a237a208e312063189f97240c7f706382c6e5044ea5d30a0fc1c0ffe7df2d06", 60611128 };
const char* const library = "libopenvino_c.so.2651";
#else
const Download runtime { "", "", 0 };
const char* const library = "";
#endif

File modelFile()   { return Nets::folder().getChildFile ("bs_roformer_sw_6stem_fp16.onnx"); }
File runtimeDir()  { return Nets::folder().getChildFile ("openvino-" + String (runtime.sha).substring (0, 8)); }
File libraryFile() { return runtimeDir().getChildFile (library); }

[[noreturn]] void fail (const char* text) { throw std::runtime_error (text); }

// Continues where an earlier try stopped. The file only gets its name once the checksum is right.
void load (const Download& d, const File& target, const char* what, const Progress& progress)
{
    const auto part = target.getSiblingFile (target.getFileName() + ".part");
    for (int attempt = 0;; ++attempt)
    {
        progress (what, 0.0f);
        juce::int64 have = part.existsAsFile() ? part.getSize() : 0;
        if (have > d.size) { part.deleteFile(); have = 0; }
        if (have < d.size)
        {
            int status = 0;
            const auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                               .withConnectionTimeoutMs (20000).withNumRedirectsToFollow (8).withStatusCode (&status)
                                     .withExtraHeaders (have > 0 ? "Range: bytes=" + String (have) + "-" : String());
            auto in = juce::URL (d.url).createInputStream (options);
            if (in != nullptr && status == 200 && have > 0) { part.deleteFile(); have = 0; }    // the server sends all of it again
            if (in != nullptr && (status == 200 || status == 206))
            {
                juce::FileOutputStream out (part);
                if (! out.openedOk()) fail ("Der Ordner für die Trennung lässt sich nicht beschreiben.");
                std::vector<char> b (1 << 17);
                while (have < d.size)
                {
                    const int n = in->read (b.data(), int (b.size()));
                    if (n <= 0) break;
                    if (! out.write (b.data(), size_t (n))) fail ("Die Festplatte ist voll.");
                    have += n;
                    progress (what, float (double (have) / double (d.size)));
                }
            }
        }
        if (have == d.size)
        {
            if (juce::SHA256 (part).toHexString().equalsIgnoreCase (d.sha))
            {
                target.deleteFile();
                if (! part.moveFileTo (target)) fail ("Der Ordner für die Trennung lässt sich nicht beschreiben.");
                return;
            }
            part.deleteFile();
        }
        if (attempt >= 3) fail ("Der Download hat nicht geklappt. Prüfe die Internetverbindung und versuche es noch einmal.");
        for (int i = 0; i < 20; ++i) { progress (what, float (double (have) / double (d.size))); juce::Thread::sleep (100 * (attempt + 1)); }
    }
}
} // namespace

File Nets::folder()
{
    const auto env = juce::SystemStats::getEnvironmentVariable ("KEIMLING_TRENNUNG", {});    // for tests
    return env.isNotEmpty() ? File (env)
                            : File::getSpecialLocation (File::userApplicationDataDirectory)
                               #if JUCE_MAC
                                .getChildFile ("Application Support")
                               #endif
                                .getChildFile ("Keimling").getChildFile ("Trennung");
}

bool Nets::supported() { return runtime.size > 0; }
bool Nets::ready() { return supported() && modelFile().getSize() == model.size && libraryFile().existsAsFile(); }

juce::int64 Nets::downloadSize()
{
    return (modelFile().getSize() == model.size ? 0 : model.size) + (libraryFile().existsAsFile() ? 0 : runtime.size);
}

void Nets::fetch (const Progress& progress)
{
    if (! supported()) fail ("Für diesen Rechner gibt es die Trennung nicht. Du kannst aber fertig getrennte Spuren laden.");
    if (ready()) return;
    if (! folder().createDirectory()) fail ("Der Ordner für die Trennung lässt sich nicht anlegen.");
    juce::InterProcessLock lock ("KeimlingTrennung");           // two windows never load at once
    while (! lock.enter (200)) progress ("wait", 0.0f);
    if (folder().getBytesFreeOnVolume() < downloadSize() * 2) fail ("Für die Trennung fehlt Platz auf der Festplatte.");
    if (! libraryFile().existsAsFile())
    {
        const auto zip = folder().getChildFile ("openvino.zip");
        load (runtime, zip, "runtime", progress);
        const auto temp = folder().getChildFile ("openvino.neu");
        temp.deleteRecursively();
        temp.createDirectory();
        {
            juce::ZipFile z (zip);
            for (int i = 0; i < z.getNumEntries(); ++i)
            {
                const auto name = z.getEntry (i)->filename;
                const auto file = name.fromLastOccurrenceOf ("/", false, false);
                const bool licence = name.containsIgnoreCase ("licen");
                if (! licence && ! name.startsWith ("openvino/libs/")) continue;
                bool skip = file.isEmpty() || file.endsWith (".lib") || file.endsWith (".pc") || file == "cache.json";
                for (const char* no : { "gpu", "npu", "gguf", "tensorflow", "paddle", "pytorch", "jax" }) skip |= file.contains (no);
                if (skip) continue;
                std::unique_ptr<juce::InputStream> in (z.createStreamForEntry (i));
                juce::FileOutputStream out (temp.getChildFile (file));
                if (in == nullptr || ! out.openedOk() || out.writeFromInputStream (*in, -1) != z.getEntry (i)->uncompressedSize)
                    fail ("Die Trennung ließ sich nicht entpacken.");
            }
        }
        if (! temp.getChildFile (library).existsAsFile()) fail ("Die Trennung ließ sich nicht entpacken.");
        runtimeDir().deleteRecursively();
        if (! temp.moveFileTo (runtimeDir())) fail ("Der Ordner für die Trennung lässt sich nicht beschreiben.");
        zip.deleteFile();
    }
    if (modelFile().getSize() != model.size) load (model, modelFile(), "model", progress);
}

// ---------------------------------------------------------------------------
// OpenVINO through its C interface, loaded at run time
// ---------------------------------------------------------------------------
struct Nets::Impl
{
    struct Shape { int64_t rank; int64_t* dims; };
    static constexpr int kF32 = 4;              // ov_element_type_e

    void* lib = nullptr;
    void* core = nullptr;
    int (*coreCreate) (void**) = nullptr;
    void (*coreFree) (void*) = nullptr;
   #if JUCE_WINDOWS
    int (*readModel) (const void*, const wchar_t*, const wchar_t*, void**) = nullptr;
   #else
    int (*readModel) (const void*, const char*, const char*, void**) = nullptr;
   #endif
    void (*modelFree) (void*) = nullptr;
    int (*compile) (const void*, const void*, const char*, size_t, void**, ...) = nullptr;
    void (*compiledFree) (void*) = nullptr;
    int (*createRequest) (const void*, void**) = nullptr;
    void (*requestFree) (void*) = nullptr;
    int (*tensorFrom) (int, Shape, void*, void**) = nullptr;
    int (*tensorData) (const void*, void**) = nullptr;
    void (*tensorFree) (void*) = nullptr;
    int (*setInput) (void*, size_t, const void*) = nullptr;
    int (*infer) (void*) = nullptr;
    int (*getOutput) (const void*, size_t, void**) = nullptr;

    template <class F> void find (F& f, const char* name)
    {
       #if JUCE_WINDOWS
        f = reinterpret_cast<F> (reinterpret_cast<void*> (GetProcAddress (static_cast<HMODULE> (lib), name)));
       #else
        f = reinterpret_cast<F> (dlsym (lib, name));
       #endif
        if (f == nullptr) fail ("Die Trennung ließ sich nicht starten.");
    }

    static void check (int status, const char* text = "Die Trennung ist gescheitert.") { if (status != 0) fail (text); }

    Impl()
    {
        // The library stays loaded for the life of the process: it starts threads of its own.
        static void* loaded = nullptr;
        static std::mutex m;
        {
            const std::lock_guard<std::mutex> g (m);
            if (loaded == nullptr)
            {
               #if JUCE_WINDOWS
                loaded = LoadLibraryExW (libraryFile().getFullPathName().toWideCharPointer(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
               #else
                loaded = dlopen (libraryFile().getFullPathName().toRawUTF8(), RTLD_NOW | RTLD_LOCAL);
               #endif
            }
            lib = loaded;
        }
        if (lib == nullptr) fail ("Die Trennung ließ sich nicht starten.");
        find (coreCreate, "ov_core_create");
        find (coreFree, "ov_core_free");
       #if JUCE_WINDOWS
        find (readModel, "ov_core_read_model_unicode");
       #else
        find (readModel, "ov_core_read_model");
       #endif
        find (modelFree, "ov_model_free");
        find (compile, "ov_core_compile_model");
        find (compiledFree, "ov_compiled_model_free");
        find (createRequest, "ov_compiled_model_create_infer_request");
        find (requestFree, "ov_infer_request_free");
        find (tensorFrom, "ov_tensor_create_from_host_ptr");
        find (tensorData, "ov_tensor_data");
        find (tensorFree, "ov_tensor_free");
        find (setInput, "ov_infer_request_set_input_tensor_by_index");
        find (infer, "ov_infer_request_infer");
        find (getOutput, "ov_infer_request_get_output_tensor_by_index");
        check (coreCreate (&core), "Die Trennung ließ sich nicht starten.");
    }
    ~Impl() { if (core) coreFree (core); }

    // One model, ready to run.
    struct Net
    {
        Impl& o;
        void* compiled = nullptr;
        void* request = nullptr;
        Net (Impl& i, const File& f) : o (i)
        {
            void* m = nullptr;
           #if JUCE_WINDOWS
            check (o.readModel (o.core, f.getFullPathName().toWideCharPointer(), nullptr, &m));
           #else
            check (o.readModel (o.core, f.getFullPathName().toRawUTF8(), nullptr, &m));
           #endif
            // One core stays free, so that the music and the window keep running.
            const auto threads = std::to_string (std::max (1, juce::SystemStats::getNumPhysicalCpus() - (juce::SystemStats::getNumPhysicalCpus() > 4 ? 1 : 0)));
            // ARM processors would take 16 bit floats by themselves, there the separation overflows. Others keep their
            // own choice, which is much faster on some and gives the same stems.
           #if JUCE_ARM
            const int s = o.compile (o.core, m, "CPU", 6, &compiled, "PERFORMANCE_HINT", "LATENCY", "INFERENCE_NUM_THREADS", threads.c_str(),
                                     "INFERENCE_PRECISION_HINT", "f32");
           #else
            const int s = o.compile (o.core, m, "CPU", 4, &compiled, "PERFORMANCE_HINT", "LATENCY", "INFERENCE_NUM_THREADS", threads.c_str());
           #endif
            o.modelFree (m);
            check (s);
            check (o.createRequest (compiled, &request));
        }
        ~Net() { if (request) o.requestFree (request); if (compiled) o.compiledFree (compiled); }
        void input (size_t i, std::vector<float>& data, std::initializer_list<int64_t> dims)
        {
            std::vector<int64_t> d (dims);
            void* t = nullptr;
            check (o.tensorFrom (kF32, { int64_t (d.size()), d.data() }, data.data(), &t));
            const int s = o.setInput (request, i, t);
            o.tensorFree (t);
            check (s);
        }
        void run() { check (o.infer (request)); }
        void output (size_t i, std::vector<float>& to)      // `to` has the right size
        {
            void* t = nullptr;
            void* p = nullptr;
            check (o.getOutput (request, i, &t));
            const int s = o.tensorData (t, &p);
            if (s == 0) std::memcpy (to.data(), p, to.size() * sizeof (float));
            o.tensorFree (t);
            check (s);
        }
    };
    std::unique_ptr<Net> noteNet;
};

Nets::Nets() : impl (std::make_unique<Impl>()) {}
Nets::~Nets() = default;

Nets::Stems Nets::separate (const Stereo& x, const Progress& progress)
{
    // Blocks of four seconds that overlap by a quarter and are faded into each other.
    constexpr int N = 176400, H = N * 3 / 4, pad = N - H, bins = 1025, frames = 345, size = 2048, hop = 512;
    progress ("split", 0.0f);
    Impl::Net net (*impl, modelFile());
    const int len = int (x.size());
    const float* in[2] = { x.l.data(), x.r.data() };
    // Stems of the model: bass, drums, other, vocals, guitar, piano. The last ones are played by the same branches.
    static constexpr int target[6] = { 0, 1, 3, 2, 3, 3 };
    Stereo out[4];
    for (auto& s : out) { s.l.assign ((size_t) len, 0.0f); s.r.assign ((size_t) len, 0.0f); }
    Mono weight ((size_t) len);
    std::vector<float> re (2 * bins * frames), im (re.size()), oRe (6 * re.size()), oIm (oRe.size());
    const int blocks = (len + pad + H - 1) / H;
    for (int b = 0; b < blocks; ++b)
    {
        progress ("split", float (b) / float (blocks));
        const int start = b * H - pad;
        for (int c = 0; c < 2; ++c)
        {
            Mono y ((size_t) N);
            for (int i = std::max (0, -start); i < N && start + i < len; ++i) y[(size_t) i] = in[c][start + i];
            const auto s = stft (y, size, hop);
            for (int f = 0; f < frames; ++f)
                for (int k = 0; k < bins; ++k)
                {
                    const auto at = size_t ((c * bins + k) * frames + f);
                    re[at] = s.at (f)[k].real();
                    im[at] = s.at (f)[k].imag();
                }
        }
        net.input (0, re, { 1, 2, bins, frames });
        net.input (1, im, { 1, 2, bins, frames });
        net.run();
        net.output (0, oRe);
        net.output (1, oIm);
        for (int q = 0; q < 6; ++q)
            for (int c = 0; c < 2; ++c)
            {
                Spec s (bins, frames);
                for (int f = 0; f < frames; ++f)
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto at = size_t (((q * 2 + c) * bins + k) * frames + f);
                        s.at (f)[k] = { oRe[at], oIm[at] };
                    }
                const auto y = istft (s, size, hop, size_t { N });
                auto& to = c == 0 ? out[target[q]].l : out[target[q]].r;
                for (int i = std::max (0, -start); i < N && start + i < len; ++i)
                {
                    const float e = std::min (1.0f, float (std::min (i + 1, N - i)) / float (pad));
                    to[size_t (start + i)] += y[(size_t) i] * e;
                    if (q == 0 && c == 0) weight[size_t (start + i)] += e;
                }
            }
    }
    for (auto& s : out)
        for (int i = 0; i < len; ++i) { const float w = 1.0f / std::max (1e-6f, weight[(size_t) i]); s.l[(size_t) i] *= w; s.r[(size_t) i] *= w; }
    // The stems add up to the song. If they do not, the net has not worked on this processor: say so instead of
    // cutting snippets out of rubbish.
    double song = 1e-9, missing = 0;
    for (int i = 0; i < len; i += 7)
    {
        double sum = 0;
        for (auto& s : out) sum += double (s.l[(size_t) i]);
        song += double (x.l[(size_t) i]) * x.l[(size_t) i];
        missing += (sum - x.l[(size_t) i]) * (sum - x.l[(size_t) i]);
    }
    if (! (missing < 0.5 * song)) throw std::runtime_error ("Die Trennung hat auf diesem Computer kein brauchbares Ergebnis geliefert.");
    return { std::move (out[0]), std::move (out[1]), std::move (out[2]), std::move (out[3]) };
}

// ---------------------------------------------------------------------------
// Notes: Basic Pitch, with the note decoding of its Python package (Spotify, Apache 2.0)
// ---------------------------------------------------------------------------
std::vector<Nets::Note> Nets::notes (const Mono& at44, Find find)
{
    constexpr int window = 43844, hopF = 256, perWindow = 172, side = 15, lead = 3840, step = window - 2 * lead, P = 88;
    if (! impl->noteNet)
    {
        const auto f = folder().getChildFile ("basic_pitch.onnx");
        if (f.getSize() != SongModels::basic_pitch_onnxSize) f.replaceWithData (SongModels::basic_pitch_onnx, size_t (SongModels::basic_pitch_onnxSize));
        impl->noteNet = std::make_unique<Impl::Net> (*impl, f);
    }
    auto x = resample (at44, kRate, 22050.0);
    float top = 1e-9f;
    for (const float s : x) top = std::max (top, std::abs (s));
    for (auto& s : x) s *= 0.8f / top;

    constexpr int kept = perWindow - 2 * side;
    const int windows = int (x.size()) / step + 1, T = windows * kept;
    Mag on (P, T), fr (P, T);
    std::vector<float> in (window), a (perWindow * P), b (perWindow * P);
    for (int w = 0; w < windows; ++w)
    {
        for (int i = 0; i < window; ++i)
        {
            const int at = w * step - lead + i;
            in[(size_t) i] = at >= 0 && at < int (x.size()) ? x[(size_t) at] : 0.0f;
        }
        impl->noteNet->input (0, in, { 1, window, 1 });
        impl->noteNet->run();
        impl->noteNet->output (0, a);
        impl->noteNet->output (1, b);
        for (int f = 0; f < kept; ++f)
        {
            std::copy_n (a.data() + (f + side) * P, P, on.at (w * kept + f));
            std::copy_n (b.data() + (f + side) * P, P, fr.at (w * kept + f));
        }
    }
    auto seconds = [&] (int f) { return double ((f / kept) * step + (f % kept + side) * hopF - lead) / 22050.0; };

    // Below 60 Hz and above 2500 Hz there is nothing to look for.
    constexpr int low = 35 - 21, high = 99 - 21;
    for (int t = 0; t < T; ++t)
        for (int p = 0; p < P; ++p) if (p < low || p > high) on.at (t)[p] = fr.at (t)[p] = 0;
    // Sudden rises of a frame count as onsets too.
    Mag rise (P, T);
    float most = 1e-9f, mostOn = 0;
    for (const float v : on.d) mostOn = std::max (mostOn, v);
    for (int t = 2; t < T; ++t)
        for (int p = 0; p < P; ++p)
        {
            const float d = std::max (0.0f, std::min (fr.at (t)[p] - fr.at (t - 1)[p], fr.at (t)[p] - fr.at (t - 2)[p]));
            rise.at (t)[p] = d;
            most = std::max (most, d);
        }
    for (size_t i = 0; i < on.d.size(); ++i) on.d[i] = std::max (on.d[i], rise.d[i] * mostOn / most);

    const int tolerance = 11, shortest = int (std::lround (find.shortest * 22050.0 / hopF));
    auto left = fr;
    std::vector<Note> out;
    auto clear = [&] (int t, int p) { left.at (t)[p] = 0; if (p + 1 < P) left.at (t)[p + 1] = 0; if (p > 0) left.at (t)[p - 1] = 0; };
    auto add = [&] (int from, int to, int p)
    {
        double s = 0;
        for (int t = from; t < to; ++t) s += fr.at (t)[p];
        out.push_back ({ std::max (0.0, seconds (from)), seconds (to) - seconds (from), p + 21, float (s / std::max (1, to - from)) });
    };
    for (int t = T - 2; t > 0; --t)
        for (int p = P - 1; p >= 0; --p)
        {
            const float v = on.at (t)[p];
            if (v < find.onset || v <= on.at (t - 1)[p] || v <= on.at (t + 1)[p]) continue;
            int i = t + 1, k = 0;
            while (i < T - 1 && k < tolerance) { k = left.at (i)[p] < find.frame ? k + 1 : 0; ++i; }
            i -= k;
            if (i - t <= shortest) continue;
            for (int q = t; q < i; ++q) clear (q, p);
            add (t, i, p);
        }
    // What still sounds without an onset, loudest first.
    std::vector<std::pair<float, size_t>> rest;
    for (size_t i = 0; i < left.d.size(); ++i) if (left.d[i] > find.frame) rest.push_back ({ left.d[i], i });
    std::sort (rest.begin(), rest.end(), [] (auto& l, auto& r) { return l.first > r.first; });
    for (const auto& c : rest)
    {
        const int mid = int (c.second / P), p = int (c.second % P);
        if (left.at (mid)[p] <= find.frame) continue;
        left.at (mid)[p] = 0;
        int i = mid + 1, k = 0;
        while (i < T - 1 && k < tolerance) { k = left.at (i)[p] < find.frame ? k + 1 : 0; clear (i, p); ++i; }
        const int to = i - 1 - k;
        i = mid - 1; k = 0;
        while (i > 0 && k < tolerance) { k = left.at (i)[p] < find.frame ? k + 1 : 0; clear (i, p); --i; }
        const int from = i + 1 + k;
        if (to - from > shortest) add (from, to, p);
    }
    std::sort (out.begin(), out.end(), [] (const Note& l, const Note& r) { return l.start < r.start; });
    return out;
}
} // namespace song
