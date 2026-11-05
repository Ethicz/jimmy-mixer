#pragma once
// The real-time mixer. Runs on the monitor output's audio thread (the master clock).
//
// Threads:
//  - capture threads (one per mic/app) write into each Source's ring
//  - the audio thread reads every Source, hands each channel's audio to its effects sandbox
//    (a separate process, see Sandbox.h), collects the results, and sums two mixes
//  - the message thread builds a new immutable Graph whenever the layout changes and swaps it in
// The audio thread never allocates, locks, or frees anything. Old graphs are freed on the
// message thread once the audio thread is provably done with them.

#include <JuceHeader.h>

#include "obs/MixShm.h"

#include "Model.h"
#include "Ring.h"

namespace jm {
namespace sandbox {
class Chain;
}

constexpr int kBlock = 240;        // 5 ms internal processing block
constexpr double kRate = 48000.0;
constexpr double kFxBudgetMs = 4.0; // how long a block waits for effects hosts before going dry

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

/** One loaded plugin (lives inside a sandbox host process). Created and destroyed on its message thread. */
struct PluginSlot {
    juce::String name;
    std::unique_ptr<juce::AudioPluginInstance> instance;
    int channels = 2; // 1 = mono plugin: we feed it L+R and copy its output to both sides
};

/** A channel's live controls, shared between message thread (writes) and audio thread (reads). */
struct ChannelRt {
    explicit ChannelRt(juce::String i) : id(std::move(i)) {}
    const juce::String id;
    std::atomic<float> trim{1.0f};
    std::atomic<bool> invert{false};
    std::atomic<int> chanMode{0}; // see ChannelModel::chanMode
    std::atomic<float> gain[MixCount] = {{1.0f}, {1.0f}, {0.0f}, {0.0f}, {0.0f}};
    PeakMeter peakIn, peakOut[MixCount];
    // audio-thread-only state
    juce::SmoothedValue<float> smooth[MixCount];
    bool smoothInit = false;
    juce::AudioBuffer<float> buf{2, kBlock};
};

/** Immutable snapshot of who feeds what. Swapped atomically; never modified once published. */
struct Graph {
    struct Chan {
        ChannelRt* rt = nullptr;
        std::vector<Source*> sources;
        sandbox::Chain* fx = nullptr; // this channel's effects host (null = no effects)
    };
    std::vector<Chan> channels;
    uint64_t generation = 0;
    // ownership (keeps everything above alive while this graph might be in use)
    std::vector<std::shared_ptr<ChannelRt>> keepChannels;
    std::vector<std::shared_ptr<Source>> keepSources;
    std::vector<std::shared_ptr<sandbox::Chain>> keepFx;
};

/** One extra output device: the audio thread writes its mix here, the device's render thread reads. */
struct OutputTap {
    StereoRing ring{24000};
    DriftReader reader{ring, 960};
    std::atomic<int> mix{-1}; // -1 = unused
};
constexpr int kMaxTaps = 12;

/** Voice assistant recording: one channel's audio after its channel mode, before trim and effects. */
struct Capture {
    explicit Capture(std::shared_ptr<ChannelRt> c, int frames) : rt(c.get()), keep(std::move(c)), l(size_t(frames)), r(size_t(frames)) {}
    ChannelRt* const rt;
    const std::shared_ptr<ChannelRt> keep; // the channel stays alive while it's recorded
    std::vector<float> l, r;               // allocated up front; the audio thread only writes into them
    std::atomic<int> written{0};
};

/** A clip played on the Monitor output only (voice assistant before / after). Never modified once playing. */
/** A decoded soundboard sound at the engine's rate, stereo. Never changed once it's playing. */
struct Sound {
    std::vector<float> l, r;
};

struct PlayClip {
    std::vector<float> l, r;
    int start = 0;   // first sample (so switching before <-> after keeps your place)
    uint64_t id = 0; // set by AudioCore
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
    void setMixCount(int n) { mixCount.store(juce::jlimit(1, kMaxMixes, n)); }
    int liveMixes() const { return mixCount.load(); }
    float takeMasterPeak(int mix) { return masterPeak[mix].take(); }
    /** Claim a tap for `mix` (message thread). Returns null when all are in use. */
    OutputTap* claimTap(int mix, uint32_t targetFrames);
    void releaseTap(OutputTap* t);
    void releaseAllTaps();
    /** Send a mix to OBS through shared memory (null stops). Free the old one only after two more blocks. */
    void setShare(int mix, jm_mix_shm* s) { if (mix >= 0 && mix < MixCount) shares[mix].store(s, std::memory_order_release); }
    /** A short two-note chime on the Monitor output only (setup guide: "can you hear this?"). */
    void playTestTone() { toneStart.store(true, std::memory_order_relaxed); }
    /** Start recording a channel (replaces any recording in progress). */
    void startCapture(std::shared_ptr<Capture> c);
    void stopCapture();
    /** Play a clip on Monitor only, null to stop. */
    void play(std::unique_ptr<PlayClip> c);
    /** Where the clip is (samples), and whether it has played to the end. */
    int playPosition() const;
    bool playFinished() const;

    /** Soundboard (message thread). Plays into every mix with a gain above 0, before the master levels,
        so the Me and Stream faders still apply. Returns the voice it took (an older one is taken if all are busy). */
    static constexpr int kVoices = 12;
    int playSound(std::shared_ptr<const Sound> s, const float gains[MixCount], bool loop);
    void stopSound(int voice);  // fades out over 5 ms
    void stopAllSounds();
    bool soundPlaying(int voice) const;

    // ---- audio thread (monitor output) ----
    /** Fill `frames` interleaved stereo frames of mix 0 (Me); every other mix goes to its output taps. */
    void render(float* out, uint32_t frames);

    std::atomic<uint64_t> blocksRendered{0};
    /** Slowest block (ms) since the last call, for the dropout monitor. Message thread. */
    float takeWorstBlockMs() { return worstMs.exchange(0.0f, std::memory_order_relaxed); }

private:
    void processBlock(const Graph& g);

    std::atomic<Graph*> current{nullptr};
    std::vector<std::unique_ptr<Graph>> retired; // message thread only
    std::unique_ptr<Graph> live;                 // owns `current`
    uint64_t nextGen = 1;
    std::atomic<uint64_t> seenGen{0};
    std::atomic<bool> rendering{false};

    std::atomic<float> master[MixCount] = {{1.0f}, {1.0f}, {1.0f}, {1.0f}, {1.0f}};
    juce::SmoothedValue<float> masterSmooth[MixCount];
    PeakMeter masterPeak[MixCount];
    std::atomic<bool> clipGuard{true};
    std::atomic<int> mixCount{2};
    std::atomic<float> worstMs{0.0f};
    std::array<OutputTap, kMaxTaps> taps;
    std::atomic<jm_mix_shm*> shares[MixCount] = {};
    std::atomic<bool> toneStart{false};
    int tonePos = -1; // audio thread only: sample index into the chime, -1 = silent
    void addTestTone(float* interleaved);

    // voice assistant. Pointers are swapped by the message thread; the old object is freed only once the
    // audio thread has provably moved on (same rule as retired graphs).
    std::atomic<Capture*> capture{nullptr};
    std::shared_ptr<Capture> captureLive;
    std::atomic<PlayClip*> clip{nullptr};
    std::unique_ptr<PlayClip> clipLive;
    struct Retired {
        std::shared_ptr<Capture> cap;
        std::unique_ptr<PlayClip> clip;
        uint64_t afterBlock = 0;
        std::shared_ptr<const Sound> sound;
    };
    struct Voice {
        std::atomic<const Sound*> sound{nullptr};
        std::atomic<uint32_t> start{0};    // bumped for every play (message thread)
        std::atomic<uint32_t> finished{0}; // the start number the audio thread last finished
        std::atomic<float> gain[MixCount] = {{0.0f}, {0.0f}, {0.0f}, {0.0f}, {0.0f}};
        std::atomic<bool> loop{false}, stop{false};
        // audio thread only
        uint32_t seen = 0;
        size_t pos = 0;
        int fade = -1;
        bool done = true;
    };
    std::array<Voice, kVoices> voices;
    std::shared_ptr<const Sound> voiceHeld[kVoices]; // message thread: keeps each voice's sound alive
    uint32_t voiceAge[kVoices] = {};                 // message thread: play order, to take the oldest
    uint32_t voiceClock = 0;
    void addSounds(int liveMixes);
    std::vector<Retired> retiredVoice; // message thread only
    uint64_t nextClipId = 1;
    // Written by the audio thread as (clip id << 32 | position), so a reader never mixes one clip's
    // position with another's, and a stale write about an old clip is recognisable as stale.
    std::atomic<uint64_t> clipState{0};
    uint64_t clipPlaying = 0; // audio thread only: id of the clip being played
    int clipAt = 0;           // audio thread only
    void addClip(float* interleaved);

    // audio-thread scratch (allocated up front)
    juce::AudioBuffer<float> mixBuf[MixCount] = {{2, kBlock}, {2, kBlock}, {2, kBlock}, {2, kBlock}, {2, kBlock}};
    float pullBuf[kBlock * 2] = {};
    float mixOut[MixCount][kBlock * 2] = {};
    float* outBlock = mixOut[0];
    uint32_t outPos = kBlock; // frames of outBlock already handed out
};

inline float dbToGain(float db, bool mute) { return mute ? 0.0f : juce::Decibels::decibelsToGain(db, -100.0f); }

} // namespace jm
