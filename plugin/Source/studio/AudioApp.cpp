#include "AudioApp.h"

namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }
constexpr int kMaxInputs = 64;
constexpr const char* kSetupVersion = "2";      // ab 2: ASIO mit kleinem Puffer als Vorgabe

// ---------------- Fenster „Audio und MIDI“ ----------------
class AudioPanel : public juce::Component, private juce::Timer
{
public:
    explicit AudioPanel (AudioApp& a)
        : app (a), selector (a.devices(), 0, kMaxInputs, 0, 2, true, false, true, false)
    {
        title.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        latency.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        for (auto* l : { &title, &latency, &load, &hint }) addAndMakeVisible (*l);
        hint.setColour (juce::Label::textColourId, juce::Colour (0xffe0b050));
        hint.setMinimumHorizontalScale (1.0f);
        for (auto* b : { &fast, &reset }) addAndMakeVisible (*b);
        fast.onClick = [this] { message = app.chooseLowLatency(); timerCallback(); };
        reset.onClick = [this] { app.resetDropouts(); timerCallback(); };
        view.setViewedComponent (&selector, false);
        view.setScrollBarsShown (true, false);
        addAndMakeVisible (view);
        setSize (640, 620);
        timerCallback();
        startTimerHz (4);
    }
    void paint (juce::Graphics& g) override { g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId)); }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        title.setBounds (r.removeFromTop (24));
        latency.setBounds (r.removeFromTop (32));
        load.setBounds (r.removeFromTop (22));
        hint.setBounds (r.removeFromTop (40));
        auto row = r.removeFromTop (30);
        fast.setBounds (row.removeFromLeft (260)); row.removeFromLeft (8);
        reset.setBounds (row.removeFromLeft (200));
        r.removeFromTop (10);
        view.setBounds (r);
        selector.setSize (view.getMaximumVisibleWidth(), std::max (selector.getHeight(), 100));
    }

private:
    void timerCallback() override
    {
        const auto i = app.info();
        auto ms = [&i] (int s) { return juce::String (i.ms (s), 1) + " ms"; };
        if (i.device.isEmpty())
        {
            title.setText (U ("Kein Audiogerät offen"), juce::dontSendNotification);
            latency.setText ("-", juce::dontSendNotification);
        }
        else
        {
            title.setText (i.type + U (" · ") + i.device + U (" · ") + juce::String (i.sampleRate / 1000.0, 1) + U (" kHz · ") + juce::String (i.buffer) + " Samples", juce::dontSendNotification);
            const int total = i.latencyIn + i.latencyOut;
            latency.setText (i.latencyIn > 0 ? U ("Latenz ") + ms (total) + U ("  (Eingang ") + ms (i.latencyIn) + U (", Ausgang ") + ms (i.latencyOut) + ")"
                                             : U ("Latenz Ausgang ") + ms (i.latencyOut), juce::dontSendNotification);
            latency.setColour (juce::Label::textColourId, juce::Colour (i.ms (total) < 5.0 ? 0xff7ccf8a : 0xffe0b050));
        }
        auto& p = app.processor();
        const int drops = app.dropouts(), plug = p.pluginLatency();
        load.setText (U ("Auslastung ") + juce::String (juce::roundToInt (p.perf.load.load() * 100)) + U (" %  ·  Aussetzer ") + juce::String (drops)
                          + (plug > 0 ? U ("  ·  zusätzlich durch Plugins ") + ms (plug) : juce::String()), juce::dontSendNotification);
        juce::String h = message;
        if (h.isEmpty())
        {
           #if JUCE_WINDOWS
            if (i.type != "ASIO") h = U ("Für unter 5 ms brauchst du den ASIO-Treiber deines Audiogeräts. Ist er installiert, klick auf „Niedrigste Latenz einstellen“.");
            else
           #endif
            if (drops > 3) h = U ("Es gab Aussetzer. Stell den Puffer eine Stufe größer, dann knackst es nicht mehr.");
        }
        hint.setText (h, juce::dontSendNotification);
    }
    AudioApp& app;
    juce::Label title, latency, load, hint;
    juce::TextButton fast { U ("Niedrigste Latenz einstellen") }, reset { U ("Aussetzer zurücksetzen") };
    juce::AudioDeviceSelectorComponent selector;
    juce::Viewport view;
    juce::String message;
};
} // namespace

AudioApp::AudioApp (juce::PropertiesFile& s) : settings (s)
{
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    proc = std::make_unique<StudioProcessor>();
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);

    // 1) Gerät öffnen
    const bool current = settings.getValue ("audioSetupVersion") == kSetupVersion;
    auto saved = settings.getXmlValue ("audioSetup");
    if (current && saved) dm.initialise (kMaxInputs, 2, saved.get(), true);
    else
    {
        // Erster Start (oder Einstellungen aus der Zeit vor ASIO): schnellstes Gerät suchen
        if (chooseLowLatency().isNotEmpty() && dm.getCurrentAudioDevice() == nullptr) dm.initialiseWithDefaultDevices (0, 2);
        settings.setValue ("audioSetupVersion", kSetupVersion);
    }

    // 2) Prozessor auf Takt und Puffer des Geräts einstellen, dann das Projekt laden: so werden große
    //    Plugins nur einmal vorbereitet
    if (auto* d = dm.getCurrentAudioDevice())
        proc->setRateAndBufferSizeDetails (d->getCurrentSampleRate(), d->getCurrentBufferSizeSamples());
    else
        proc->setRateAndBufferSizeDetails (48000, 128);
    proc->prepareToPlay (proc->getSampleRate(), proc->getBlockSize());
    juce::MemoryBlock data;
    if (data.fromBase64Encoding (settings.getValue ("filterState")) && data.getSize() > 0)
        proc->setStateInformation (data.getData(), (int) data.getSize());

    proc->showAudioSettings = [this] { showSettings(); };
    proc->inputDelay = [this] { const auto i = info(); return i.latencyIn + i.latencyOut; };
    proc->audioStatus = [this]
    {
        const auto i = info();
        auto* o = new juce::DynamicObject();
        o->setProperty ("type", i.type); o->setProperty ("dev", i.device); o->setProperty ("buf", i.buffer); o->setProperty ("sr", i.sampleRate);
        o->setProperty ("ms", std::round (i.ms (i.latencyIn + i.latencyOut) * 10) / 10);
        o->setProperty ("out", std::round (i.ms (i.latencyOut) * 10) / 10);
        o->setProperty ("cpu", juce::roundToInt (proc->perf.load.load() * 100));
        o->setProperty ("drop", dropouts());
        juce::Array<juce::var> in; for (auto& n : i.inputs) in.add (n);
        o->setProperty ("in", in);
        return juce::var (o);
    };

    // 3) los
    player.setProcessor (proc.get());
    dm.addMidiInputDeviceCallback ({}, &player);
    dm.addAudioCallback (this);
    dm.addChangeListener (this);
    knownMidi.addLines (settings.getValue ("midiSeen"));
    openMidiInputs();
    midiWatch = juce::MidiDeviceListConnection::make ([this] { openMidiInputs(); });
}

AudioApp::~AudioApp()
{
    if (dialog) delete dialog.getComponent();
    midiWatch.reset();
    dm.removeChangeListener (this);
    dm.removeMidiInputDeviceCallback ({}, &player);
    dm.removeAudioCallback (this);
    dm.closeAudioDevice();
    player.setProcessor (nullptr);
    proc->audioStatus = nullptr; proc->showAudioSettings = nullptr;
    proc = nullptr;
}

// Jeden MIDI-Eingang beim ersten Auftauchen einschalten; später zählt, was im Fenster eingestellt ist
void AudioApp::openMidiInputs()
{
    for (auto& d : juce::MidiInput::getAvailableDevices())
        if (! knownMidi.contains (d.identifier)) { knownMidi.add (d.identifier); dm.setMidiInputDeviceEnabled (d.identifier, true); }
    settings.setValue ("midiSeen", knownMidi.joinIntoString ("\n"));
}

int AudioApp::bestBuffer (const juce::Array<int>& sizes, int fallback)
{
    // 64 Samples sind 1,3 ms je Richtung bei 48 kHz. Kleiner bringt kaum noch etwas, kostet aber viel Rechenzeit.
    int best = 0;
    for (int s : sizes) if (s >= 64 && s <= 256 && (best == 0 || s < best)) best = s;
    return best > 0 ? best : fallback;
}

int AudioApp::deviceScore (const juce::String& name)
{
    // Aufsätze auf den Windows-Treiber sind kein echtes ASIO: nur nehmen, wenn es nichts Besseres gibt
    for (auto* s : { "ASIO4ALL", "FlexASIO", "Generic Low Latency", "FL Studio ASIO", "Realtek", "Built-in", "WASAPI", "DirectX", "Full Duplex", "Voicemeeter", "ReaRoute" })
        if (name.containsIgnoreCase (s)) return 0;
    return 1;
}

juce::String AudioApp::tryType (const juce::String& type)
{
    juce::AudioIODeviceType* t = nullptr;
    for (auto* x : dm.getAvailableDeviceTypes()) if (x->getTypeName() == type) t = x;
    if (t == nullptr) return type + U (" ist nicht verfügbar");
    t->scanForDevices();
    const bool asio = type == "ASIO";
    auto names = t->getDeviceNames (false);
    if (names.isEmpty()) return asio ? U ("Kein ASIO-Treiber gefunden. Installiere den Treiber vom Hersteller deines Audiogeräts.") : U ("Kein Gerät gefunden");
    if (asio)
    {
        juce::StringArray sorted;
        for (int score : { 1, 0 }) for (auto& n : names) if (deviceScore (n) == score) sorted.add (n);
        names = sorted;
    }
    else { const auto def = names[std::max (0, t->getDefaultDeviceIndex (false))]; names.clear(); names.add (def); }

    juce::String err;
    dm.setCurrentAudioDeviceType (type, true);
    for (auto& n : names)
    {
        juce::AudioDeviceManager::AudioDeviceSetup s;
        s.outputDeviceName = n;
        s.inputDeviceName = asio ? n : juce::String();      // zwei getrennte Geräte koppeln kostet Latenz: Eingang dann von Hand wählen
        s.useDefaultInputChannels = false;
        if (asio) s.inputChannels.setRange (0, kMaxInputs, true);
        s.useDefaultOutputChannels = true;
        s.sampleRate = 0; s.bufferSize = 0;                 // erst mit dem Takt öffnen, den das Gerät gerade hat
        err = dm.setAudioDeviceSetup (s, true);
        auto* d = dm.getCurrentAudioDevice();
        if (err.isNotEmpty() || d == nullptr) { if (err.isEmpty()) err = U ("Gerät lässt sich nicht öffnen: ") + n; continue; }
        const int want = bestBuffer (d->getAvailableBufferSizes(), d->getCurrentBufferSizeSamples());
        if (want != d->getCurrentBufferSizeSamples())
        {
            const int before = d->getCurrentBufferSizeSamples();
            dm.getAudioDeviceSetup (s); s.bufferSize = want;
            if (dm.setAudioDeviceSetup (s, true).isNotEmpty() || dm.getCurrentAudioDevice() == nullptr)
            { s.bufferSize = before; err = dm.setAudioDeviceSetup (s, true); }
        }
        if (dm.getCurrentAudioDevice() != nullptr) return {};
    }
    return err;
}

juce::String AudioApp::chooseLowLatency()
{
    if (dm.getCurrentAudioDevice() == nullptr && dm.getCurrentAudioDeviceType().isEmpty()) dm.getAvailableDeviceTypes();
   #if JUCE_WINDOWS
    const auto first = tryType ("ASIO");
    if (first.isEmpty()) return {};
    for (auto* t : { "Windows Audio (Low Latency Mode)", "Windows Audio" })
        if (tryType (t).isEmpty()) return first;             // läuft, aber ohne ASIO: Grund anzeigen
    return first;
   #else
    juce::String err;
    for (auto* t : dm.getAvailableDeviceTypes()) { err = tryType (t->getTypeName()); if (err.isEmpty()) break; }
    return err;
   #endif
}

AudioApp::Info AudioApp::info()
{
    Info i;
    if (auto* d = dm.getCurrentAudioDevice())
    {
        i.type = d->getTypeName(); i.device = d->getName();
        i.sampleRate = d->getCurrentSampleRate(); i.buffer = d->getCurrentBufferSizeSamples();
        const auto act = d->getActiveInputChannels();
        const auto names = d->getInputChannelNames();
        for (int k = 0; k <= act.getHighestBit(); ++k) if (act[k]) i.inputs.add (k < names.size() ? names[k] : juce::String (k + 1));
        i.latencyIn = i.inputs.isEmpty() ? 0 : d->getInputLatencyInSamples();
        i.latencyOut = d->getOutputLatencyInSamples();
        i.xruns = std::max (0, d->getXRunCount());
    }
    return i;
}

int AudioApp::dropouts()
{
    auto* d = dm.getCurrentAudioDevice();
    const int x = d ? std::max (0, d->getXRunCount()) : 0, late = proc->perf.late.load();
    if (x < xrunBase) xrunBase = 0;              // Gerät neu geöffnet: Zähler beginnt von vorn
    if (late < lateBase) lateBase = 0;
    return std::max (x - xrunBase, late - lateBase);
}

void AudioApp::resetDropouts()
{
    auto* d = dm.getCurrentAudioDevice();
    xrunBase = d ? std::max (0, d->getXRunCount()) : 0; lateBase = proc->perf.late.load();
}

void AudioApp::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext& c)
{
    proc->engine().setLiveInput (in, numIn);
    player.audioDeviceIOCallbackWithContext (nullptr, 0, out, numOut, n, c);
}

void AudioApp::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    proc->engine().setWorkgroup (d->getWorkgroup());
    player.audioDeviceAboutToStart (d);
}

void AudioApp::audioDeviceStopped() { player.audioDeviceStopped(); }

void AudioApp::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (auto xml = dm.createStateXml()) settings.setValue ("audioSetup", xml.get());
}

void AudioApp::saveState()
{
    changeListenerCallback (nullptr);
    juce::MemoryBlock data;
    proc->getStateInformation (data);
    settings.setValue ("filterState", data.toBase64Encoding());
    settings.saveIfNeeded();
}

void AudioApp::showSettings()
{
    if (dialog) { dialog->toFront (true); return; }
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new AudioPanel (*this));
    o.dialogTitle = "Audio und MIDI";
    o.dialogBackgroundColour = juce::Colour (0xff12221a);
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    dialog = o.launchAsync();
}
