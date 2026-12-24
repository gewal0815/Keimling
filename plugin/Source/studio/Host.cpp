#include "Host.h"

namespace st
{
namespace
{
struct Busy
{
    explicit Busy (std::atomic<int>& a) : n (a) { ++n; }
    ~Busy() { --n; }
    std::atomic<int>& n;
};
}

struct PluginHost::Window : public juce::DocumentWindow
{
    Window (juce::AudioProcessor& p, const juce::String& title, std::function<void()> onClose)
        : DocumentWindow (title, juce::Colour (0xff12221a), DocumentWindow::closeButton), proc (p), closed (std::move (onClose))
    {
        ed = p.createEditorIfNeeded();
        if (! ed) ed = new juce::GenericAudioProcessorEditor (p);
        // Erst alle Fenstereigenschaften, dann der Inhalt: sie legen das Systemfenster neu an,
        // und eingebettete Web-Ansichten (Keimling) überstehen das nicht überall
        setUsingNativeTitleBar (true);
        setResizable (ed->isResizable(), false);
        setAlwaysOnTop (true);
        setContentOwned (ed, true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }
    ~Window() override
    {
        proc.editorBeingDeleted (ed);       // sonst gilt die Ansicht als weiter offen und "e" zeigt beim zweiten Mal nur eine Reglerliste
        clearContentComponent();
    }
    void closeButtonPressed() override { juce::MessageManager::callAsync ([c = closed] { c(); }); }
    juce::AudioProcessor& proc;
    juce::AudioProcessorEditor* ed = nullptr;
    std::function<void()> closed;
};

PluginHost::PluginHost()
{
    juce::addDefaultFormatsToManager (formats);
    if (auto xml = juce::XmlDocument::parse (dataDir().getChildFile ("plugins.xml")))
        known.recreateFromXml (*xml);
}

PluginHost::~PluginHost() { closeAll(); }

juce::File PluginHost::dataDir() const
{
    auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Keimling").getChildFile ("Studio");
    d.createDirectory();
    return d;
}

void PluginHost::save() const
{
    if (auto xml = known.createXml()) xml->writeTo (dataDir().getChildFile ("plugins.xml"));
}

void PluginHost::startScan (const juce::StringArray& extra)
{
    scanners.clear(); scanIndex = 0;
    for (auto* f : formats.getFormats())
    {
        auto paths = f->getDefaultLocationsToSearch();
        for (auto& e : extra) paths.add (juce::File (e));
        // Absturzschutz: ein Plugin, das beim letzten Mal abgestürzt ist, steht in dieser Datei und wird übersprungen
        scanners.push_back (std::make_unique<juce::PluginDirectoryScanner> (known, *f, paths, true,
                                                                           dataDir().getChildFile ("scan-absturz.txt"), true));
    }
    scanning = ! scanners.empty();
    progress = 0;
}

void PluginHost::scanStep()
{
    if (! scanning) return;
    if (scanIndex >= scanners.size()) { scanning = false; progress = 1; current = {}; save(); return; }
    const Busy loading (busy);
    auto& s = scanners[scanIndex];
    juce::String name;
    const bool more = s->scanNextFile (true, name);
    current = name;
    progress = ((float) scanIndex + s->getProgress()) / (float) scanners.size();
    if (! more) { ++scanIndex; save(); }
}

void PluginHost::addFile (const juce::File& f)
{
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* fmt : formats.getFormats())
        known.scanAndAddFile (f.getFullPathName(), true, found, *fmt);
    save();
}

juce::var PluginHost::listVar() const
{
    juce::Array<juce::var> out;
    for (auto& d : known.getTypes())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", d.createIdentifierString());
        o->setProperty ("name", d.name);
        o->setProperty ("vendor", d.manufacturerName);
        o->setProperty ("format", d.pluginFormatName);
        o->setProperty ("instrument", d.isInstrument);
        out.add (juce::var (o));
    }
    return out;
}

juce::String PluginHost::descriptionXml (const juce::String& id) const
{
    for (auto& d : known.getTypes())
        if (d.createIdentifierString() == id)
            if (auto x = d.createXml()) return x->toString (juce::XmlElement::TextFormat().singleLine());
    return {};
}

std::unique_ptr<juce::AudioPluginInstance> PluginHost::create (const juce::String& xml, double sr, int block, juce::String& error)
{
    const Busy loading (busy);
    auto x = juce::parseXML (xml);
    juce::PluginDescription d;
    if (! x || ! d.loadFromXml (*x)) { error = "Ungültige Plugin-Beschreibung"; return nullptr; }
    auto inst = formats.createPluginInstance (d, sr, block, error);
    if (! inst) return nullptr;
    // Stereo-Ausgang bevorzugen
    auto layout = inst->getBusesLayout();
    if (layout.outputBuses.size() > 0)
    {
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        if (inst->checkBusesLayoutSupported (layout)) inst->setBusesLayout (layout);
    }
    // Nur der Hauptausgang wird benutzt: Einzelausgänge (Omnisphere, Kontakt ...) und Sidechains aus, das spart Rechenzeit und Speicher
    inst->disableNonMainBuses();
    inst->setNonRealtime (offline);                          // VST3 übernimmt das nur beim ersten prepareToPlay()
    inst->setRateAndBufferSizeDetails (sr, block);
    inst->prepareToPlay (sr, block);
    return inst;
}

juce::String PluginHost::stateOf (juce::AudioPluginInstance& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    return mb.toBase64Encoding();
}

void PluginHost::restoreState (juce::AudioPluginInstance& p, const juce::String& b64)
{
    if (b64.isEmpty()) return;
    const Busy loading (busy);
    juce::MemoryBlock mb;
    if (mb.fromBase64Encoding (b64)) p.setStateInformation (mb.getData(), (int) mb.getSize());
}

void PluginHost::openEditor (juce::AudioProcessor* p, const juce::String& title)
{
    if (! p) return;
    if (auto it = windows.find (p); it != windows.end()) { it->second->toFront (true); return; }
    const Busy loading (busy);
    auto w = std::make_unique<Window> (*p, title, [this, p] { closeEditor (p); });
    // weitere Fenster versetzt öffnen, damit sie sich nicht verdecken
    const int k = (int) windows.size() % 6;
    w->setTopLeftPosition (w->getX() + k * 28, std::max (30, w->getY() + k * 28));
    windows[p] = std::move (w);
}

void PluginHost::closeEditor (juce::AudioProcessor* p)
{
    if (auto it = windows.find (p); it != windows.end()) windows.erase (it);
}

void PluginHost::closeAll() { windows.clear(); }
} // namespace st
