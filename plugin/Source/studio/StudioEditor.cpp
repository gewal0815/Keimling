#include "StudioEditor.h"
#include "BinaryData.h"

namespace
{
// Seite in reines ASCII umwandeln (manche Web-Views verlieren sonst Umlaute)
std::string asciiPage (const char* data, int size)
{
    const juce::String src = juce::String::fromUTF8 (data, size);
    std::string out; out.reserve ((size_t) size + 4096);
    bool inScript = false;
    for (auto p = src.getCharPointer(); ! p.isEmpty();)
    {
        if (p.compareUpTo (juce::CharPointer_ASCII ("<script"), 7) == 0) inScript = true;
        if (p.compareUpTo (juce::CharPointer_ASCII ("</script"), 8) == 0) inScript = false;
        const auto c = (juce::uint32) p.getAndAdvance();
        if (c < 128) { out.push_back ((char) c); continue; }
        if (inScript)
        {
            auto unit = [&out] (juce::uint32 u) { char b[8]; std::snprintf (b, sizeof b, "\\u%04x", (unsigned) u); out += b; };
            if (c > 0xffff) { const auto v = c - 0x10000; unit (0xd800 + (v >> 10)); unit (0xdc00 + (v & 0x3ff)); }
            else unit (c);
        }
        else out += "&#" + std::to_string (c) + ";";
    }
    return out;
}
constexpr int kChunk = 12000;   // unter der Nachrichtengrenze mancher Web-Views
} // namespace

// Antwort als Base64; zu große Antworten werden in Teile zerlegt und einzeln abgeholt
juce::var StudioEditor::pack (const juce::var& v)
{
    const auto json = juce::JSON::toString (v, true);
    auto b64 = juce::Base64::toBase64 (json.toRawUTF8(), json.getNumBytesAsUTF8());
    if (b64.length() <= kChunk) return b64;
    const int id = nextChunk++;
    chunks[id] = b64;
    if (chunks.size() > 16) chunks.erase (chunks.begin());
    return "CHUNK:" + juce::String (id) + ":" + juce::String ((b64.length() + kChunk - 1) / kChunk);
}

StudioEditor::StudioEditor (StudioProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      web (juce::WebBrowserComponent::Options {}
               .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
               .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2 {}
                    .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("KeimlingStudioWebView"))
                    .withBackgroundColour (juce::Colour (0xff0b1610)))
               .withNativeIntegrationEnabled()
               .withKeepPageLoadedWhenBrowserIsHidden()
               .withResourceProvider ([] (const juce::String& url) -> std::optional<juce::WebBrowserComponent::Resource>
               {
                   juce::ignoreUnused (url);
                   static const std::string page = asciiPage (BinaryData::studio_html, BinaryData::studio_htmlSize);
                   std::vector<std::byte> d (page.size());
                   std::memcpy (d.data(), page.data(), page.size());
                   return juce::WebBrowserComponent::Resource { std::move (d), "text/html" };
               })
               .withNativeFunction ("cmd", [this] (const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion done)
               {
                   const auto name = args.size() > 0 ? args[0].toString() : juce::String();
                   const auto a = args.size() > 1 ? args[1] : juce::var();
                   if (name == "chunk")
                   {
                       const int id = (int) a["id"], i = (int) a["i"];
                       auto it = chunks.find (id);
                       done (it == chunks.end() ? juce::var() : juce::var (it->second.substring (i * kChunk, (i + 1) * kChunk)));
                       return;
                   }
                   done (pack (proc.command (name, a)));
               }))
{
    auto styleBtn = [] (juce::TextButton& b)
    {
        b.setClickingTogglesState (false);
        b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1c2a22));
        b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff7ccf8a));
        b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffe3ede6));
        b.setColour (juce::TextButton::textColourOnId, juce::Colour (0xff0d1511));
    };
    bAudio.setTooltip (juce::String::fromUTF8 ("Audiogerät, Latenz, Ein- und Ausgänge, MIDI"));
    bAudio.onClick = [this] { if (proc.showAudioSettings) proc.showAudioSettings(); };
    for (auto* b : { &bKeim, &bArr, &bAdd, &bAudio }) { styleBtn (*b); addAndMakeVisible (*b); }
    bKeim.onClick = [this] { showKeimling (keimTrack); };
    bArr.onClick = [this] { showArrangement(); };
    bAdd.onClick = [this]
    {
        auto* o = new juce::DynamicObject(); o->setProperty ("inst", "keimling");
        auto r = proc.command ("addTrack", juce::var (o));
        if (r.isObject()) showKeimling (r["id"].toString());
    };
    trackBox.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff1c2a22));
    trackBox.setColour (juce::ComboBox::textColourId, juce::Colour (0xffe3ede6));
    trackBox.onChange = [this] { const int i = trackBox.getSelectedItemIndex(); if (i >= 0 && i < lastIds.size()) showKeimling (lastIds[i]); };
    addAndMakeVisible (trackBox);
    info.setColour (juce::Label::textColourId, juce::Colour (0xff93a89a));
    addAndMakeVisible (info);

    addChildComponent (web);
    web.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());

    proc.onSubRemoved = [this] (juce::AudioProcessor* p)
    {
        if (p == keimProc) { keimEditor.reset(); keimProc = nullptr; if (keimMode) showArrangement(); }
    };
    proc.onShowKeimling = [this] (const juce::String& id) { juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<StudioEditor> (this), id] { if (sp) sp->showKeimling (id); }); };

    setResizable (true, true);
    setResizeLimits (900, 600, 3000, 2000);
    setSize (1400, 880);
    refreshTrackBox();
    const auto ids = proc.keimlingTracks();
    if (ids.isEmpty()) showArrangement(); else showKeimling (ids[0]);
    startTimerHz (30);
}

StudioEditor::~StudioEditor()
{
    proc.onSubRemoved = nullptr;
    proc.onShowKeimling = nullptr;
    keimEditor.reset();
}

void StudioEditor::refreshTrackBox()
{
    juce::StringArray names;
    const auto ids = proc.keimlingTracks (&names);
    if (ids == lastIds && trackBox.getNumItems() == names.size()) return;
    lastIds = ids;
    trackBox.clear (juce::dontSendNotification);
    for (int i = 0; i < names.size(); ++i) trackBox.addItem (names[i], i + 1);
    const int sel = ids.indexOf (keimTrack);
    if (sel >= 0) trackBox.setSelectedItemIndex (sel, juce::dontSendNotification);
}

void StudioEditor::showKeimling (const juce::String& trackId)
{
    auto ids = proc.keimlingTracks();
    juce::String id = ids.contains (trackId) ? trackId : (ids.isEmpty() ? juce::String() : ids[0]);
    if (id.isEmpty())
    {
        // noch keine Keimling-Spur: eine anlegen
        auto* o = new juce::DynamicObject(); o->setProperty ("inst", "keimling");
        auto r = proc.command ("addTrack", juce::var (o));
        if (! r.isObject()) { showArrangement(); return; }
        id = r["id"].toString();
    }
    auto* kp = proc.keimlingFor (id);
    if (! kp) { showArrangement(); return; }
    if (kp != keimProc)
    {
        keimEditor.reset();
        keimProc = kp;
        keimEditor.reset (kp->createEditorIfNeeded());
        if (keimEditor) addAndMakeVisible (*keimEditor);
    }
    keimTrack = id;
    keimMode = true;
    web.setVisible (false);
    if (keimEditor) keimEditor->setVisible (true);
    refreshTrackBox();
    trackBox.setSelectedItemIndex (lastIds.indexOf (id), juce::dontSendNotification);
    resized(); repaint();
}

void StudioEditor::showArrangement()
{
    keimMode = false;
    if (keimEditor) keimEditor->setVisible (false);
    web.setVisible (true);
    resized(); repaint();
}

void StudioEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff0b1610));
    g.setColour (juce::Colour (0xff141f19));
    g.fillRect (0, 0, getWidth(), 34);
}

void StudioEditor::resized()
{
    auto r = getLocalBounds();
    auto bar = r.removeFromTop (34).reduced (6, 4);
    bKeim.setToggleState (keimMode, juce::dontSendNotification);
    bArr.setToggleState (! keimMode, juce::dontSendNotification);
    bKeim.setBounds (bar.removeFromLeft (110)); bar.removeFromLeft (4);
    bArr.setBounds (bar.removeFromLeft (120)); bar.removeFromLeft (16);
    trackBox.setVisible (keimMode && lastIds.size() > 1);
    if (trackBox.isVisible()) { trackBox.setBounds (bar.removeFromLeft (200)); bar.removeFromLeft (8); }
    bAdd.setVisible (keimMode);
    if (keimMode) { bAdd.setBounds (bar.removeFromLeft (140)); bar.removeFromLeft (8); }
    bAudio.setVisible (proc.audioStatus != nullptr);
    if (bAudio.isVisible()) { bAudio.setBounds (bar.removeFromRight (250)); bar.removeFromRight (8); }
    info.setBounds (bar);
    info.setText (juce::String::fromUTF8 (keimMode ? "Keimling spielt im Takt des Arrangements. Seine Noten können andere Spuren und VST3-Instrumente spielen (Arrangement → Spur-Menü → MIDI-Quelle)."
                                                   : "Arrangement · F3 Mixer · Leertaste Play · R Aufnahme: Noten, Controller und Reglerbewegungen"), juce::dontSendNotification);
    web.setBounds (r);
    if (keimEditor) keimEditor->setBounds (r);
}

void StudioEditor::timerCallback()
{
    refreshTrackBox();
    if (proc.audioStatus && --audioTick < 0)
    {
        audioTick = 10;
        const auto a = proc.audioStatus();
        const int drops = (int) a["drop"];
        bAudio.setButtonText (a["dev"].toString().isEmpty() ? juce::String::fromUTF8 ("Audiogerät wählen")
            : a["type"].toString().replace ("Windows Audio", "Windows").upToFirstOccurrenceOf (" (", false, false) + juce::String::fromUTF8 (" · ") + a["ms"].toString()
              + juce::String::fromUTF8 (" ms · CPU ") + a["cpu"].toString() + " %" + (drops > 0 ? juce::String::fromUTF8 (" · Aussetzer ") + juce::String (drops) : juce::String()));
    }
    if (keimMode && keimProc && proc.keimlingFor (keimTrack) != keimProc) { keimEditor.reset(); keimProc = nullptr; showKeimling ({}); }
    if (! keimMode) web.emitEventIfBrowserIsVisible ("tick", pack (proc.tickVar()));
}
