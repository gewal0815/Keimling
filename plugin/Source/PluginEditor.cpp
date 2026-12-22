#include "PluginEditor.h"
#include "BinaryData.h"

// Antworten als Base64 (UTF-8) übertragen: manche Web-Views verlieren sonst Sonderzeichen.
static juce::var pack (const juce::var& v)
{
    const auto json = juce::JSON::toString (v, true);
    return juce::Base64::toBase64 (json.toRawUTF8(), json.getNumBytesAsUTF8());
}

// Seite in reines ASCII umwandeln: Umlaute im HTML als &#...; und in Skripten als \u....
static std::string asciiPage (const char* data, int size)
{
    const juce::String src = juce::String::fromUTF8 (data, size);
    std::string out;
    out.reserve ((size_t) size + 1024);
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

static juce::WebBrowserComponent::Options makeOptions (KeimlingProcessor& p,
                                                       std::function<std::optional<juce::WebBrowserComponent::Resource> (const juce::String&)> provider)
{
    using WB = juce::WebBrowserComponent;
    return WB::Options {}
        .withBackend (WB::Options::Backend::webview2)
        .withWinWebView2Options (WB::Options::WinWebView2 {}
            .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("KeimlingWebView"))
            .withBackgroundColour (juce::Colour (0xff0b1610)))
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withResourceProvider (std::move (provider))
        .withNativeFunction ("cmd", [&p] (const juce::Array<juce::var>& args, WB::NativeFunctionCompletion done)
        {
            const auto name = args.size() > 0 ? args[0].toString() : juce::String();
            const auto a = args.size() > 1 ? args[1] : juce::var();
            done (pack (p.command (name, a)));
        });
}

KeimlingEditor::KeimlingEditor (KeimlingProcessor& p)
    : AudioProcessorEditor (p), proc (p), web (makeOptions (p, &KeimlingEditor::getResource))
{
    addAndMakeVisible (web);
    web.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    setResizable (true, true);
    setResizeLimits (900, 620, 2400, 1600);
    setSize (1180, 820);
    startTimerHz (30);
}

void KeimlingEditor::resized() { web.setBounds (getLocalBounds()); }

void KeimlingEditor::timerCallback()
{
    // Änderungen von außen (Automation, Laden eines Projekts) an die Oberfläche melden
    // Ein verdecktes Fenster bekommt nichts; beim Wiederzeigen alles neu schicken.
    const bool showing = isShowing();
    if (showing && ! wasShowing) lastSent = lastHarmony = -1;
    wasShowing = showing;
    if (! showing) return;
    const int v = proc.stateVersion();
    if (v != lastSent)
    {
        lastSent = v;
        web.emitEventIfBrowserIsVisible ("state", pack (proc.stateVar()));
    }
    const int h = proc.harmonyVersion();
    if (h != lastHarmony)
    {
        lastHarmony = h;
        web.emitEventIfBrowserIsVisible ("harmony", pack (proc.harmonyVar()));
    }
    // Abspielposition ca. 15x pro Sekunde, nur solange etwas läuft
    const auto pos = proc.positionVar();
    const bool running = (bool) pos["r"];
    if ((running && (++posTick % 2 == 0)) || running != lastRunning)
        web.emitEventIfBrowserIsVisible ("pos", pos);
    lastRunning = running;
}

std::optional<juce::WebBrowserComponent::Resource> KeimlingEditor::getResource (const juce::String& url)
{
    const auto path = url.fromFirstOccurrenceOf (juce::WebBrowserComponent::getResourceProviderRoot(), false, false);
    if (url == "/" || url.isEmpty() || path.isEmpty() || url.endsWith ("index.html"))
    {
        static const std::string page = asciiPage (BinaryData::index_html, BinaryData::index_htmlSize);
        std::vector<std::byte> data (page.size());
        std::memcpy (data.data(), page.data(), page.size());
        return juce::WebBrowserComponent::Resource { std::move (data), "text/html; charset=utf-8" };
    }
    return std::nullopt;
}

juce::AudioProcessorEditor* KeimlingProcessor::createEditor() { return new KeimlingEditor (*this); }
