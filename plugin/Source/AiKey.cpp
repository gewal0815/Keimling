// The OpenRouter key of this computer: DPAPI on Windows, keychain on macOS. In its own file
// because the system headers bring names (Chord, for one) that clash with the engine.
#include "Ai.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <wincrypt.h>
 #pragma comment (lib, "crypt32.lib")
#elif JUCE_MAC
 #include <Security/Security.h>
#endif

namespace ai::key {
static std::atomic<int> keyKnown { -1 };   // -1 = not looked yet
void forget() { keyKnown = -1; }

#if JUCE_MAC
static CFMutableDictionaryRef query()
{
    auto* q = CFDictionaryCreateMutable (nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue (q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue (q, kSecAttrService, CFSTR ("Keimling OpenRouter"));
    CFDictionarySetValue (q, kSecAttrAccount, CFSTR ("keimling"));
    return q;
}
static bool look()
{
    auto* q = query();
    const bool found = SecItemCopyMatching (q, nullptr) == errSecSuccess;
    CFRelease (q);
    return found;
}
juce::String load()
{
    auto* q = query();
    CFDictionarySetValue (q, kSecReturnData, kCFBooleanTrue);
    CFTypeRef data = nullptr;
    juce::String out;
    if (SecItemCopyMatching (q, &data) == errSecSuccess && data != nullptr)
    {
        auto* d = (CFDataRef) data;
        out = juce::String::fromUTF8 ((const char*) CFDataGetBytePtr (d), (int) CFDataGetLength (d));
        CFRelease (data);
    }
    CFRelease (q);
    return out;
}
static bool store (const juce::String& k)
{
    auto* q = query();
    SecItemDelete (q);
    bool ok = true;
    if (k.isNotEmpty())
    {
        auto* d = CFDataCreate (nullptr, (const UInt8*) k.toRawUTF8(), (CFIndex) k.getNumBytesAsUTF8());
        CFDictionarySetValue (q, kSecValueData, d);
        ok = SecItemAdd (q, nullptr) == errSecSuccess;
        CFRelease (d);
    }
    CFRelease (q);
    return ok;
}
#else
static juce::File file() { return folder().getChildFile ("ki.key"); }
static bool look() { return file().getSize() > 0; }
juce::String load()
{
    juce::MemoryBlock raw;
    if (! file().loadFileAsData (raw) || raw.getSize() == 0) return {};
   #if JUCE_WINDOWS
    DATA_BLOB in { (DWORD) raw.getSize(), (BYTE*) raw.getData() }, out {};
    if (! CryptUnprotectData (&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    const auto s = juce::String::fromUTF8 ((const char*) out.pbData, (int) out.cbData);
    SecureZeroMemory (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return s;
   #else
    return raw.toString();
   #endif
}
static bool store (const juce::String& k)
{
    if (k.isEmpty()) return file().deleteFile();
    folder().createDirectory();
   #if JUCE_WINDOWS
    DATA_BLOB in { (DWORD) k.getNumBytesAsUTF8(), (BYTE*) k.toRawUTF8() }, out {};
    if (! CryptProtectData (&in, L"Keimling", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    const bool ok = file().replaceWithData (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return ok;
   #else
    file().deleteFile();
    file().create();
    juce::ChildProcess p;   // only this user may read it, before the key goes in
    if (! p.start (juce::StringArray { "chmod", "600", file().getFullPathName() }) || ! p.waitForProcessToFinish (2000)) return false;
    juce::FileOutputStream o (file());
    return o.openedOk() && o.write (k.toRawUTF8(), k.getNumBytesAsUTF8());
   #endif
}
#endif

bool present()
{
    int k = keyKnown.load();
    if (k < 0) keyKnown = k = look() ? 1 : 0;
    return k == 1;
}
bool save (const juce::String& text)
{
    const auto k = text.trim();
    if (k.length() > 400 || k.containsAnyOf (" \r\n\t\"")) return false;
    const bool ok = store (k);
    keyKnown = -1;
    return ok;
}
} // namespace ai::key
