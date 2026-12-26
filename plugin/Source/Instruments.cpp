#include "Instruments.h"
#include "InstrumentSamples.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <atomic>
#include <mutex>

namespace km
{
namespace
{
// The order is the value of gene INS: only ever add at the end.
struct File { InstrumentInfo info; const char* data; int size; };
const std::array<File, 14>& files()
{
    using namespace InstrumentSamples;
    static const std::array<File, 14> list { {
        { { "fluegel", "Flügel" }, fluegel_ogg, fluegel_oggSize },
        { { "harfe", "Harfe" }, harfe_ogg, harfe_oggSize },
        { { "marimba", "Marimba" }, marimba_ogg, marimba_oggSize },
        { { "vibraphon", "Vibraphon" }, vibraphon_ogg, vibraphon_oggSize },
        { { "handglocken", "Handglocken" }, handglocken_ogg, handglocken_oggSize },
        { { "roehrenglocken", "Röhrenglocken" }, roehrenglocken_ogg, roehrenglocken_oggSize },
        { { "kalimba", "Kalimba" }, kalimba_ogg, kalimba_oggSize },
        { { "zither", "Dan-Tranh-Zither" }, zither_ogg, zither_oggSize },
        { { "glasharfe", "Glasharfe" }, glasharfe_ogg, glasharfe_oggSize },
        { { "orgel", "Pfeifenorgel" }, orgel_ogg, orgel_oggSize },
        { { "streichpsalter", "Streichpsalter" }, streichpsalter_ogg, streichpsalter_oggSize },
        { { "fm-piano", "FM-Piano" }, fm_piano_ogg, fm_piano_oggSize },
        { { "saxofon", "Saxofon" }, saxofon_ogg, saxofon_oggSize },
        { { "gestrichen", "Gestrichenes Vibraphon" }, gestrichen_ogg, gestrichen_oggSize },
    } };
    return list;
}

struct Slot { std::shared_ptr<const Body> body; std::atomic<bool> ready { false }; };
std::array<Slot, 14>& slots() { static auto* s = new std::array<Slot, 14>(); return *s; }    // never freed: a note may hold one until the very end
std::mutex loading;
} // namespace

int numInstruments() { return (int) files().size(); }

const InstrumentInfo* instrumentInfo (int no)
{
    return no >= 1 && no <= numInstruments() ? &files()[(size_t) no - 1].info : nullptr;
}

std::shared_ptr<const Body> instrument (int no)
{
    if (! hasInstrument (no)) return nullptr;
    const auto& s = slots()[(size_t) no - 1];
    return s.ready.load (std::memory_order_acquire) ? s.body : nullptr;
}

void loadInstrument (int no)
{
    if (! hasInstrument (no) || instrument (no) != nullptr) return;
    const std::lock_guard<std::mutex> lock (loading);
    auto& slot = slots()[(size_t) no - 1];
    if (slot.ready) return;
    const auto& f = files()[(size_t) no - 1];
    static const juce::var table = juce::JSON::parse (juce::String::fromUTF8 (InstrumentSamples::instruments_json, InstrumentSamples::instruments_jsonSize));
    const auto* entries = table.getArray();
    juce::OggVorbisAudioFormat ogg;
    std::unique_ptr<juce::AudioFormatReader> r (ogg.createReaderFor (new juce::MemoryInputStream (f.data, (size_t) f.size, false), true));
    if (r == nullptr || entries == nullptr) return;
    auto all = std::make_shared<Body>();
    for (const auto& e : *entries)
    {
        if (e["id"].toString() != f.info.id || e["zones"].getArray() == nullptr) continue;
        for (const auto& z : *e["zones"].getArray())
        {
            const int size = juce::jlimit (0, (int) r->lengthInSamples - (int) z["at"], (int) z["size"]);
            if (size < 16) continue;
            juce::AudioBuffer<float> b (1, size);
            r->read (&b, 0, size, (juce::int64) (int) z["at"], true, false);
            auto body = std::make_shared<Body>();
            body->own[0].assign (b.getReadPointer (0), b.getReadPointer (0) + size);
            body->rate = r->sampleRate;
            body->root = (float) (double) z["root"];
            if (z.hasProperty ("loopB") && (int) z["loopB"] + 4 <= size) { body->loopA = z["loopA"]; body->loopB = z["loopB"]; }
            all->zones.push_back (std::move (body));
        }
    }
    if (all->zones.empty()) return;
    slot.body = std::move (all);
    slot.ready.store (true, std::memory_order_release);
}
} // namespace km
