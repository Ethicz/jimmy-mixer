#pragma once
// The brain: owns the settings (Model), the audio core, every device stream, the plugins and presets.
// Everything here runs on the message thread except the audio callbacks it hands to the streams.
// The UI and the Stream Deck pipe both talk to it through command(), which validates every field.

#include <JuceHeader.h>

#include <map>
#include <set>

#include "AudioCore.h"
#include "Model.h"
#include "PluginHost.h"
#include "Sandbox.h"
#include "win/WinAudio.h"
#include "win/DuoHid.h"
#include "ControlInputs.h"
#include "fx/Voice.h"
#include "deck/Deck.h"
#include "lights/Lights.h"
#include "obs/Obs.h"
#include "obs/MixShare.h"
#include "cams/Cams.h"

#include <optional>
#include <thread>

namespace jm {

class Engine : private juce::Timer {
public:
    enum class Origin { Ui, Pipe, Deck };

    Engine();
    ~Engine() override;

    void start();
    void shutdown();

    /** Run one command ({"cmd": "...", ...}); always returns {"ok": bool, ...}. Message thread only. */
    juce::var command(const juce::var& req, Origin origin);

    /** UI hooks */
    std::function<void(const juce::String& event, const juce::var& data)> emit;
    std::function<void()> showWindow;
    void setMetersWanted(bool on) { metersWanted = on; }
    /** Tests: pretend a MIDI message arrived from `device` (type 0 CC, 1 note, 2 RODECaster USB fader, 3 its mute). */
    void injectMidi(const juce::String& device, int type, int channel, int number, int value, const juce::String& address = {}) {
        std::lock_guard<std::mutex> l(midiIn.lock);
        midiIn.queue.push_back({device, type, channel, number, value, address});
    }

    /** Tests: use `clip` as if it had just been recorded on `channel` (starts the analysis). */
    void voiceUseRecording(const juce::String& channel, voice::Clip clip);

    juce::var view();
    juce::File dataDir() const { return dir; }
    /** Tests: the shared memory a mix is sent to OBS through (null while it isn't). */
    const jm_mix_shm* sharedMixForTests(int mix) const { return mix >= 0 && mix < MixCount && shares[size_t(mix)] ? shares[size_t(mix)]->get() : nullptr; }

    /** Whole studio as one value: routing, levels, effects with their settings, presets. */
    juce::var exportProfile();
    /** Replaces everything with a profile (after backing up the current one). false + error if it isn't valid. */
    bool importProfile(const juce::var& profile, juce::String& error);
    bool writeProfile(const juce::File& f, juce::String& error);
    bool readProfile(const juce::File& f, juce::String& error);

private:
    struct AppInfo {
        uint32_t pid = 0;
        juce::String exe, display, channel, path;
        juce::String device;        // "playing somewhere else" only: the device it plays on
        juce::StringArray launchers; // programs that started it (nearest first), e.g. a game's launcher
        bool active = false;
    };
    struct SourceEntry {
        std::shared_ptr<Source> src;
        std::unique_ptr<win::CaptureStream> stream;
        juce::String channel, descriptor;
        uint32_t retryAt = 0, backoff = 1000;
        uint32_t missingSince = 0;
        juce::String error;
    };

    void timerCallback() override;

    // structure
    void syncAll();
    void syncPlugins();
    void refreshStates();
    void checkFx();
    void emitFxMeters();
    void syncSources();
    void rebuildGraph();
    void applyLevels();
    void openOutputs();
    void closeOutputs();
    void startNullClock();
    void pollSessions();
    void checkStreams();
    bool openStream(SourceEntry& e, const juce::String& key);
    uint32_t sourceTarget() const;

    // persistence
    void load();
    void markDirty();
    void saveNow();
    void loadPresets();
    void savePresets();
    Model withPluginStates();
    bool presetMatches() const;

    void changed(bool structural);
    juce::String labelMute(const ChannelModel& c, int mix) const;
    juce::var cmdMix(const juce::String& cmd, const juce::var& r);

    // commands
    juce::var cmdChannelAdd(const juce::var& r);
    juce::var cmdChannelUpdate(const juce::var& r);
    juce::var cmdLevel(const juce::var& r, bool mute);
    juce::var cmdAppAssign(const juce::String& exe, const juce::String& channel);
    juce::var cmdAppCycle(const juce::String& exe);
    juce::String suggestChannel(const AppInfo& a) const;
    juce::String channelFor(const AppInfo& a) const; // its own channel, else the channel of the program that started it
    void rememberApp(const juce::String& exe);
    juce::var cmdPlugin(const juce::String& cmd, const juce::var& r);
    juce::var cmdPreset(const juce::String& cmd, const juce::var& r);
    juce::var cmdSetDevice(const juce::var& r);
    juce::var cmdStatus(const juce::var& r);

    juce::File dir;
    Model model;
    std::vector<Preset> presets;
    std::unique_ptr<PluginHost> host;
    AudioCore core;

    std::map<juce::String, std::shared_ptr<ChannelRt>> rts;
    struct FxBox { // one sandboxed effects host per channel that has effects
        std::shared_ptr<sandbox::Chain> chain;
        bool crashNoticed = false;
        juce::String culpritUid;
    };
    struct SlotInfo {
        double latencyMs = 0;
        bool mono = false;
    };
    std::map<juce::String, FxBox> fx;                       // by channel id
    std::map<juce::String, SlotInfo> slotInfo;              // by plugin uid
    std::map<juce::String, juce::String> slotErrors;        // uid -> why it isn't running
    std::set<juce::String> quarantine;                      // uids that crashed their host: not loaded until switched back on
    std::map<juce::String, juce::String> pendingState;      // uid -> settings to apply (preset.apply)
    std::map<juce::String, SourceEntry> sources;                          // by key
    std::vector<AppInfo> apps;
    std::vector<AppInfo> elsewhere;              // apps playing on another device, so Jimmy Mixer can't hear them
    uint32_t lastElsewhere = 0;
    std::unique_ptr<juce::FileChooser> exeChooser; // "Add an app" > Browse
    bool perAppSupported = true;

    std::unique_ptr<win::RenderStream> monitorOut;
    /** Every output except Me's main device (which is the clock): Stream, extra mixes, extra outputs. */
    struct OutDev {
        int mix = 0;
        juce::String id;
        OutputTap* tap = nullptr;
        std::unique_ptr<win::RenderStream> stream;
        juce::String error;
        uint32_t retryAt = 0, backoff = 3000; // after a failure: when to try this one output again
    };
    std::vector<OutDev> outs;
    juce::String monitorErr, monitorDevUsed;
    juce::String outputError(int mix, const juce::String& id) const;
    std::unique_ptr<std::thread> nullClock;
    std::atomic<bool> nullClockQuit{false};
    uint32_t monitorRetryAt = 0, monitorBackoff = 3000;
    void openOneOutput(OutDev& o);
    void reopenMonitor();
    void stopNullClock();
    std::unique_ptr<win::DeviceWatcher> watcher;
    std::atomic<bool> devicesChanged{false};

    std::atomic<bool> dirty{false};
    uint32_t dirtySince = 0;
    bool stateQueued = false;
    uint32_t lastState = 0, lastPoll = 0, lastHealth = 0, lastFx = 0;
    bool metersWanted = false;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true); // for work finishing after we're gone
    std::atomic<bool> cableBusy{false};
    // ---- MIDI controllers (RØDECaster buttons and pads, any MIDI fader box) ----
    struct MidiMsg { juce::String device; int type, channel, number, value; juce::String address = {}; };
    struct MidiIn final : public juce::MidiInputCallback {
        std::mutex lock;
        std::vector<MidiMsg> queue;
        void handleIncomingMidiMessage(juce::MidiInput* src, const juce::MidiMessage& m) override;
    };
    MidiIn midiIn;
    struct ProbeShared { std::mutex lock; std::vector<float> peaks; bool fresh = false; };
    std::shared_ptr<ProbeShared> probeShared = std::make_shared<ProbeShared>();
    std::unique_ptr<win::CaptureStream> probe;
    juce::String probeDevice;
    uint32_t probeUntil = 0;
    std::vector<std::unique_ptr<juce::MidiInput>> midiInputs;
    juce::StringArray midiNames;
    juce::StringArray midiOpenIds; // inputs we have open
    juce::StringArray midiBusy;    // found but couldn't be opened (another app holds them; Windows MIDI ports are one-app-at-a-time)
    uint32_t lastMidiScan = 0;
    std::unique_ptr<win::DuoHid> duoHid; // RODECaster faders and mutes over USB (read-only)
    std::unique_ptr<OscIn> oscIn;        // OSC (off unless turned on)
    std::unique_ptr<SerialIn> serialIn;  // serial boards (only the ports picked)
    std::unique_ptr<Gamepads> pads;      // game controllers, joysticks, button boxes (only while something uses them)
    ControlSink controlSink;             // where OSC, serial and game controllers deliver their controls
    void applyControlSettings();
    std::vector<SerialPortInfo> serialList; // refreshed with the MIDI scan (every few seconds)
    bool duoConnected = false;
    bool midiLearn = false, midiMonitor = false;
    void scanMidi();
    void handleMidi();
    void applyMidi(const MidiMap& mm, const MidiMsg& msg);
    std::map<juce::String, juce::String> appIcons; // exe -> data URI ("" if none)
    int iconsVersion = 0;
    static juce::String iconDataUri(const juce::String& exePath);
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<deck::DeckManager> decks;
    std::unique_ptr<lights::LightManager> lightsMgr; // Key Lights (off until switched on)
    std::unique_ptr<obs::ObsManager> obsMgr;         // OBS control (off until switched on; this PC only)
    std::unique_ptr<cams::CamManager> camsMgr;       // webcam settings (off until switched on; ticked cameras only)
    // Mixes sent straight to OBS (shared memory, see obs/MixShm.h). Old ones are freed two audio blocks after
    // the audio thread was told to stop using them.
    std::array<std::unique_ptr<obs::MixShare>, MixCount> shares;
    std::vector<std::pair<std::unique_ptr<obs::MixShare>, uint64_t>> retiredShares;
    uint32_t lastShareSync = 0;
    void syncShares(bool stopAll = false);
    std::map<juce::String, std::shared_ptr<const Sound>> sounds; // soundboard files, decoded
    std::shared_ptr<const Sound> loadSound(const juce::File& f);
    juce::var deckState();
    juce::String fxWatch; // channel whose built-in effects' meters the panel is showing

    // ---- voice assistant (recordings live in memory only and are never saved) ----
    juce::var cmdVoice(const juce::String& cmd, const juce::var& r);

    // ---- dropout monitor: once a second, compares counters kept by the audio side and names any glitch
    void checkDropouts();
    struct Health {
        uint32_t monDry = 0;
        std::map<const void*, uint32_t> seen; // last count per output tap, effects host or mic source
        juce::Array<juce::var> events;        // newest first, at most 50
        int total = 0;
        uint32_t quietUntil = 0;              // ignore effects-host warm-up after the chain changes
        uint32_t switchedUntil = 0;           // ignore the gap a device switch makes on purpose
    } health;
    void dropout(const juce::String& kind, const juce::String& text);
    juce::String voiceOf(const ChannelModel& c) const; // the active Voice FX voice id ("off" when none)
    void voiceFinishRecording();
    void voiceStartAnalysis();
    void voiceStopWorker();
    struct Voice {
        juce::String channel;                       // the channel recorded
        std::shared_ptr<Capture> cap;               // while recording
        std::shared_ptr<const voice::Clip> clip;    // the finished recording
        std::shared_ptr<const voice::Measure> measure;
        std::shared_ptr<const voice::Suggestion> result;
        juce::String vibe = "podcast", mic = "unknown", error;
        int gen = 0;          // bumps on every new analysis, so a slow old one can't overwrite a newer one
        bool analyzing = false;
        juce::String playing; // "before", "after" or ""
        struct Undo {
            juce::String channel;
            float trim = 0;
            std::vector<PluginModel> plugins;
        };
        std::optional<Undo> undo;
    } vo;
    std::thread voWorker;                        // one analysis at a time; joined before a new one and at shutdown
    std::shared_ptr<std::atomic<bool>> voCancel;
    bool started = false;
};

} // namespace jm
