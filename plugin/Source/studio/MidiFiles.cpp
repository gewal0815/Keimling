// MIDI-Dateien (.mid) lesen und schreiben
#include "StudioProcessor.h"
#include <algorithm>
#include <cmath>
#include <map>

using namespace st;

namespace
{
constexpr int kPpq = 960;
constexpr int kDrumCh = 10;
constexpr juce::int64 kMaxFile = 32 * 1024 * 1024;

struct Part { std::string name; bool drums = false; std::vector<Note> notes; std::vector<CtlEv> ctl; };
}

bool StudioProcessor::importMidi (juce::InputStream& in, const juce::String& title, const juce::String& trackId, double start)
{
    juce::MidiFile file;
    if (in.getTotalLength() > kMaxFile || ! file.readFrom (in, true) || file.getTimeFormat() == 0)
    { lastError = title + juce::String::fromUTF8 (": keine gültige MIDI-Datei"); return false; }

    // Ein leeres Projekt übernimmt Tempo und Marker der Datei
    const bool empty = std::all_of (proj.tracks.begin(), proj.tracks.end(), [] (const Track& t) { return t.clips.empty(); });
    double tempo = proj.bpm;
    std::vector<Marker> marks;
    const bool smpte = file.getTimeFormat() < 0;
    if (! smpte && empty)
    {
        juce::MidiMessageSequence ts; file.findAllTempoEvents (ts);
        if (ts.getNumEvents() > 0) tempo = juce::jlimit (20.0, 300.0, 60.0 / std::max (0.01, ts.getEventPointer (0)->message.getTempoSecondsPerQuarterNote()));
    }
    if (smpte) file.convertTimestampTicksToSeconds();
    const double scale = smpte ? proj.bpm / 60.0 : 1.0 / file.getTimeFormat();      // Zeit der Datei -> Viertel

    // Eine Stimme je Spur und Kanal: so fallen auch Dateien vom Typ 0 (alles in einer Spur) richtig auseinander
    std::vector<Part> parts;
    for (int k = 0; k < file.getNumTracks(); ++k)
    {
        const auto& seq = *file.getTrack (k);
        juce::String name;
        std::map<int, Part> byCh;
        for (auto* ev : seq)
        {
            const auto& m = ev->message;
            const double t = std::max (0.0, m.getTimeStamp() * scale);
            if (m.isTrackNameEvent() && name.isEmpty()) name = m.getTextFromTextMetaEvent().trim();
            else if (m.isTextMetaEvent() && m.getMetaEventType() == 6) marks.push_back ({ newId().toStdString(), m.getTextFromTextMetaEvent().trim().substring (0, 60).toStdString(), start + t, -1 });
            const int ch = m.getChannel();
            if (ch < 1) continue;
            auto& p = byCh[ch];
            if (m.isNoteOn())
            {
                const double off = ev->noteOffObject ? ev->noteOffObject->message.getTimeStamp() * scale : t + 0.25;
                p.notes.push_back ({ t, std::max (0.01, off - t), m.getNoteNumber(), m.getFloatVelocity() });
            }
            else if (m.isController()) p.ctl.push_back ({ t, m.getControllerNumber(), m.getControllerValue() / 127.0f });
            else if (m.isPitchWheel()) p.ctl.push_back ({ t, 128, (float) m.getPitchWheelValue() / 16383.0f });
            else if (m.isChannelPressure()) p.ctl.push_back ({ t, 129, m.getChannelPressureValue() / 127.0f });
        }
        int used = 0;
        for (auto& [ch, p] : byCh) used += p.notes.empty() ? 0 : 1;
        for (auto& [ch, p] : byCh)
        {
            if (p.notes.empty()) continue;
            p.drums = ch == kDrumCh;
            p.name = (name.isEmpty() ? title : name).substring (0, 60).toStdString();
            if (used > 1) p.name += p.drums ? " Drums" : " " + std::to_string (ch);
            parts.push_back (std::move (p));
        }
    }
    if (parts.empty()) { lastError = title + juce::String::fromUTF8 (": enthält keine Noten"); return false; }

    auto* dest = track (trackId);
    if (dest && (parts.size() > 1 || dest->inst == Inst::Audio || isBus (dest->inst) || frozenOrBusy (trackId))) dest = nullptr;
    const auto room = (size_t) maxTracks - std::min ((size_t) maxTracks, proj.tracks.size());
    if (! dest && parts.size() > room) { lastError = juce::String::fromUTF8 ("Mehr als 64 Spuren sind nicht möglich"); return false; }

    cancelFreeze();
    edit();
    if (empty)
    {
        proj.bpm = tempo;
        proj.markers.insert (proj.markers.end(), marks.begin(), marks.end());
        std::stable_sort (proj.markers.begin(), proj.markers.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    }
    double end = 0;
    for (auto& p : parts)
    {
        Clip c;
        c.id = newId().toStdString(); c.name = p.name; c.start = start;
        double last = 0; for (auto& n : p.notes) last = std::max (last, n.t + n.len);
        c.len = std::max (4.0, std::ceil (last / 4 - 1e-3) * 4);
        c.notes = std::move (p.notes); c.ctl = std::move (p.ctl);
        end = std::max (end, start + c.len);
        if (dest) { dest->clips.push_back (std::move (c)); continue; }
        auto t = makeTrack (p.drums ? Inst::Drums : Inst::Synth, p.name, (int) proj.tracks.size() % 12);
        t.clips.push_back (std::move (c));
        proj.tracks.push_back (std::move (t));
        proj.sel = (int) proj.tracks.size() - 1;
    }
    proj.bars = juce::jlimit (proj.bars, 512, (int) std::ceil (end / 4));
    changed();
    return true;
}

// Alle MIDI-Spuren oder eine einzelne. So, wie sie klingen: ohne stumme Clips, Noten enden mit ihrem Clip
bool StudioProcessor::exportMidi (const juce::File& f, const juce::String& trackId)
{
    juce::MidiFile file;
    file.setTicksPerQuarterNote (kPpq);
    {
        juce::MidiMessageSequence s;
        s.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String (proj.name)), 0);
        s.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60e6 / proj.bpm)), 0);
        s.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0);
        for (auto& m : proj.markers) s.addEvent (juce::MidiMessage::textMetaEvent (6, juce::String (m.name)), std::round (m.start * kPpq));
        s.sort();
        file.addTrack (s);
    }
    int count = 0;
    for (auto& t : proj.tracks)
    {
        if ((trackId.isNotEmpty() && juce::String (t.id) != trackId) || t.inst == Inst::Audio || isBus (t.inst)) continue;
        juce::MidiMessageSequence s;
        for (auto& c : t.clips)
        {
            if (c.mute) continue;
            auto at = [&] (double b) { return std::round ((c.start + b) * kPpq); };
            const auto channel = [&] (int ch) { return t.inst == Inst::Drums ? kDrumCh : ch > 0 ? ch : t.midiCh > 0 ? t.midiCh : 1; };
            for (auto& n : c.notes)
            {
                if (n.t < 0 || n.t >= c.len) continue;
                const double on = at (n.t), off = std::max (on + 1, at (std::min (c.len, n.t + n.len)));
                s.addEvent (juce::MidiMessage::noteOn (channel (n.ch), n.pitch, juce::jlimit (1.0f / 127, 1.0f, n.vel)), on);
                s.addEvent (juce::MidiMessage::noteOff (channel (n.ch), n.pitch), off);
                ++count;
            }
            for (auto& x : c.ctl)
            {
                if (x.t < 0 || x.t >= c.len) continue;
                const int v = juce::jlimit (0, 127, (int) std::lround (x.val * 127));
                s.addEvent (x.num == 128 ? juce::MidiMessage::pitchWheel (channel (0), juce::jlimit (0, 16383, (int) std::lround (x.val * 16383)))
                          : x.num == 129 ? juce::MidiMessage::channelPressureChange (channel (0), v)
                                         : juce::MidiMessage::controllerEvent (channel (0), x.num, v), at (x.t));
            }
        }
        if (s.getNumEvents() == 0) continue;
        s.sort();
        s.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String (t.name)), 0);
        file.addTrack (s);
    }
    if (count == 0) { lastError = "MIDI-Export: keine Noten vorhanden"; return false; }
    juce::MemoryOutputStream mo;
    if (! file.writeTo (mo, 1) || ! f.replaceWithData (mo.getData(), mo.getDataSize())) { lastError = "MIDI-Export: Datei kann nicht geschrieben werden"; return false; }
    return true;
}
