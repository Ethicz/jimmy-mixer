#pragma once
// How much memory Jimmy Mixer really uses: this process and every process it started (the window's WebView2
// processes, one effects host per channel with effects, a plugin scan). Numbers are each process's private
// working set, the same figure Task Manager's Memory column shows. Read only; nothing is changed.

#include <JuceHeader.h>

#include <vector>

namespace jm::win {

struct ProcMem {
    uint32_t pid = 0, parent = 0;
    juce::String exe; // file name, lower case (e.g. "msedgewebview2.exe")
    double mb = 0;
};

/** This process first, then everything under it. Cheap (one process snapshot); call it on demand. */
std::vector<ProcMem> processTree();

} // namespace jm::win
