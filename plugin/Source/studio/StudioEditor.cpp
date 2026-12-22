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
    addAndMakeVisible (web);
    web.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    setResizable (true, true);
    setResizeLimits (900, 600, 3840, 2400);
    setSize (1440, 900);
    startTimerHz (30);
}

void StudioEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff0b1610)); }
void StudioEditor::resized() { web.setBounds (getLocalBounds()); }
void StudioEditor::timerCallback() { web.emitEventIfBrowserIsVisible ("tick", pack (proc.tickVar())); }
