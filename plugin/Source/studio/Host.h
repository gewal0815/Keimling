#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <map>
#include <memory>

namespace st
{
// Sucht und lädt VST3-Plugins (unter macOS auch AU). Läuft auf dem Message-Thread.
class PluginHost
{
public:
    PluginHost();
    ~PluginHost();

    // Suche schrittweise (ein Plugin pro Aufruf), damit die Oberfläche flüssig bleibt
    void startScan (const juce::StringArray& extraFolders = {});
    void scanStep();
    bool isScanning() const { return scanning; }
    float scanProgress() const { return progress; }
    juce::String scanCurrent() const { return current; }

    juce::var listVar() const;                      // [{id, name, vendor, format, instrument, xml}]
    juce::String descriptionXml (const juce::String& id) const;
    bool offline = false;                                    // vor create(): Plugins rechnen für eine Datei, nicht für den Lautsprecher
    std::unique_ptr<juce::AudioPluginInstance> create (const juce::String& xml, double sr, int block, juce::String& error);
    void addFile (const juce::File& f);             // einzelne Plugin-Datei hinzufügen

    static juce::String stateOf (juce::AudioPluginInstance&);
    void restoreState (juce::AudioPluginInstance&, const juce::String& base64);

    // Fenster für jede Ansicht: fremde Plugins und das eingebettete Keimling-Instrument
    void openEditor (juce::AudioProcessor*, const juce::String& title);
    void closeEditor (juce::AudioProcessor*);
    bool isEditorOpen (juce::AudioProcessor* p) const { return p && windows.count (p) > 0; }
    void closeAll();

    // > 0, solange ein Plugin geladen, eingestellt oder sein Fenster geöffnet wird
    std::atomic<int> busy { 0 };

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;

private:
    void save() const;
    juce::File dataDir() const;
    std::vector<std::unique_ptr<juce::PluginDirectoryScanner>> scanners;
    size_t scanIndex = 0;
    bool scanning = false;
    float progress = 0;
    juce::String current;
    struct Window;
    std::map<juce::AudioProcessor*, std::unique_ptr<Window>> windows;
};
} // namespace st
