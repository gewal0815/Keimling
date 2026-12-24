#pragma once
// The import of a song is heavy work: minutes on many cores and up to 2 GB of memory. The music must not notice.
#include "Song.h"

namespace song
{
int workers();                      // threads for heavy work. The other cores stay free for audio, driver and window.
void gentleThread();                // the calling thread steps back behind everything that plays or draws

// A program that can do the import on its own: its own memory, low priority, and gone when it is done.
// The app is one itself (started with kHelperFlag), a plugin inside a DAW has none.
inline constexpr const char* kHelperFlag = "--lied-trennen";
void setHelper (const juce::File& program);
juce::File helper();
// To be called first in such a program. False: started normally. Otherwise the work is done and the program should end.
bool runAsHelper (const juce::StringArray& args);
} // namespace song
