#pragma once
// The engine's side of sending mixes to OBS: one shared memory area per mix (see MixShm.h).
#include <JuceHeader.h>

#include "MixShm.h"

namespace jm::obs {

class MixShare {
public:
    MixShare() = default;
    ~MixShare();
    MixShare(const MixShare&) = delete;
    MixShare& operator=(const MixShare&) = delete;

    /** Create slot `slot` (0..7) for a mix. False if Windows refused. */
    bool open(int slot, const juce::String& id, const juce::String& name, uint32_t rate);
    void setName(const juce::String& id, const juce::String& name);
    void close();
    jm_mix_shm* get() const { return shm; }
    int slot() const { return slotNo; }

private:
    jm_mix_shm* shm = nullptr;
    void* handle = nullptr; // Windows file mapping
    int slotNo = -1;
};

} // namespace jm::obs
