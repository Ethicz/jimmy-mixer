#pragma once
// The real-time mixer. Runs on the monitor output's audio thread (the master clock).
//
// Threads:
//  - capture threads (one per mic/app) write into each Source's ring
//  - the audio thread reads every Source, runs each channel's plugin chain, and sums two mixes
//  - the message thread builds a new immutable Graph whenever the layout changes and swaps it in
// The audio thread never allocates, locks, or frees anything. Old graphs are freed on the
// message thread once the audio thread is provably done with them.

#include <JuceHeader.h>

#include "Model.h"
#include "Ring.h"

namespace jm {

constexpr int kBlock = 240;        // 5 ms internal processing block
constexpr double kRate = 48000.0;

/** Running maximum written by the audio thread, read-and-reset by the UI. */
struct PeakMeter {
    std::atomic<float> v{0.0f};
    void push(float x) {
        float cur = v.load(std::memory_order_relaxed);
        while (x > cur && !v.compare_exchange_weak(cur, x, std::memory_order_relaxed)) {}
    }
    float take() { return v.exchange(0.0f, std::memory_order_relaxed); }
};

/** One audio producer (a device, a device loopback, or one app's process tree). */
struct Source {
    explicit Source(juce::String k, uint32_t targetFrames) : key(std::move(k)), ring(24000), reader(ring, targetFrames) {}
    const juce::String key;
    StereoRing ring;    // written by the capture thread
    DriftReader reader; // read by the audio thread
    std::atomic<bool> live{false};
};

/** One loaded plugin. Created and destroyed on the message thread only. */
struct PluginSlot {
    juce::String uid, pluginId, name;
    std::unique_ptr<juce::AudioPluginInstance> instance;
    std::atomic<bool> bypass{false};
    int channels = 2;     // 1 = mono plugin: we feed it L+R and copy its output to both sides
    int bufferChannels = 2;
};

/** A channel's live controls, shared between message thread (writes) and audio thread (reads). */
struct ChannelRt {
    explicit ChannelRt(juce::String i) : id(std::move(i)) {}
    const juce::String id;
    std::atomic<float> trim{1.0f};
    std::atomic<float> gain[MixCount] = {{1.0f}, {1.0f}};
    PeakMeter peakIn, peakOut[MixCount];
    // audio-thread-only state
    juce::SmoothedValue<float> smooth[MixCount];
    bool smoothInit = false;
};

/** Immutable snapshot of who feeds what. Swapped atomically; never modified once published. */
struct Graph {
    struct Chan {
        ChannelRt* rt = nullptr;
        std::vector<Source*> sources;
        std::vector<PluginSlot*> chain;
    };
    std::vector<Chan> channels;
    uint64_t generation = 0;
    // ownership (keeps everything above alive while this graph might be in use)
    std::vector<std::shared_ptr<ChannelRt>> keepChannels;
    std::vector<std::shared_ptr<Source>> keepSources;
    std::vector<std::shared_ptr<PluginSlot>> keepPlugins;
};

class AudioCore {
public:
    AudioCore();
    ~AudioCore();

    // ---- message thread ----
    void publish(std::unique_ptr<Graph> g);
    void collectGarbage();               // call regularly (timer)
    void setMaster(int mix, float gain); // linear, 0 = muted
    void setClipGuard(bool on) { clipGuard = on; }
    void setStreamEnabled(bool on) { streamOn = on; }
    float takeMasterPeak(int mix) { return masterPeak[mix].take(); }
    uint32_t streamTarget() const { return streamTargetFrames; }

    // ---- audio thread (monitor output) ----
    /** Fill `frames` interleaved stereo frames of the monitor mix; the stream mix goes to streamRing. */
    void render(float* out, uint32_t frames);

    /** Stream mix output (the stream device's render thread reads this). */
    StereoRing streamRing{24000};
    DriftReader streamReader{streamRing, 960};
    uint32_t streamTargetFrames = 960;

    std::atomic<uint64_t> blocksRendered{0};

private:
    void processBlock(const Graph& g);

    std::atomic<Graph*> current{nullptr};
    std::vector<std::unique_ptr<Graph>> retired; // message thread only
    std::unique_ptr<Graph> live;                 // owns `current`
    uint64_t nextGen = 1;
    std::atomic<uint64_t> seenGen{0};
    std::atomic<bool> rendering{false};

    std::atomic<float> master[MixCount] = {{1.0f}, {1.0f}};
    juce::SmoothedValue<float> masterSmooth[MixCount];
    PeakMeter masterPeak[MixCount];
    std::atomic<bool> clipGuard{true}, streamOn{false};

    // audio-thread scratch (allocated up front)
    juce::AudioBuffer<float> chanBuf{2, kBlock}, monoBuf{1, kBlock}, mixBuf[MixCount] = {{2, kBlock}, {2, kBlock}};
    juce::MidiBuffer midi;
    float pullBuf[kBlock * 2] = {};
    float outBlock[kBlock * 2] = {};
    float streamBlock[kBlock * 2] = {};
    uint32_t outPos = kBlock; // frames of outBlock already handed out
};

inline float dbToGain(float db, bool mute) { return mute ? 0.0f : juce::Decibels::decibelsToGain(db, -100.0f); }

} // namespace jm
