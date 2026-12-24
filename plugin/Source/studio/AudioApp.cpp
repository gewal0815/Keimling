#include "AudioApp.h"
#include "RtPool.h"

namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }
constexpr int kMaxInputs = 64;
constexpr const char* kSetupVersion = "3";      // ab 2: ASIO mit kleinem Puffer als Vorgabe; ab 3: Puffer auch unter 64, wenn der Treiber sonst über 5 ms bleibt
constexpr double kGoalMs = 5.0;

// ---------------- Fenster „Audio und MIDI“ ----------------
class AudioPanel : public juce::Component, private juce::Timer
{
public:
    explicit AudioPanel (AudioApp& a)
        : app (a), selector (a.devices(), 0, kMaxInputs, 0, 2, true, false, true, false)
    {
        title.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        latency.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        for (auto* l : { &title, &latency, &load, &cause, &hint }) addAndMakeVisible (*l);
        hint.setColour (juce::Label::textColourId, juce::Colour (0xffe0b050));
        hint.setMinimumHorizontalScale (1.0f);
        for (auto* b : { &fast, &driver, &reset }) addAndMakeVisible (*b);
        fast.onClick = [this] { message = app.chooseLowLatency(); timerCallback(); };
        driver.onClick = [this]
        {
            // Das Fenster des Treibers blockiert oft: solange keine Klicks in unsere Fenster lassen
            juce::Component shield;
            shield.setOpaque (true);
            shield.addToDesktop (0);
            shield.enterModalState();
            app.openDriverPanel();
            message.clear(); timerCallback();
        };
        reset.onClick = [this] { app.resetDropouts(); timerCallback(); };
        view.setViewedComponent (&selector, false);
        view.setScrollBarsShown (true, false);
        addAndMakeVisible (view);
        setSize (640, 680);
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
        cause.setBounds (r.removeFromTop (40));
        hint.setBounds (r.removeFromTop (62));
        auto row = r.removeFromTop (30);
        fast.setBounds (row.removeFromLeft (220)); row.removeFromLeft (8);
        if (driver.isVisible()) { driver.setBounds (row.removeFromLeft (180)); row.removeFromLeft (8); }
        reset.setBounds (row.removeFromLeft (180));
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
            latency.setColour (juce::Label::textColourId, juce::Colour (i.ms (total) < kGoalMs ? 0xff7ccf8a : 0xffe0b050));
        }
        auto& p = app.processor();
        const int drops = app.dropouts(), loading = app.dropoutsWhileLoading(), plug = p.pluginLatency();
        if (driver.isVisible() != i.panel) { driver.setVisible (i.panel); resized(); }
        const auto last = app.recent();
        load.setText (U ("Auslastung ") + juce::String (juce::roundToInt (p.perf.load.load() * 100)) + U (" %  ·  Aussetzer ") + juce::String (drops)
                          + (loading > 0 ? U (" (davon ") + juce::String (loading) + U (" beim Laden)") : juce::String())
                          + (drops > 0 ? U (", letzte Minute ") + juce::String (last.all) : juce::String())
                          + (plug > 0 ? U ("  ·  zusätzlich durch Plugins ") + ms (plug) : juce::String()), juce::dontSendNotification);
        const auto c = app.causes();
        const auto drv = app.driver();
        cause.setText (c.longestMs <= 0 ? juce::String()
                          : U ("Längster Block ") + juce::String (c.longestMs, 2) + " von " + juce::String (i.ms (i.buffer), 2) + " ms"
                            + (c.computing + c.interrupted + c.driver > 0 ? U ("  ·  Ursache: Rechenzeit ") + juce::String (c.computing) + U (", vom System unterbrochen ") + juce::String (c.interrupted) + U (", nur Treiber ") + juce::String (c.driver) : juce::String())
                            + U ("\nLängste Pause zwischen zwei Blöcken ") + juce::String (drv.longestGapMs, 2) + U (" ms  ·  Gerät gestartet ") + juce::String (drv.starts) + U ("-mal")
                            + (drv.boosted ? juce::String() : U ("  ·  Windows gibt dem Audio keinen Vorrang")),
                       juce::dontSendNotification);
        hint.setText (message.isNotEmpty() ? message : app.advice(), juce::dontSendNotification);
    }
    AudioApp& app;
    juce::Label title, latency, load, cause, hint;
    juce::TextButton fast { U ("Niedrigste Latenz einstellen") }, driver { U ("Treiber-Einstellungen …") }, reset { U ("Aussetzer zurücksetzen") };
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
    st::prepareAudioBoost();
    const auto version = settings.getValue ("audioSetupVersion");
    auto saved = settings.getXmlValue ("audioSetup");
    if (saved && (version == kSetupVersion || version == "2"))
    {
        dm.initialise (kMaxInputs, 2, saved.get(), true);
        // Einmalig: Einstellungen der Vorversion, die über 5 ms liegen, neu abstimmen. Das gewählte Gerät bleibt.
        if (version == "2" && dm.getCurrentAudioDevice() != nullptr) { if (tooSlow (info())) tune(); settings.setValue ("audioSetupVersion", kSetupVersion); }
    }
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
        o->setProperty ("drop", dropouts()); o->setProperty ("dropLoad", dropoutsWhileLoading());
        const auto last = recent();
        o->setProperty ("dropNow", last.all); o->setProperty ("why", last.name());
        o->setProperty ("slow", tooSlow (i)); o->setProperty ("tip", advice());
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
        tune();
        if (dm.getCurrentAudioDevice() != nullptr) return {};
    }
    return err;
}

bool AudioApp::tooSlow (const Info& i) { return i.buffer > 0 && i.ms (i.latencyIn + i.latencyOut) >= kGoalMs; }

bool AudioApp::setBuffer (int size)
{
    auto* d = dm.getCurrentAudioDevice();
    const int before = d ? d->getCurrentBufferSizeSamples() : 0;
    // Zweiter Versuch: hat sich die Vorgabe des Treibers seit dem letzten Öffnen geändert, nimmt JUCE beim ersten Mal diese statt unserer
    for (int k = 0; k < 2; ++k)
    {
        d = dm.getCurrentAudioDevice();
        if (d != nullptr && d->getCurrentBufferSizeSamples() == size) return true;
        juce::AudioDeviceManager::AudioDeviceSetup s;
        dm.getAudioDeviceSetup (s); s.bufferSize = size;
        if (dm.setAudioDeviceSetup (s, true).isNotEmpty() || dm.getCurrentAudioDevice() == nullptr)
        {
            s.bufferSize = before;
            dm.setAudioDeviceSetup (s, true);
            return false;
        }
    }
    d = dm.getCurrentAudioDevice();
    return d != nullptr && d->getCurrentBufferSizeSamples() == size;
}

void AudioApp::tune()
{
    auto* d = dm.getCurrentAudioDevice();
    if (d == nullptr) return;
    tuned = true;
    const auto sizes = d->getAvailableBufferSizes();
    const int start = bestBuffer (sizes, d->getCurrentBufferSizeSamples());
    if (! setBuffer (start) || ! tooSlow (info())) return;
    // Manche Treiber rechnen viel eigene Reserve dazu: dann bis 32 Samples hinunter, aber nur, wenn das unter 5 ms führt
    for (int i = sizes.size(); --i >= 0;)
        if (sizes[i] < start && sizes[i] >= 32 && setBuffer (sizes[i]) && ! tooSlow (info())) return;
    setBuffer (start);
}

void AudioApp::openDriverPanel()
{
    auto* d = dm.getCurrentAudioDevice();
    if (d == nullptr || ! d->hasControlPanel() || ! d->showControlPanel()) return;      // false: der Treiber meldet Änderungen selbst
    // Neu öffnen mit dem, was jetzt im Treiber steht, nicht mit unserem alten Puffer
    juce::AudioDeviceManager::AudioDeviceSetup s;
    dm.getAudioDeviceSetup (s);
    const auto before = s;
    s.bufferSize = 0; s.sampleRate = 0;
    dm.closeAudioDevice();
    if (dm.setAudioDeviceSetup (s, true).isNotEmpty()) dm.setAudioDeviceSetup (before, true);
}

juce::String AudioApp::advice()
{
    const auto i = info();
    if (i.device.isEmpty()) return {};
    if (tooSlow (i))
    {
       #if JUCE_WINDOWS
        if (i.type != "ASIO") return U ("Für unter 5 ms brauchst du den ASIO-Treiber deines Audiogeräts. Ist er installiert, klick auf „Niedrigste Latenz einstellen“.");
       #endif
        if (i.type == "ASIO" && deviceScore (i.device) == 0)
            return i.device + U (" ist nicht der Treiber eines Audiogeräts, sondern ein Umweg über Windows. Wähle unten den ASIO-Treiber vom Hersteller deines Geräts.");
        if (i.smaller && ! tuned) return U ("Klick auf „Niedrigste Latenz einstellen“, dann nimmt Keimling einen kleineren Puffer.");
        if (i.panel && i.buffer > 64)
            return U ("Dein Treiber gibt ") + juce::String (i.buffer) + U (" Samples vor, das lässt sich nur in seinem eigenen Fenster ändern. Klick auf „Treiber-Einstellungen“, stell den Puffer auf 64 oder 32 Samples und, falls vorhanden, den Modus auf „Low Latency“.");
        if (i.panel)
            return U ("Der Puffer ist schon klein, der Treiber rechnet aber eigene Reserve dazu. Klick auf „Treiber-Einstellungen“ und stell den Modus auf „Low Latency“ oder die Reserve (Safe Mode, USB-Puffer) kleiner. Reicht das nicht, nimm dort 32 Samples.");
    }
    const auto last = recent();
    if (last.all - last.loading > 3)
    {
        const auto c = last.why;
        if (c.computing >= c.interrupted && c.computing >= c.driver)
            return U ("Die Spuren brauchen zu viel Rechenzeit für diesen Puffer. Friere Spuren mit großen Plugins ein (Rechtsklick) oder stell den Puffer eine Stufe größer.");
       #if JUCE_WINDOWS
        if (c.interrupted >= c.driver)
            return U ("Windows hat die Audio-Berechnung unterbrochen, die Spuren selbst sind schnell genug. Stell den Energiemodus auf „Beste Leistung“ und steck das Netzteil ein. Hilft das nicht, nimm 128 Samples.");
       #endif
        return U ("Die Spuren sind schnell genug, die Störung kommt vom Treiber oder vom USB-Anschluss. Schließ das Gerät direkt am Computer an, nicht über einen Hub. Hilft das nicht, nimm den Treiber-Modus „Standard“ oder 128 Samples.");
    }
    return {};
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
        i.panel = d->hasControlPanel();
        for (int s : d->getAvailableBufferSizes()) i.smaller |= s >= 32 && s < i.buffer;
    }
    return i;
}

int AudioApp::dropouts() { return drops[0].count() + drops[1].count(); }
int AudioApp::dropoutsWhileLoading() { return drops[1].count(); }
void AudioApp::resetDropouts() { for (auto& d : drops) { d.driver.store (0); d.late.store (0); d.interrupted.store (0); } longest.store (0); gap.store (0); marks.clear(); }

AudioApp::Mark AudioApp::mark() const { return { juce::Time::getMillisecondCounterHiRes() / 1000.0, drops[0].count() + drops[1].count(), drops[1].count(), causes() }; }

AudioApp::Recent AudioApp::recent()
{
    const auto now = mark();
    if (marks.empty()) marks.push_back ({ now.time, 0, 0, {} });
    if (now.time - marks.back().time >= 1.0) marks.push_back (now);
    while (marks.size() > 2 && now.time - marks[1].time >= 60.0) marks.pop_front();
    const auto& then = marks.front();
    auto d = [] (int a, int b) { return std::max (0, a - b); };
    return { d (now.all, then.all), d (now.loading, then.loading),
             { d (now.c.computing, then.c.computing), d (now.c.interrupted, then.c.interrupted), d (now.c.driver, then.c.driver), now.c.longestMs } };
}

juce::String AudioApp::Recent::name() const
{
    if (all == 0) return {};
    if (loading * 2 > all) return U ("beim Laden");
    if (why.computing >= why.interrupted && why.computing >= why.driver) return U ("Rechenzeit");
    return why.interrupted >= why.driver ? U ("System unterbricht") : U ("Treiber/USB");
}

AudioApp::Causes AudioApp::causes() const
{
    const auto& d = drops[0];
    const int late = d.late.load(), paused = std::min (late, d.interrupted.load());
    return { late - paused, paused, std::max (0, d.driver.load() - late), longest.load() * 1000.0f };
}

void AudioApp::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext& c)
{
    // Nicht jeder Treiber gibt seinem Thread Audio-Vorrang, und mancher wechselt den Thread im laufenden Betrieb
    if (const auto id = juce::Thread::getCurrentThreadId(); id != audioThread) { audioThread = id; workPerSec = 0; boosted.store (st::boostAudioThread()); }
    const auto t0 = juce::Time::getHighResolutionTicks();
    if (lastStart != 0 && settle <= 0)
        if (const auto since = (float) juce::Time::highResolutionTicksToSeconds (t0 - lastStart); since > gap.load()) gap.store (since);
    lastStart = t0;
    const double w0 = st::threadWork();
    proc->engine().setLiveInput (in, numIn);
    player.audioDeviceIOCallbackWithContext (nullptr, 0, out, numOut, n, c);

    // Aussetzer zählen. In der ersten Sekunde nach dem Öffnen melden Treiber Anlauf-Störungen, die niemand hört.
    // Beim Laden eines Plugins getrennt zählen: das verrät, ob der Puffer zu klein ist oder ein Plugin stört.
    const int x = device->getXRunCount();
    const int byDriver = std::max (0, x - lastXruns);
    const double secs = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0), limit = n / std::max (1.0, (double) rate);
    const double work = st::threadWork() - w0;
    // Ohne Unterbrechung ist die Rechenzeit so lang wie die Uhrzeit. Daraus ergibt sich die Einheit von threadWork().
    if (secs > 20e-6) workPerSec = std::max (workPerSec * 0.9999, std::min (work / secs, workPerSec > 0 ? workPerSec * 1.05 : 1e12));
    const bool own = secs > limit, interrupted = own && workPerSec > 0 && work / workPerSec < secs * 0.6;
    lastXruns = x;
    if (proc->pluginHost().busy.load() > 0) loadHold = rate / 2; else loadHold = std::max (0, loadHold - n);
    if (settle > 0) { settle -= n; return; }
    if (loadHold <= 0 && secs > longest.load()) longest.store ((float) secs);
    if (byDriver > 0 || own)
    {
        auto& d = drops[loadHold > 0 ? 1 : 0];
        d.driver.fetch_add (byDriver); d.late.fetch_add (own ? 1 : 0); d.interrupted.fetch_add (interrupted ? 1 : 0);
    }
}

void AudioApp::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    device = d; rate = juce::roundToInt (d->getCurrentSampleRate());
    lastXruns = d->getXRunCount(); settle = rate; audioThread = {}; lastStart = 0; starts.fetch_add (1);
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
