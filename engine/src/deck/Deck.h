#pragma once
// Jimmy Mixer's own deck software: drives Stream Decks, Ulanzi and Ajazz/Mirabox controllers directly,
// with pages, folders and actions set up in the Deck page. Off until the user switches it on, and only
// the decks the user ticks are touched; everything else is left to whatever app owns it.
//
// Threads: everything here runs on the message thread except each deck's I/O thread (Conn::run), which
// only moves bytes and parses input into events. Actions always run on the message thread.

#include <JuceHeader.h>

#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "DeckProtocol.h"
#include "DeckRender.h"

namespace jm::deck {

/** Moves bytes to and from one physical deck. The real one wraps win::HidDevice; the tests use a fake. */
struct Transport {
    virtual ~Transport() = default;
    virtual bool send(const Report& r) = 0;
    /** One input report (report id first): >0 bytes, 0 on timeout, -1 when the deck is gone. */
    virtual int receive(uint8_t* buf, int cap, int timeoutMs) = 0;
};

/** A deck seen during a scan. */
struct Found {
    juce::String key;    // stable: model id + serial
    juce::String serial;
    const Model* model = nullptr;
    juce::String path; // the HID path (real scanner)
};

/** What decks may do in the rest of the app. */
struct Host {
    std::function<juce::var(const juce::var& req)> run;   // mixer commands (Engine::command with Origin::Deck)
    std::function<juce::var()> state;                     // channels, levels, voices, presets (deck.state)
    std::function<void(const juce::String&, const juce::var&)> emit;
    // System actions (replaced by recorders in the tests).
    std::function<void(const std::vector<int>&, bool down, bool up)> keys;
    std::function<void(const juce::String&)> type;
    std::function<bool(const juce::String&)> media;
    std::function<bool(const juce::String&)> open;
    std::function<void(std::function<void(juce::String)>)> pickFile; // native file chooser
};

class DeckManager {
public:
    DeckManager(const juce::File& dataDir, Host host, bool scanInBackground = true);
    ~DeckManager();

    /** Message thread, about 30 times a second. */
    void tick();
    /** deck.* commands from the app's own window. */
    juce::var command(const juce::String& cmd, const juce::var& r);
    juce::var view();

    /** Replaced by the tests. Default: real USB HID on Windows, nothing elsewhere. */
    std::function<std::vector<Found>()> scanner;
    std::function<std::unique_ptr<Transport>(const Found&)> opener;
    /** Tests: scan and connect right now instead of on the background thread. */
    void scanNow();
    int connectedCount() const { return int(conns.size()); }

private:
    struct Conn;
    struct Timer {
        juce::int64 endsAt = 0, doneAt = 0;
    };

    // config
    void load();
    void save();
    juce::var& devices();
    juce::var profileById(const juce::String& id);
    juce::var pageById(const juce::var& profile, const juce::String& id);
    juce::String newId(const juce::String& prefix) const;
    juce::String ensureProfileFor(const Model& m);
    juce::var defaultPage(const Model& m, const juce::String& name);
    juce::var cleanKey(const juce::var& k, bool dial) const;
    juce::var cleanAction(const juce::var& a, int depth) const;

    // devices
    void applyScan(const std::vector<Found>& found);
    void connect(const Found& f);
    void disconnect(const juce::String& key, bool sayGoodbye);
    void startScanThread();
    int brightnessOf(const juce::String& key);

    // drawing
    Look lookFor(const juce::var& key, bool dial, const juce::String& profileId, const juce::String& pageId, int index);
    juce::Image keyPicture(const Model& m, const juce::var& page, int index, const juce::String& profileId, int w, int h, juce::String* sig);
    void refresh(Conn& c, bool force);
    void refreshWatch(bool force);
    juce::Image loadImage(const juce::String& id);
    juce::String storeImage(const juce::String& dataUrl, juce::String& error);

    // actions
    void handle(Conn* c, const juce::String& profileId, juce::String& pageId, std::vector<juce::String>& stack, const Event& e);
    void runAction(const juce::var& a, bool down, bool up, int turn, Conn* c, const juce::String& profileId, juce::String& pageId,
                   std::vector<juce::String>& stack, const juce::String& timerKey);
    void navigate(const juce::String& profileId, juce::String& pageId, std::vector<juce::String>& stack, const juce::String& to);

    juce::File dir;
    Host host;
    juce::var cfg;
    std::vector<std::unique_ptr<Conn>> conns;
    std::vector<Found> seen;
    std::map<juce::String, Timer> timers;
    std::map<juce::String, juce::Image> images;
    juce::var mixer; // last host.state()
    int frame = 0;
    bool elgatoRunning = false;
    std::map<juce::String, juce::int64> identifyUntil;
    std::map<juce::String, std::pair<uint64_t, juce::int64>> ulanziSent; // last D200 bundle (picture hash, when)
    std::set<juce::String> openFailed;
    juce::String lastView;
    void emitView();

    // the page the Deck page shows (its key pictures stream to the UI)
    juce::String watchProfile, watchPage;
    std::vector<juce::String> watchStack;
    std::map<juce::String, juce::String> watchSigs;

    // background scanning
    std::thread scanThread;
    std::atomic<bool> quit{false}, enabledFlag{false};
    std::mutex scanLock;
    bool scanFresh = false;
    std::vector<Found> scanResult;
    bool scanElgato = false;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
};

/** The real scanner/opener (Windows HID). */
std::vector<Found> scanHid();
std::unique_ptr<Transport> openHid(const Found& f);

} // namespace jm::deck
