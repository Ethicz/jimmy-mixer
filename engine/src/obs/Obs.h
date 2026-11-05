#pragma once
// OBS control through OBS's own WebSocket server (obs-websocket 5, built into OBS 28 and later).
//
// Rules: off until switched on; only ever connects to this PC (127.0.0.1); the password is stored encrypted for
// this Windows account (DPAPI) and never shown again or sent anywhere but OBS's challenge-response login.
// Deck keys can only ask for the fixed list of OBS actions below; nothing from OBS is ever run.

#include <JuceHeader.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace jm::obs {

// ---- small pieces, public for the tests ---------------------------------------------------------------
/** SHA-1 (only for the WebSocket handshake check, as RFC 6455 requires). */
juce::MemoryBlock sha1(const void* data, size_t size);
/** RFC 6455 Sec-WebSocket-Accept for a key. */
juce::String acceptFor(const juce::String& key);
/** obs-websocket 5 login: base64(sha256(base64(sha256(password + salt)) + challenge)). */
juce::String authFor(const juce::String& password, const juce::String& salt, const juce::String& challenge);
/** One WebSocket frame. `mask` must be true from a client. */
juce::MemoryBlock frame(int opcode, const juce::String& text, bool mask);
juce::MemoryBlock frame(int opcode, const void* data, size_t size, bool mask);
/** Pulls one complete frame off the front of `buf`. Returns false if more bytes are needed; `bad` on a broken frame. */
bool takeFrame(juce::MemoryBlock& buf, int& opcode, bool& fin, juce::MemoryBlock& payload, bool& bad, bool expectMasked);

/** The password, protected for this Windows account (DPAPI). Off Windows (tests) it's only base64. */
juce::String protect(const juce::String& secret);
juce::String unprotect(const juce::String& stored);

class ObsManager {
public:
    /** `dir` holds obs.json. `emit` runs on the message thread (from tick()). */
    ObsManager(const juce::File& dir, std::function<void(const juce::String&, const juce::var&)> emit, bool startWorker = true);
    ~ObsManager();

    /** Message thread: "obs.view", "obs.settings" (window only) and "obs.do" (window or deck keys). */
    juce::var command(const juce::String& cmd, const juce::var& r);
    void tick();
    /** For deck keys: what OBS is doing right now. Any thread. */
    juce::var state() const;
    juce::var view() const;

    /** Tests: wait until connected (or `ms` passes). */
    bool waitConnected(int ms);
    /** "Send my mixes to OBS" is on (the engine then shares every mix). */
    bool sendMixes() const { std::lock_guard<std::mutex> l(m); return sendMix; }
    /** Where the plugin comes from (next to JimmyMixer.exe) and goes (OBS's plugin folder). Swappable for tests. */
    juce::File pluginFrom, pluginTo;

private:
    struct Item { juce::int64 id = 0; juce::String name; bool enabled = true; };
    struct Input { juce::String name, kind; int muted = -1; }; // -1: no audio
    void worker();
    bool session();                              // one connection, until it drops; false = stop trying (wrong password)
    bool sendText(juce::StreamingSocket& s, const juce::String& text);
    void request(const juce::String& type, const juce::var& data, const juce::String& tag);
    void onMessage(const juce::var& msg);
    void handleResponse(const juce::String& tag, const juce::String& type, const juce::var& data, bool ok);
    void handleEvent(const juce::String& type, const juce::var& data);
    void refreshAll();
    void save();
    void load();
    void setStatus(const juce::String& s, bool connected);
    juce::String pluginState();               // "missing", "notInstalled", "installed", "update"
    juce::var installPlugin(bool admin);
    juce::var removePlugin(bool admin);
    juce::var viewLocked() const;

    juce::File dir;
    std::function<void(const juce::String&, const juce::var&)> emit;
    mutable std::mutex m;
    std::condition_variable cv;
    bool enabled = false, sendMix = false;
    int port = 4455;
    juce::String plugin = "missing";
    juce::String pwStored;  // protected
    int settingsGen = 0;    // bumps on every settings change, so the worker reconnects
    bool quit = false;
    std::deque<juce::String> outbox;
    int nextId = 1;
    std::map<juce::String, juce::String> pending; // requestId -> our tag

    // What OBS is doing (filled from responses and events).
    bool connected = false;
    juce::String status = "Off", version;
    juce::StringArray scenes;
    juce::String scene;
    bool recording = false, recPaused = false, streaming = false, vcam = false, replay = false;
    std::map<juce::String, Input> inputs;
    std::map<juce::String, std::vector<Item>> items; // scene -> its sources
    std::atomic<bool> viewDirty{false};
    std::thread th;
};

} // namespace jm::obs
