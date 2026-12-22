#include "Host.h"

namespace st
{
struct PluginHost::Window : public juce::DocumentWindow
{
    Window (juce::AudioPluginInstance& p, const juce::String& title, std::function<void()> onClose)
        : DocumentWindow (title, juce::Colour (0xff12221a), DocumentWindow::closeButton), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        if (auto* ed = p.createEditorIfNeeded()) setContentOwned (ed, true);
        else setContentOwned (new juce::GenericAudioProcessorEditor (p), true);
        if (auto* e = dynamic_cast<juce::AudioProcessorEditor*> (getContentComponent())) setResizable (e->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setAlwaysOnTop (true);
        setVisible (true);
    }
    void closeButtonPressed() override { juce::MessageManager::callAsync ([c = closed] { c(); }); }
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
    juce::MemoryBlock mb;
    if (mb.fromBase64Encoding (b64)) p.setStateInformation (mb.getData(), (int) mb.getSize());
}

void PluginHost::openEditor (juce::AudioPluginInstance* p, const juce::String& title)
{
    if (! p) return;
    if (auto it = windows.find (p); it != windows.end()) { it->second->toFront (true); return; }
    windows[p] = std::make_unique<Window> (*p, title, [this, p] { closeEditor (p); });
}

void PluginHost::closeEditor (juce::AudioPluginInstance* p)
{
    if (auto it = windows.find (p); it != windows.end())
    {
        it->second->clearContentComponent();
        windows.erase (it);
    }
}

void PluginHost::closeAll()
{
    for (auto& w : windows) w.second->clearContentComponent();
    windows.clear();
}
} // namespace st
