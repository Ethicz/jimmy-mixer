#pragma once
// Plugin sandboxing. Each channel's effect chain runs in its own helper process ("FX host"), started from
// this same .exe with --fx-host. If a plugin crashes or hangs, only that host dies: the mixer keeps running,
// the channel's audio passes through dry, and the UI can name the plugin that was running when it died.
//
// Audio path (no added latency): the engine writes a 5 ms block into shared memory and signals the host;
// all channels' hosts work in parallel; the engine collects the results before the block is due.
// Control path (load plugins, states, editor windows): JSON messages through a second shared-memory area.
//
// Security: the shared memory and events have random 128-bit names and an ACL that only lets the current
// user in; the host only loads plugins the mixer's own scan found, and exits when the mixer goes away.

#include <JuceHeader.h>

#include <set>

#include "AudioCore.h"
#include "fx/Builtins.h"
#include "ipc/Shm.h"

namespace jm::sandbox {

constexpr uint32_t kMagic = 0x4a4d5342; // "JMSB"
constexpr int kMaxSlots = 16;
constexpr size_t kCtlBytes = 16u * 1024u * 1024u;

/** Lives in shared memory. Plain atomics + floats only. */
struct AudioArea {
    std::atomic<uint32_t> magic;
    std::atomic<uint32_t> quit;
    std::atomic<uint64_t> req;        // engine: block number sent
    std::atomic<uint64_t> done;       // host: block number finished
    std::atomic<uint32_t> bypassMask; // bit i = slot i bypassed (engine writes, host reads every block)
    std::atomic<int32_t> current;     // slot being processed right now, -1 = none (names the culprit after a crash)
    std::atomic<int32_t> loading;     // slot being loaded / having its editor opened, -1 = none
    std::atomic<uint32_t> changes;    // host bumps when any plugin parameter changes (autosave hint)
    std::atomic<uint32_t> hostPid;
    std::atomic<uint32_t> wantSpectrum;  // engine: the panel is showing this channel's EQ analyzer
    std::atomic<float> tele[kMaxSlots][fx::tele::kSize]; // built-in effects' meters and analyzer (see fx::tele)
    float audio[2][kBlock];
};

struct CtlArea {
    std::atomic<uint64_t> req, done;
    std::atomic<uint32_t> len;
    char data[1]; // kCtlBytes - header
};

/** Engine side: one per channel that has effects. */
class Chain {
public:
    static std::shared_ptr<Chain> start(juce::String& error);
    ~Chain();

    // ---- audio thread ----
    /** Hand this block to the host. Does nothing if the host is busy or dead. */
    void begin(const float* L, const float* R);
    /** Collect the processed block into L/R. false = not ready in time (L/R keep the dry audio). */
    bool finish(float* L, float* R, double deadlineMs);

    // ---- message thread ----
    void setBypassMask(uint32_t m) { audio->bypassMask.store(m, std::memory_order_relaxed); }
    /** Synchronous request/response; returns an object with ok=false on timeout or a dead host. */
    juce::var control(const juce::var& request, int timeoutMs);
    /** Checks the process. Once it has died, crashed() is true and culprit() names the slot. */
    bool isAlive();
    bool crashed() const { return dead.load(); }
    /** Index of the slot that was running when the host died (-1 = unknown). */
    int culprit() const { return lastCulprit; }
    bool hung() const { return lateStreak.load() > 400; } // ~2 s of blocks without an answer
    /** Kill a hung host and record it as crashed. */
    void fail();
    uint32_t changeCounter() const { return audio->changes.load(std::memory_order_relaxed); }
    uint32_t hostPid() const { return audio->hostPid.load(); }
    /** Message thread: one slot's telemetry. Peaks are read-and-reset. */
    void readTelemetry(int slot, float* out) const;
    void setWantSpectrum(bool on) { audio->wantSpectrum.store(on ? 1u : 0u, std::memory_order_relaxed); }
    /** Blocks that went out dry because the host was late (CPU overload indicator). */
    uint32_t lateBlocks() const { return lateTotal.load(std::memory_order_relaxed); }

    /** Windows: let the host bring a plugin window to the front. */
    void allowForeground();

    // engine bookkeeping (message thread)
    juce::String signature;         // the chain the host last accepted
    std::vector<juce::String> uids; // slot order the host has (index = slot index)
    std::set<juce::String> loaded;  // "uid|pluginId" of slots that loaded
    uint32_t seenChanges = 0;

private:
    Chain() = default;
    void kill();
    std::unique_ptr<ipc::SharedMemory> audioMem, ctlMem;
    std::unique_ptr<ipc::Event> go, doneEv, ctlGo, ctlDone;
    AudioArea* audio = nullptr;
    CtlArea* ctl = nullptr;
    std::unique_ptr<juce::ChildProcess> child;
    std::atomic<bool> dead{false};
    // audio-thread state
    uint64_t sent = 0;
    bool inFlight = false, pending = false;
    std::atomic<uint32_t> lateStreak{0}, lateTotal{0};
    int lastCulprit = -1;
    juce::CriticalSection ctlLock;
};

/** Host side: runs inside the --fx-host process. Returns non-zero if it couldn't attach. */
int runHost(const juce::String& token, uint32_t parentPid, std::function<void()> stopLoop);

} // namespace jm::sandbox
