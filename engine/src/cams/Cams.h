#pragma once
// Cameras: Jimmy Mixer's own camera settings, for any webcam (replaces Elgato Camera Hub, OBSBOT Center's picture
// settings and the like). It uses the standard USB video controls every webcam has (Windows' DirectShow
// IAMVideoProcAmp / IAMCameraControl), so there's nothing to install and no vendor software involved.
//
// Rules (same as decks and lights): off until switched on, and only cameras you tick are ever changed.
// Settings change from the app window only; deck keys can set a control, nudge one, or apply a saved look or position.

#include <JuceHeader.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

#include "Obsbot.h"

namespace jm::cams {

struct CamInfo {
    juce::String id;   // Windows' device path (stable while the camera is on the same USB port)
    juce::String name; // what Windows calls it
};

struct Ctrl {
    juce::String key; // "brightness", "zoom", ...
    int min = 0, max = 0, step = 1, def = 0, value = 0;
    bool canAuto = false, isAuto = false;
};

/** Talks to the cameras. The real one is DirectShow; tests use a pretend camera. */
struct Backend {
    virtual ~Backend() = default;
    virtual void threadStart() {} // on the worker thread, before anything else (COM setup on Windows)
    virtual void threadEnd() {}
    virtual std::vector<CamInfo> list() = 0;
    virtual std::vector<Ctrl> read(const juce::String& id) = 0;
    virtual bool write(const juce::String& id, const juce::String& key, int value, bool autoMode) = 0;
};
std::unique_ptr<Backend> makeSystemBackend();

/** Every control we know, in the order the settings page shows them. */
const juce::StringArray& controlKeys();

class CamManager {
public:
    CamManager(const juce::File& dir, std::function<void(const juce::String&, const juce::var&)> emit, std::unique_ptr<Backend> backend = {},
               bool startWorker = true);
    ~CamManager();

    juce::var command(const juce::String& cmd, const juce::var& r); // message thread
    void tick();                                                     // message thread (engine timer)
    juce::var state() const;                                         // for deck keys
    juce::var view() const;
    /** Tests: run the worker's job once (look for cameras, re-apply kept looks, send changes). */
    void workOnce();

private:
    struct Look { juce::String id, name; std::map<juce::String, std::pair<int, bool>> values; }; // key -> value, auto
    struct Pos { juce::String id, name; int pan = 0, tilt = 0, zoom = 0; };
    struct Cam {
        juce::String id, name;
        bool ticked = false, present = false;
        juce::String keep;          // look put back whenever the camera appears
        std::vector<Look> looks;
        std::vector<Pos> positions;
        std::vector<Ctrl> ctrls;    // last read from the camera
        std::map<juce::String, std::pair<int, bool>> pending; // changes waiting to be sent (latest wins)
        bool readWanted = false;
    };

    juce::var viewLocked() const;
    void load();
    void save();
    Cam* find(const juce::String& id);
    const Ctrl* ctrl(const Cam& c, const juce::String& key) const;
    void queueLook(Cam& c, const Look& l);
    void worker();
    juce::String newId(const char* prefix);

    juce::File dir;
    std::function<void(const juce::String&, const juce::var&)> emit;
    std::unique_ptr<Backend> backend;
    mutable std::mutex m;
    std::condition_variable cv;
    std::map<juce::String, Cam> cams;
    bool enabled = false, quit = false, listWanted = true;
    juce::int64 lastList = 0;
    int idCounter = 0;
    std::atomic<bool> viewDirty{false};
    std::unique_ptr<ObsbotLink> obsbot; // OBSBOT extras through OBSBOT Center (off until switched on)
    std::thread th;

public:
    /** Tests: OBSBOT Center's port etc. */
    ObsbotLink& obsbotLink() { return *obsbot; }
};

} // namespace jm::cams
