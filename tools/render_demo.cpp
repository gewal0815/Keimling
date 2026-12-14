// Dev tool: loads the built Keimling.vst3, plays N seconds with the own clock
// and writes the audio to a WAV file. Proves the plugin makes sound without a DAW.
//   keimling_render <Keimling.vst3> <out.wav> [seconds=20] [slot=1] [editor.png]
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdio>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: keimling_render <Keimling.vst3> <out.wav> [seconds] [slot] [editor.png]\n");
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    const double seconds = argc > 3 ? juce::String(argv[3]).getDoubleValue() : 20.0;
    const int slot = argc > 4 ? juce::String(argv[4]).getIntValue() : 1;
    const juce::String screenshot = argc > 5 ? juce::String(argv[5]) : juce::String();
    const double sr = 48000.0;
    const int block = 512;

    juce::AudioPluginFormatManager fm;
    juce::addDefaultFormatsToManager(fm);
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : fm.getFormats())
        if (f->getName() == "VST3") f->findAllTypesForFile(found, argv[1]);
    if (found.isEmpty()) { std::printf("plugin not found\n"); return 1; }

    juce::String err;
    auto plugin = fm.createPluginInstance(*found[0], sr, block, err);
    if (!plugin) { std::printf("load failed: %s\n", err.toRawUTF8()); return 1; }

    for (auto* p : plugin->getParameters()) {
        const auto name = p->getName(64);
        if (name == "Eigener Takt") p->setValueNotifyingHost(1.0f);
        if (name == "Slot") p->setValueNotifyingHost(p->getValueForText(juce::String(slot)));
    }
    plugin->setPlayConfigDetails(0, 2, sr, block);
    plugin->prepareToPlay(sr, block);

    // Let the plugin's message-thread timer pick up the slot.
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);

    const int total = int(seconds * sr);
    juce::AudioBuffer<float> out(2, total), buf(2, block);
    juce::MidiBuffer midi;
    int notes = 0;
    for (int pos = 0; pos < total; pos += block) {
        const int n = std::min(block, total - pos);
        buf.setSize(2, n, false, false, true);
        midi.clear();
        plugin->processBlock(buf, midi);
        for (const auto m : midi) notes += m.getMessage().isNoteOn();
        for (int c = 0; c < 2; ++c) out.copyFrom(c, pos, buf, c, 0, n);
        if ((pos / block) % 40 == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
    }
    if (screenshot.isNotEmpty()) {
        std::unique_ptr<juce::AudioProcessorEditor> ed(plugin->createEditorIfNeeded());
        if (ed) {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 2.0f);
            juce::File png = juce::File::getCurrentWorkingDirectory().getChildFile(screenshot);
            png.deleteFile();
            juce::FileOutputStream fos(png);
            juce::PNGImageFormat().writeImageToStream(img, fos);
            plugin->editorBeingDeleted(ed.get());
        }
    }
    plugin->releaseResources();

    std::printf("note-ons: %d, peak: %.3f, rms: %.4f\n", notes, double(out.getMagnitude(0, total)),
                double(out.getRMSLevel(0, 0, total)));
    juce::File f = juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]);
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os(f.createOutputStream().release());
    auto writer = wav.createWriterFor(os, juce::AudioFormatWriterOptions{}.withSampleRate(sr).withNumChannels(2).withBitsPerSample(24));
    if (!writer) { std::printf("cannot write wav\n"); return 1; }
    writer->writeFromAudioSampleBuffer(out, 0, total);
    return notes > 0 ? 0 : 1;
}
