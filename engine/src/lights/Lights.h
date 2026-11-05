#pragma once
// Key Lights: Jimmy Mixer talks to Elgato Key Light / Key Light Air / Ring Light panels itself, over the
// small HTTP interface the lights serve on the home network (port 9123). No Elgato software is involved.
//
// Rules (same as decks): off until switched on, and only lights you tick are ever sent anything.
// Only addresses on the home network are used (10.x, 172.16-31.x, 192.168.x, 169.254.x), only the
// light's own fixed paths, replies are size-capped, and every request has a short timeout.

#include <JuceHeader.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace jm::lights {

/** A light seen on the network (by discovery or added by hand). */
struct Found {
    juce::String host; // IPv4
    int port = 9123;
};

struct Reply {
    int status = 0;      // HTTP status, 0 = no answer
    juce::String body;
};

/** True for a private / link-local IPv4 address (the only places a light can be). */
bool isHomeAddress(const juce::String& host);
/** Kelvin <-> the lights' own temperature units (mireds, 143..344). */
int toMired(int kelvin);
int toKelvin(int mired);

class LightManager {
public:
    using Http = std::function<Reply(const juce::String& method, const juce::String& url, const juce::String& body)>;
    using Scanner = std::function<std::vector<Found>()>;

    /** `dir` holds lights.json. `emit` is called on the message thread when the view changes. */
    LightManager(const juce::File& dir, std::function<void(const juce::String&, const juce::var&)> emit, bool startWorker = true);
    ~LightManager();

    /** Message thread: a "lights.*" command from the app window (or "lights.set" from a deck key). */
    juce::var command(const juce::String& cmd, const juce::var& r);
    /** Message thread, called by the engine's timer: sends the view when the worker found something new. */
    void tick();
    /** For deck keys: [{id, name, power, bri, temp, present}] for ticked lights. Cheap; any thread. */
    juce::var state() const;
    juce::var view() const;

    // Swappable for tests (set before anything runs).
    Http http;
    Scanner scanner;
    /** Tests: run one round of the worker's job right now (scan if asked, poll, send). */
    void workOnce();

private:
    struct Light {
        juce::String id;       // serial number
        juce::String name;     // the light's own name, or one given here
        juce::String host;
        int port = 9123;
        bool ticked = false;   // controlled by Jimmy Mixer
        bool present = false;  // answered recently
        bool power = false;
        int bri = 50, mired = 213;
        juce::String product;
        // Wanted state not yet sent (latest wins, so dial turns don't pile up).
        bool dirty = false;
        juce::int64 changedAt = 0; // last change made here (polls don't overwrite it for a moment)
    };

    juce::var viewLocked() const;
    void save();
    void load();
    void worker();
    bool probe(const juce::String& host, int port, Light& out); // reads accessory-info + lights
    bool poll(Light& l);
    bool send(Light& l);
    void markChanged();
    juce::String url(const Light& l, const char* path) const;

    juce::File dir;
    std::function<void(const juce::String&, const juce::var&)> emit;
    mutable std::mutex m;
    std::condition_variable cv;
    std::map<juce::String, Light> lights;    // by id
    bool enabled = false;
    bool scanWanted = false, quit = false, workerRunning = false;
    std::vector<juce::String> addWanted;     // hosts typed in by hand, waiting to be probed
    std::vector<juce::String> identifyWanted;
    juce::String addError;
    bool scanning = false;
    juce::int64 lastScan = 0, lastPoll = 0;
    std::atomic<bool> viewDirty{false};
    std::thread th;
};

} // namespace jm::lights
