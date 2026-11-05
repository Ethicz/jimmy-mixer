#include "Deck.h"
#include "DeckIcons.h"

#include "../win/Hid.h"
#include "../win/SysInput.h"
#include "DeckMacro.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>

namespace jm::deck {

using juce::String;
using juce::var;

namespace {
juce::int64 nowMs() { return juce::Time::currentTimeMillis(); }

var obj() { return var(new juce::DynamicObject()); }
void put(const var& o, const juce::Identifier& k, const var& v) { // vars share their object, so a const handle is enough
    if (auto* d = o.getDynamicObject()) d->setProperty(k, v);
}
var okv(const var& data = {}) {
    var o = data.isObject() ? data : obj();
    put(o, "ok", true);
    return o;
}
var failv(const String& why) {
    var o = obj();
    put(o, "ok", false);
    put(o, "error", why);
    return o;
}
/** A string field, trimmed and cut to `max` characters, with control characters removed. */
String str(const var& v, int max) {
    String s = v.toString().removeCharacters("\r\t\x7f").trim();
    juce::String clean;
    for (auto p = s.getCharPointer(); !p.isEmpty(); ++p)
        if (*p >= 0x20 || *p == '\n') clean << juce::String::charToString(*p);
    return clean.substring(0, max);
}
bool isId(const String& s) { return s.isNotEmpty() && s.length() <= 40 && s.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-."); }
juce::Colour parseColour(const String& s) {
    if (s.length() == 7 && s.startsWith("#") && s.substring(1).containsOnly("0123456789abcdefABCDEF"))
        return juce::Colour(0xFF000000 | uint32_t(s.substring(1).getHexValue32()));
    return juce::Colours::transparentBlack;
}
var channelOf(const var& mixer, const String& id) {
    if (auto* a = mixer["channels"].getArray())
        for (auto& c : *a)
            if (c["id"].toString() == id) return c;
    return {};
}
String fmtDb(double db) {
    if (db <= -59.5) return "-inf";
    return (db > 0.05 ? "+" : "") + String(db, 1) + " dB";
}
float levelOf(double db) { return float(juce::jlimit(0.0, 1.0, (db + 60.0) / 66.0)); }

const juce::StringArray kKeyTypes{"mute", "vol", "setvol", "voice", "preset", "fx", "switch", "page", "folder", "back", "hotkey", "text", "open", "media", "multi",
                                  "timer", "bright", "switch2", "random", "macro", "close", "sound", "soundstop", "http", "clock", "stat", "counter",
                                  "stopwatch", "power", "outdev", "layout", "sleep", "light", "obs", "cam"};
const juce::StringArray kCamDo{"look", "pos", "home", "zoomin", "zoomout", "left", "right", "up", "down", "af", "ae", "dial",
                               "track", "aimode", "style", "framing", "sleep"}; // the last five: OBSBOT extras through OBSBOT Center
const juce::StringArray kCamKeys{"brightness", "contrast", "saturation", "sharpness", "gamma", "hue", "whitebalance", "exposure", "gain",
                                 "backlight", "focus", "iris", "zoom", "pan", "tilt", "roll"};
const juce::StringArray kObsDo{"scene", "record", "recpause", "stream", "vcam", "replay", "replaysave", "mute", "source"};
/** A scene or source name for OBS: printable, at most 256 characters, otherwise empty. */
String obsName(const var& v) {
    const String s = v.toString();
    if (s.length() > 256) return {};
    for (auto c : s)
        if (c < 32 || c == 127) return {};
    return s;
}
const juce::StringArray kLightDo{"toggle", "on", "off", "up", "down", "warmer", "cooler", "set", "bri", "temp"};
const juce::StringArray kSoundExts{"wav", "mp3", "ogg", "flac", "aif", "aiff"};
/** Actions that are fine inside a multi-action, random action or two-state key. */
bool stepOk(const String& t) { return t.isNotEmpty() && t != "page" && t != "folder" && t != "back" && t != "timer" && t != "multi" && t != "random" && t != "switch2" && t != "layout"; }
const juce::StringArray kMedia{"playpause", "next", "previous", "stop", "volup", "voldown", "mute"};

// ---------------------------------------------------------------------------------------------- real HID
struct HidTransport final : Transport {
    std::unique_ptr<win::HidDevice> d;
    bool send(const Report& r) override { return r.feature ? d->setFeature(r.bytes) : d->write(r.bytes); }
    int receive(uint8_t* buf, int cap, int ms) override { return d->read(buf, cap, ms); }
};
} // namespace

std::vector<Found> scanHid() {
    std::vector<Found> out;
    const auto all = win::hidList([](uint16_t vid) { return knownVendor(vid); });
    // One entry per physical deck: the collection with the biggest output report carries the images.
    std::map<String, win::HidInfo> best;
    for (auto& h : all) {
        const Model* m = findModel(h.vid, h.pid);
        if (!m || h.usagePage == 0x01) continue; // never the keyboard/mouse collections some decks also expose
        const bool fixedSerial = h.serial.isEmpty() || h.serial == "355499441494"; // early Mirabox firmware shares one serial
        const String key = String(m->id) + ":" + (fixedSerial ? String::toHexString(int(h.vid)) + String::toHexString(int(h.pid)) : h.serial);
        auto it = best.find(key);
        const int score = m->hasImages() ? h.outLen : h.inLen;
        if (it == best.end() || score > (it->second.vid == 0 ? -1 : (m->hasImages() ? it->second.outLen : it->second.inLen))) best[key] = h;
    }
    for (auto& [key, h] : best) {
        Found f;
        f.key = key;
        f.serial = h.serial;
        f.model = findModel(h.vid, h.pid);
        f.path = h.path;
        out.push_back(f);
    }
    return out;
}

std::unique_ptr<Transport> openHid(const Found& f) {
    for (auto& h : win::hidList([](uint16_t vid) { return knownVendor(vid); }))
        if (h.path == f.path) {
            auto d = win::HidDevice::open(h);
            if (!d) return nullptr;
            auto t = std::make_unique<HidTransport>();
            t->d = std::move(d);
            return t;
        }
    return nullptr;
}

// ---------------------------------------------------------------------------------------------- connection
struct DeckManager::Conn {
    Found f;
    const Model& m;
    std::unique_ptr<Transport> t;
    std::thread th;
    std::atomic<bool> quit{false}, gone{false};
    std::atomic<int> bright{70};
    std::mutex lock;
    std::vector<std::pair<int, Reports>> out;
    std::vector<Event> in;
    String profile, page;
    std::vector<String> stack;
    std::map<int, String> sigs;
    String autoFrom;          // the page to go back to when the app that switched us leaves the front
    bool asleep = false;      // screens off (the sleep key or idle time); any press wakes it
    juce::int64 lastInput = 0;
    // Ulanzi takes whole bundles only; the zip is built on this deck's own thread (it can take a few tries)
    std::vector<Bytes> pngs;
    bool bundleDirty = false;
    juce::int64 dirtyAt = 0, lastBundle = 0;
    std::vector<Bytes> bundleJob;
    bool bundlePending = false;

    void queueBundle(const std::vector<Bytes>& icons) {
        std::lock_guard<std::mutex> l(lock);
        bundleJob = icons;
        bundlePending = true;
    }

    Conn(const Found& found, std::unique_ptr<Transport> tr) : f(found), m(*found.model), t(std::move(tr)) {}

    /** Queue reports; a later picture for the same slot replaces one that hasn't gone out yet. */
    void queue(int slot, Reports r) {
        if (r.empty()) return;
        std::lock_guard<std::mutex> l(lock);
        if (slot >= 0)
            out.erase(std::remove_if(out.begin(), out.end(), [slot](auto& p) { return p.first == slot; }), out.end());
        out.emplace_back(slot, std::move(r));
    }

    void run() {
        uint8_t buf[2048];
        InputState st;
        auto lastSend = nowMs();
        while (!quit) {
            std::vector<std::pair<int, Reports>> work;
            std::vector<Bytes> job;
            bool bundle = false;
            {
                std::lock_guard<std::mutex> l(lock);
                work.swap(out);
                if (bundlePending) {
                    job.swap(bundleJob);
                    bundle = true;
                    bundlePending = false;
                }
            }
            if (bundle) work.emplace_back(9999, ulanziSend(ulanziBundle(job)));
            for (auto& [slot, rs] : work)
                for (auto& r : rs)
                    if (!t->send(r)) {
                        gone = true;
                        return;
                    }
            if (!work.empty()) lastSend = nowMs();
            const int ka = keepAliveMs(m);
            if (ka > 0 && nowMs() - lastSend >= ka) {
                for (auto& r : keepAlive(m, bright)) t->send(r);
                lastSend = nowMs();
            }
            const int n = t->receive(buf, int(sizeof buf), 15);
            if (n < 0) {
                gone = true;
                return;
            }
            if (n > 0) {
                auto ev = parseInput(m, buf[0], buf + 1, size_t(n - 1), st);
                if (!ev.empty()) {
                    std::lock_guard<std::mutex> l(lock);
                    in.insert(in.end(), ev.begin(), ev.end());
                }
            }
        }
    }
};

// ---------------------------------------------------------------------------------------------- setup
DeckManager::DeckManager(const juce::File& dataDir, Host h, bool scanInBackground) : dir(dataDir), host(std::move(h)) {
    if (!host.keys) host.keys = [](const std::vector<int>& v, bool d, bool u) { win::sendKeys(v, d, u); };
    if (!host.type) host.type = [](const String& s) { win::typeText(s); };
    if (!host.media) host.media = [](const String& s) { return win::mediaKey(s); };
    if (!host.open) host.open = [](const String& s) { return win::openTarget(s); };
    scanner = scanHid;
    opener = openHid;
    load();
    if (scanInBackground) startScanThread();
}

DeckManager::~DeckManager() {
    *alive = false;
    quit = true;
    if (scanThread.joinable()) scanThread.join();
    while (!conns.empty()) disconnect(conns.back()->f.key, true);
}

void DeckManager::startScanThread() {
    scanThread = std::thread([this] {
        while (!quit) {
            for (int i = 0; i < 20 && !quit; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (quit) break;
            if (!enabledFlag) continue; // nothing is opened or even listed until deck control is on
            auto found = scanner ? scanner() : std::vector<Found>{};
            const bool elgato = win::processRunning(L"StreamDeck.exe");
            std::lock_guard<std::mutex> l(scanLock);
            scanResult = std::move(found);
            scanElgato = elgato;
            scanFresh = true;
        }
    });
}

void DeckManager::scanNow() { applyScan(scanner ? scanner() : std::vector<Found>{}); }

void DeckManager::load() {
    const juce::File f = dir.getChildFile("decks.json");
    cfg = f.existsAsFile() ? juce::JSON::parse(f) : var();
    if (!cfg.isObject()) cfg = obj();
    if (!cfg["devices"].isObject()) put(cfg, "devices", obj());
    if (!cfg["profiles"].isArray()) put(cfg, "profiles", juce::Array<var>());
    put(cfg, "enabled", bool(cfg["enabled"]));
    enabledFlag = bool(cfg["enabled"]);
    // Re-check everything read from disk the same way edits from the UI are checked.
    for (auto& p : *cfg["profiles"].getArray())
        if (auto* pages = p["pages"].getArray())
            for (auto& pg : *pages) {
                for (const char* kind : {"keys", "dials"}) {
                    var cleaned = obj();
                    if (auto* d = pg[kind].getDynamicObject())
                        for (auto& prop : d->getProperties()) {
                            const var k = cleanKey(prop.value, String(kind) == "dials");
                            if (!k.isVoid()) put(cleaned, prop.name, k);
                        }
                    put(pg, kind, cleaned);
                }
            }
}

void DeckManager::save() {
    dir.createDirectory();
    dir.getChildFile("decks.json").replaceWithText(juce::JSON::toString(cfg, false), false, false, "\n");
}

var& DeckManager::devices() {
    static var none;
    if (auto* d = cfg.getDynamicObject())
        if (auto* v = d->getProperties().getVarPointer("devices")) return *v;
    return none;
}

var DeckManager::profileById(const String& id) {
    if (auto* a = cfg["profiles"].getArray())
        for (auto& p : *a)
            if (p["id"].toString() == id) return p;
    return {};
}

var DeckManager::pageById(const var& profile, const String& id) {
    if (auto* a = profile["pages"].getArray()) {
        for (auto& p : *a)
            if (p["id"].toString() == id) return p;
        if (!a->isEmpty()) return a->getReference(0);
    }
    return {};
}

String DeckManager::newId(const String& prefix) const { return prefix + String::toHexString(juce::Random::getSystemRandom().nextInt64()).substring(0, 10); }

/** A starting page: a mute key for each channel, the output switch, and volume on the dials. */
var DeckManager::defaultPage(const Model& m, const String& name) {
    var page = obj();
    put(page, "id", newId("pg"));
    put(page, "name", name);
    put(page, "parent", "");
    var keys = obj(), dials = obj();
    int k = 0;
    if (auto* chans = mixer["channels"].getArray())
        for (auto& c : *chans) {
            if (k >= m.screenKeys() - 1) break;
            var a = obj();
            put(a, "t", "mute");
            put(a, "ch", c["id"]);
            put(a, "mix", "all");
            var key = obj();
            put(key, "a", a);
            put(keys, String(k++), key);
        }
    if (m.screenKeys() > 0) {
        var a = obj();
        put(a, "t", "switch");
        var key = obj();
        put(key, "a", a);
        put(keys, String(m.screenKeys() - 1), key);
    }
    int d = 0;
    if (auto* chans = mixer["channels"].getArray())
        for (auto& c : *chans) {
            if (d >= m.dials) break;
            var a = obj();
            put(a, "t", "vol");
            put(a, "ch", c["id"]);
            put(a, "mix", "monitor");
            put(a, "step", 1.0);
            var p = obj();
            put(p, "t", "mute");
            put(p, "ch", c["id"]);
            put(p, "mix", "all");
            var dial = obj();
            put(dial, "a", a);
            put(dial, "p", p);
            put(dials, String(d++), dial);
        }
    if (String(m.id) == "neo") { // the two touch points under the keys: previous / next page
        for (int i = 0; i < 2; ++i) {
            var a = obj();
            put(a, "t", "page");
            put(a, "to", i == 0 ? String("prev") : String("next"));
            var key = obj();
            put(key, "a", a);
            put(keys, String(m.screenKeys() + i), key);
        }
    }
    put(page, "keys", keys);
    put(page, "dials", dials);
    return page;
}

String DeckManager::ensureProfileFor(const Model& m) {
    if (auto* a = cfg["profiles"].getArray())
        for (auto& p : *a)
            if (p["model"].toString() == m.id) return p["id"].toString();
    var p = obj();
    const String id = newId("pr");
    put(p, "id", id);
    put(p, "name", String(m.name));
    put(p, "model", String(m.id));
    juce::Array<var> pages;
    pages.add(defaultPage(m, "Main"));
    put(p, "pages", pages);
    cfg["profiles"].getArray()->add(p);
    return id;
}

/** Keeps only fields we know, with sane values. Returns void for "nothing here". */
var DeckManager::cleanAction(const var& a, int depth) const {
    if (!a.isObject()) return {};
    const String t = a["t"].toString();
    if (!kKeyTypes.contains(t)) return {};
    var o = obj();
    put(o, "t", t);
    auto ch = [&] {
        const String c = a["ch"].toString();
        put(o, "ch", c == "__master" || isId(c) ? c : String());
    };
    auto mix = [&](const char* def) {
        const String x = a["mix"].toString();
        put(o, "mix", x == "all" || isId(x) ? x : String(def));
    };
    if (t == "mute") { ch(); mix("all"); }
    else if (t == "vol") { ch(); mix("monitor"); put(o, "step", juce::jlimit(-12.0, 12.0, a["step"].isVoid() ? 2.0 : double(a["step"]))); }
    else if (t == "setvol") { ch(); mix("monitor"); put(o, "db", juce::jlimit(-60.0, 12.0, double(a["db"]))); }
    else if (t == "voice") { ch(); put(o, "voice", isId(a["voice"].toString()) ? a["voice"].toString() : String("robot")); put(o, "hold", bool(a["hold"])); }
    else if (t == "preset") put(o, "id", isId(a["id"].toString()) ? a["id"].toString() : String());
    else if (t == "fx") ch();
    else if (t == "page") {
        const String to = a["to"].toString();
        put(o, "to", to == "next" || to == "prev" || isId(to) ? to : String("next"));
    } else if (t == "folder") put(o, "page", isId(a["page"].toString()) ? a["page"].toString() : String());
    else if (t == "hotkey") { put(o, "keys", win::comboText(a["keys"].toString())); put(o, "hold", bool(a["hold"])); }
    else if (t == "text") { put(o, "text", str(a["text"], 500)); put(o, "enter", bool(a["enter"])); }
    else if (t == "open") {
        const String target = str(a["target"], 1000);
        put(o, "target", win::isWebAddress(target) || win::isAppLink(target) || win::isProgramName(target) || juce::File::isAbsolutePath(target.unquoted()) ? target : String());
    } else if (t == "media") put(o, "key", kMedia.contains(a["key"].toString()) ? a["key"].toString() : String("playpause"));
    else if (t == "timer") put(o, "sec", juce::jlimit(1, 24 * 3600, a["sec"].isVoid() ? 300 : int(a["sec"])));
    else if (t == "bright") put(o, "step", juce::jlimit(-100, 100, a["step"].isVoid() ? 10 : int(a["step"])));
    else if (t == "multi" || t == "random") {
        if (depth > 1) return {};
        juce::Array<var> steps;
        if (auto* s = a["steps"].getArray())
            for (auto& st : *s) {
                if (steps.size() >= 30) break;
                const var inner = cleanAction(st["a"], 2);
                if (inner.isVoid() || !stepOk(inner["t"].toString())) continue;
                var step = obj();
                put(step, "a", inner);
                if (t == "multi") put(step, "wait", juce::jlimit(0, 10000, int(st["wait"])));
                steps.add(step);
            }
        put(o, "steps", steps);
    } else if (t == "switch2") { // two-state key: each press runs the next one
        if (depth > 0) return {};
        for (const char* k : {"a1", "a2"}) {
            const var inner = cleanAction(a[k], 1);
            if (!inner.isVoid() && (stepOk(inner["t"].toString()) || inner["t"].toString() == "multi")) put(o, k, inner);
        }
    } else if (t == "macro") {
        put(o, "script", str(a["script"], 5000));
        put(o, "enter", a["enter"].isVoid() ? true : bool(a["enter"]));
        put(o, "delay", juce::jlimit(0, 500, int(a["delay"])));
    } else if (t == "close") {
        const String exe = a["exe"].toString().trim().toLowerCase();
        put(o, "exe", win::isProgramName(exe) && exe.endsWith(".exe") ? exe : String());
    } else if (t == "sound") {
        const String file = a["file"].toString();
        const bool okFile = file.length() > 17 && file.substring(0, 16).containsOnly("0123456789abcdef") && file[16] == '.' && kSoundExts.contains(file.substring(17));
        put(o, "file", okFile ? file : String());
        put(o, "name", str(a["name"], 60));
        put(o, "db", juce::jlimit(-40.0, 12.0, double(a["db"])));
        const String mx = a["mix"].toString();
        put(o, "mix", mx == "both" || mx == "monitor" || mx == "stream" || isId(mx) ? mx : String("both"));
        const String mode = a["mode"].toString();
        put(o, "mode", mode == "toggle" || mode == "hold" || mode == "loop" ? mode : String("play"));
    } else if (t == "http") {
        const String m = a["method"].toString().toUpperCase();
        put(o, "method", m == "POST" || m == "PUT" ? m : String("GET"));
        const String url = str(a["url"], 2000);
        put(o, "url", win::isWebAddress(url) ? url : String());
        put(o, "body", str(a["body"], 4000));
        const String ty = a["type"].toString();
        put(o, "type", ty == "form" || ty == "text" ? ty : String("json"));
    } else if (t == "clock") {
        put(o, "fmt", a["fmt"].toString() == "12" ? String("12") : String("24"));
        put(o, "date", bool(a["date"]));
    } else if (t == "stat") put(o, "what", a["what"].toString() == "ram" ? String("ram") : String("cpu"));
    else if (t == "counter") put(o, "step", juce::jlimit(-100, 100, a["step"].isVoid() ? 1 : int(a["step"])));
    else if (t == "power") put(o, "what", a["what"].toString() == "screens" ? String("screens") : String("lock"));
    else if (t == "outdev") {
        const String id = a["id"].toString();
        put(o, "id", id.length() <= 200 && !id.containsAnyOf("\r\n\"<>") ? id : String());
        put(o, "name", str(a["name"], 80));
    } else if (t == "layout") put(o, "id", isId(a["id"].toString()) ? a["id"].toString() : String());
    else if (t == "light") { // a Key Light (or all of them)
        const String id = a["id"].toString();
        put(o, "id", id.isNotEmpty() && id.length() <= 48 && id.containsOnly("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.") ? id : String("all"));
        put(o, "do", kLightDo.contains(a["do"].toString()) ? a["do"].toString() : String("toggle"));
        put(o, "step", juce::jlimit(1, 50, a["step"].isVoid() ? 10 : int(a["step"])));         // % per press or dial click
        put(o, "kstep", juce::jlimit(50, 1000, a["kstep"].isVoid() ? 200 : int(a["kstep"]))); // Kelvin per press or click
        put(o, "bri", juce::jlimit(1, 100, a["bri"].isVoid() ? 50 : int(a["bri"])));
        put(o, "kelvin", juce::jlimit(2900, 7000, a["kelvin"].isVoid() ? 4500 : int(a["kelvin"])));
    } else if (t == "cam") { // a webcam setting, look or position (the camera manager checks it all again)
        put(o, "id", obsName(a["id"]).substring(0, 512));
        put(o, "do", kCamDo.contains(a["do"].toString()) ? a["do"].toString() : String("look"));
        put(o, "look", a["look"].toString().substring(0, 40).retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789"));
        put(o, "pos", a["pos"].toString().substring(0, 40).retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789"));
        put(o, "key", kCamKeys.contains(a["key"].toString()) ? a["key"].toString() : String("zoom"));
        put(o, "step", juce::jlimit(1, 20, a["step"].isVoid() ? 2 : int(a["step"])));
        put(o, "value", juce::jlimit(-1, 7, a["value"].isVoid() ? -1 : int(a["value"])));
    } else if (t == "obs") { // an OBS action (OBS checks the names again when it runs)
        put(o, "do", kObsDo.contains(a["do"].toString()) ? a["do"].toString() : String("scene"));
        put(o, "scene", obsName(a["scene"]));
        put(o, "input", obsName(a["input"]));
        put(o, "source", obsName(a["source"]));
        const String mode = a["mode"].toString();
        put(o, "mode", mode == "on" || mode == "off" ? mode : String("toggle"));
    }
    return o;
}

var DeckManager::cleanKey(const var& k, bool dial) const {
    if (!k.isObject()) return {};
    var o = obj();
    const var a = cleanAction(k["a"], 0);
    if (!a.isVoid()) put(o, "a", a);
    if (dial) {
        const var p = cleanAction(k["p"], 0);
        if (!p.isVoid()) put(o, "p", p);
    }
    if (!dial) {
        const var h = cleanAction(k["h"], 0); // long press
        if (!h.isVoid()) put(o, "h", h);
    }
    auto look = [&](const char* tk, const char* ik, const char* ck, const char* gk) {
        const String title = str(k[tk], 40), icon = k[ik].toString(), colour = k[ck].toString(), img = k[gk].toString();
        if (title.isNotEmpty()) put(o, tk, title);
        if (iconKnown(icon)) put(o, ik, icon);
        if (!parseColour(colour).isTransparent()) put(o, ck, colour);
        if (img.length() == 16 && img.containsOnly("0123456789abcdef")) put(o, gk, img);
    };
    look("title", "icon", "color", "img");
    look("title2", "icon2", "color2", "img2"); // a two-state key's second look
    if (bool(k["hide"])) put(o, "hide", true);
    const String tpos = k["tpos"].toString(), tsize = k["tsize"].toString();
    if (tpos == "top" || tpos == "middle") put(o, "tpos", tpos);
    if (tsize == "s" || tsize == "l") put(o, "tsize", tsize);
    if (!parseColour(k["tcolor"].toString()).isTransparent()) put(o, "tcolor", k["tcolor"].toString());
    if (o.getDynamicObject()->getProperties().isEmpty()) return {};
    return o;
}

// ---------------------------------------------------------------------------------------------- scanning
void DeckManager::applyScan(const std::vector<Found>& found) {
    seen = found;
    if (mixer.isVoid() && host.state) mixer = host.state();
    bool changedCfg = false;
    for (auto& f : found) {
        if (!devices().hasProperty(f.key)) { // first time we see it: remember it, but don't touch it
            var d = obj();
            put(d, "on", false);
            put(d, "model", String(f.model->id));
            put(d, "brightness", 70);
            put(d, "profile", "");
            put(devices(), f.key, d);
            changedCfg = true;
        }
    }
    const bool on = bool(cfg["enabled"]);
    // Drop decks that went away or were switched off.
    for (size_t i = conns.size(); i-- > 0;) {
        const String key = conns[i]->f.key;
        const bool present = std::any_of(found.begin(), found.end(), [&](auto& f) { return f.key == key; });
        if (!on || !present || !bool(devices()[juce::Identifier(key)]["on"]) || conns[i]->gone) disconnect(key, present && !conns[i]->gone);
    }
    if (on)
        for (auto& f : found)
            if (bool(devices()[juce::Identifier(f.key)]["on"])
                && std::none_of(conns.begin(), conns.end(), [&](auto& c) { return c->f.key == f.key; }))
                connect(f);
    if (changedCfg) save();
    emitView();
}

int DeckManager::brightnessOf(const String& key) { return juce::jlimit(0, 100, int(devices()[juce::Identifier(key)]["brightness"])); }

void DeckManager::connect(const Found& f) {
    auto t = opener ? opener(f) : nullptr;
    if (!t) {
        openFailed.insert(f.key);
        return;
    }
    openFailed.erase(f.key);
    var dev = devices()[juce::Identifier(f.key)];
    String profile = dev["profile"].toString();
    if (profileById(profile).isVoid() || profileById(profile)["model"].toString() != f.model->id) {
        profile = ensureProfileFor(*f.model);
        put(dev, "profile", profile);
        save();
    }
    auto c = std::make_unique<Conn>(f, std::move(t));
    c->bright = brightnessOf(f.key);
    c->profile = profile;
    c->page = pageById(profileById(profile), "")["id"].toString();
    c->pngs.assign(size_t(f.model->screenKeys()), {});
    c->lastInput = nowMs();
    c->queue(-1, hello(c->m, c->bright));
    refresh(*c, true);
    Conn* raw = c.get();
    c->th = std::thread([raw] { raw->run(); });
    conns.push_back(std::move(c));
}

void DeckManager::disconnect(const String& key, bool sayGoodbye) {
    for (size_t i = 0; i < conns.size(); ++i)
        if (conns[i]->f.key == key) {
            auto& c = *conns[i];
            c.quit = true;
            if (c.th.joinable()) c.th.join();
            if (sayGoodbye && !c.gone)
                for (auto& r : goodbye(c.m)) c.t->send(r);
            conns.erase(conns.begin() + std::ptrdiff_t(i));
            return;
        }
}

// ---------------------------------------------------------------------------------------------- drawing
juce::Image DeckManager::loadImage(const String& id) {
    if (id.isEmpty()) return {};
    if (auto it = images.find(id); it != images.end()) return it->second;
    const juce::File f = dir.getChildFile("deck-images").getChildFile(id + ".png");
    juce::Image img = f.existsAsFile() ? juce::ImageFileFormat::loadFrom(f) : juce::Image();
    images[id] = img;
    return img;
}

String DeckManager::storeImage(const String& dataUrl, String& error) {
    // data:image/png;base64,... or image/jpeg, at most 4 MB of base64
    const int comma = dataUrl.indexOfChar(',');
    if (!dataUrl.startsWith("data:image/") || comma < 0 || !dataUrl.substring(0, comma).endsWith(";base64") || dataUrl.length() > 4 * 1024 * 1024) {
        error = "That isn't a picture";
        return {};
    }
    juce::MemoryOutputStream raw;
    if (!juce::Base64::convertFromBase64(raw, dataUrl.substring(comma + 1))) {
        error = "That isn't a picture";
        return {};
    }
    return storeImageData(raw.getData(), raw.getDataSize(), error);
}

String DeckManager::storeImageData(const void* data, size_t size, String& error) {
    juce::Image img = size > 0 && size <= 8 * 1024 * 1024 ? juce::ImageFileFormat::loadFrom(data, size) : juce::Image();
    if (!img.isValid() || img.getWidth() > 8000 || img.getHeight() > 8000) {
        error = "That picture couldn't be read";
        return {};
    }
    // Stored small and as PNG: decks never need more than 196 px, and re-encoding drops anything odd in the file.
    const int side = 288;
    const float scale = std::min(1.0f, float(side) / float(std::max(img.getWidth(), img.getHeight())));
    juce::Image small = img.rescaled(std::max(1, int(float(img.getWidth()) * scale)), std::max(1, int(float(img.getHeight()) * scale)),
                                     juce::Graphics::highResamplingQuality);
    juce::MemoryOutputStream png;
    juce::PNGImageFormat().writeImageToStream(small, png);
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < png.getDataSize(); ++i) h = (h ^ static_cast<const uint8_t*>(png.getData())[i]) * 1099511628211ull;
    const String id = String::toHexString(juce::int64(h)).paddedLeft('0', 16).substring(0, 16);
    const juce::File folder = dir.getChildFile("deck-images");
    folder.createDirectory();
    folder.getChildFile(id + ".png").replaceWithData(png.getData(), png.getDataSize());
    images[id] = small;
    return id;
}

Look DeckManager::lookFor(const var& key, bool dial, const String& profileId, const String& pageId, int index) {
    Look l;
    if (!key.isObject()) {
        l.empty = true;
        return l;
    }
    const var a = key["a"];
    const String t = a["t"].toString();
    String title, icon, value;
    juce::Colour colour;
    const var ch = channelOf(mixer, a["ch"].toString());
    const String mixId = a["mix"].toString();
    auto chName = [&] { return a["ch"].toString() == "__master" ? String("Master") : ch["name"].toString(); };
    auto dbOf = [&]() -> double {
        if (a["ch"].toString() == "__master") {
            if (auto* ms = mixer["mixes"].getArray())
                for (auto& m : *ms)
                    if (m["id"].toString() == mixId || mixId == "all") return double(m["db"]);
            return 0;
        }
        const var lv = ch["levels"][juce::Identifier(mixId == "all" || mixId.isEmpty() ? "monitor" : mixId)];
        return double(lv["db"]);
    };
    if (t == "mute") {
        title = chName();
        icon = ch["icon"].toString().isNotEmpty() ? ch["icon"].toString() : String("speaker");
        colour = parseColour(ch["color"].toString());
        bool muted = false;
        if (a["ch"].toString() == "__master") {
            if (auto* ms = mixer["mixes"].getArray())
                for (auto& m : *ms)
                    if (m["id"].toString() == mixId || mixId == "all") muted = muted || bool(m["mute"]);
        } else if (auto* lv = ch["levels"].getDynamicObject()) {
            int count = 0, on = 0;
            for (auto& p : lv->getProperties())
                if (mixId == "all" || p.name.toString() == mixId) {
                    ++count;
                    on += bool(p.value["mute"]) ? 1 : 0;
                }
            muted = count > 0 && on == count;
        }
        if (muted) {
            l.state = Look::Muted;
            icon = "muted";
        }
    } else if (t == "vol") {
        const double db = dbOf();
        title = chName();
        icon = dial ? (ch["icon"].toString().isNotEmpty() ? ch["icon"].toString() : String("speaker")) : double(a["step"]) >= 0 ? "speaker" : "vol2";
        colour = parseColour(ch["color"].toString());
        value = fmtDb(db);
        l.level = levelOf(db);
    } else if (t == "setvol") {
        title = chName();
        icon = "sliders";
        colour = parseColour(ch["color"].toString());
        value = fmtDb(double(a["db"]));
    } else if (t == "voice") {
        icon = "masks";
        if (auto* vs = mixer["voices"].getArray())
            for (auto& v : *vs)
                if (v["id"].toString() == a["voice"].toString()) title = v["name"].toString();
        if (ch["voice"].toString() == a["voice"].toString() && a["voice"].toString() != "off") l.state = Look::On;
    } else if (t == "preset") {
        icon = "save";
        if (auto* ps = mixer["presets"].getArray())
            for (auto& p : *ps)
                if (p["id"].toString() == a["id"].toString()) title = p["name"].toString();
        if (mixer["activePreset"].toString() == a["id"].toString()) l.state = Look::On;
    } else if (t == "fx") {
        title = chName();
        icon = "fx";
        colour = parseColour(ch["color"].toString());
        if (int(ch["fx"]) > 0 && int(ch["fxOn"]) == 0) l.state = Look::Dim;
    } else if (t == "switch") {
        icon = "headphones";
        title = mixer["me"].toString().upToFirstOccurrenceOf(" (", false, false);
    } else if (t == "page") {
        icon = a["to"].toString() == "prev" ? "prev" : "next";
        if (a["to"].toString() != "next" && a["to"].toString() != "prev") title = pageById(profileById(profileId), a["to"].toString())["name"].toString();
    } else if (t == "folder") {
        icon = "folder";
        title = pageById(profileById(profileId), a["page"].toString())["name"].toString();
    } else if (t == "back") icon = "back";
    else if (t == "hotkey") { icon = bool(a["hold"]) ? "ptt" : "keyboard"; title = a["keys"].toString(); }
    else if (t == "text") icon = "text";
    else if (t == "open") icon = win::isWebAddress(a["target"].toString()) ? "browser" : "rocket";
    else if (t == "media") {
        static const std::map<String, const char*> mi{{"playpause", "playpause"}, {"next", "skipf"}, {"previous", "skipb"}, {"stop", "stop"},
                                                         {"volup", "speaker"}, {"voldown", "vol2"}, {"mute", "muted"}};
        auto it = mi.find(a["key"].toString());
        icon = it != mi.end() ? it->second : "music";
    } else if (t == "multi") icon = "multi";
    else if (t == "timer") {
        icon = "stopwatch";
        const auto it = timers.find(profileId + "/" + pageId + "/" + String(index));
        const int total = int(a["sec"]);
        int left = total;
        if (it != timers.end() && it->second.endsAt) {
            left = int(std::max<juce::int64>(0, (it->second.endsAt - nowMs() + 999) / 1000));
            l.state = Look::On;
        }
        if (it != timers.end() && it->second.doneAt && nowMs() - it->second.doneAt < 10000) l.state = Look::Alert;
        value = String(left / 60) + ":" + String(left % 60).paddedLeft('0', 2);
    } else if (t == "bright") icon = int(a["step"]) >= 0 ? "brightup" : "sun";
    else if (t == "switch2") {
        icon = "repeat";
        if (toggles[profileId + "/" + pageId + "/" + String(index)] == 1) l.state = Look::On;
    } else if (t == "random") icon = "sparkles";
    else if (t == "macro") icon = "keyboard";
    else if (t == "close") { icon = "x"; title = a["exe"].toString().upToLastOccurrenceOf(".", false, false); }
    else if (t == "sound") {
        icon = "music";
        title = a["name"].toString();
        const auto it = voices.find(profileId + "/" + pageId + "/" + String(index));
        if (it != voices.end() && host.soundPlaying && host.soundPlaying(it->second)) l.state = Look::On;
    } else if (t == "soundstop") { icon = "stop"; title = "Stop sounds"; }
    else if (t == "http") icon = "bolt";
    else if (t == "clock") {
        const auto now = juce::Time::getCurrentTime();
        value = a["fmt"].toString() == "12" ? now.formatted("%I:%M").trimCharactersAtStart("0") + (now.getHours() < 12 ? " AM" : " PM") : now.formatted("%H:%M");
        if (bool(a["date"])) title = now.formatted("%a %d %b");
        icon = "clock";
    } else if (t == "stat") {
        const float pct = a["what"].toString() == "ram" ? ram : cpu;
        icon = a["what"].toString() == "ram" ? "layers" : "cpu";
        title = a["what"].toString() == "ram" ? "RAM" : "CPU";
        value = String(juce::roundToInt(pct)) + "%";
        l.level = pct / 100.0f;
    } else if (t == "counter") {
        icon = "hash";
        value = String(int(state("counters")[juce::Identifier(profileId + "/" + pageId + "/" + String(index))]));
    } else if (t == "stopwatch") {
        icon = "stopwatch";
        const auto it = watches.find(profileId + "/" + pageId + "/" + String(index));
        juce::int64 ms = 0;
        if (it != watches.end()) {
            ms = it->second.total + (it->second.startedAt ? nowMs() - it->second.startedAt : 0);
            if (it->second.startedAt) l.state = Look::On;
        }
        const int sec = int(ms / 1000);
        value = (sec >= 3600 ? String(sec / 3600) + ":" + String(sec / 60 % 60).paddedLeft('0', 2) : String(sec / 60)) + ":" + String(sec % 60).paddedLeft('0', 2)
                + (sec < 3600 ? "." + String(int(ms / 100 % 10)) : String());
    } else if (t == "power") { icon = a["what"].toString() == "screens" ? "moon" : "lock"; title = a["what"].toString() == "screens" ? "Screens off" : "Lock"; }
    else if (t == "outdev") { icon = "speaker"; title = a["name"].toString(); }
    else if (t == "layout") { icon = "layers"; title = profileById(a["id"].toString())["name"].toString(); }
    else if (t == "sleep") { icon = "moon"; title = "Sleep"; }
    else if (t == "light") {
        // One light, or all ticked lights together.
        const String id = a["id"].toString(), d = a["do"].toString();
        int count = 0, on = 0, bri = 0, kelvin = 0, here = 0;
        String name;
        if (auto* ls = mixer["lights"].getArray())
            for (auto& lv : *ls)
                if (id == "all" || lv["id"].toString() == id) {
                    ++count;
                    here += bool(lv["present"]) ? 1 : 0;
                    if (bool(lv["power"])) { ++on; bri += int(lv["bri"]); kelvin += int(lv["kelvin"]); }
                    name = lv["name"].toString();
                }
        icon = d == "up" ? "brightup" : d == "down" ? "sun" : d == "warmer" || d == "cooler" || d == "temp" ? "flame" : "bulb";
        title = id == "all" || count != 1 ? String("Lights") : name;
        if (on) {
            l.state = Look::On;
            value = d == "temp" || d == "warmer" || d == "cooler" ? String(kelvin / on) + "K" : String(bri / on) + "%";
            l.level = d == "temp" ? float(kelvin / on - 2900) / 4100.0f : float(bri / on) / 100.0f;
        } else value = count ? "Off" : "";
        if (count && !here) l.state = Look::Dim; // the light isn't answering
    } else if (t == "cam") {
        var cam;
        if (auto* cs = mixer["cams"].getArray())
            for (auto& c : *cs)
                if (c["id"].toString() == a["id"].toString()) cam = c;
        const String d = a["do"].toString(), key = a["key"].toString();
        auto nameIn = [&](const char* list, const String& id) {
            if (auto* xs = cam[list].getArray())
                for (auto& x : *xs)
                    if (x["id"].toString() == id) return x["name"].toString();
            return String();
        };
        icon = "camera";
        title = cam["name"].toString().upToFirstOccurrenceOf(" (", false, false);
        if (d == "look") title = nameIn("looks", a["look"].toString());
        else if (d == "pos") { title = nameIn("positions", a["pos"].toString()); icon = "target"; }
        else if (d == "home") { title = "Home"; icon = "home"; }
        else if (d == "zoomin" || d == "zoomout") { title = d == "zoomin" ? "Zoom in" : "Zoom out"; icon = d == "zoomin" ? "plus" : "zoom"; }
        else if (d == "left" || d == "right" || d == "up" || d == "down") { icon = d == "left" ? "chevl" : d == "right" ? "chevr" : d == "up" ? "up" : "down"; title = "Camera"; }
        else if (d == "af" || d == "ae") {
            const var c = cam["ctrls"][juce::Identifier(d == "af" ? "focus" : "exposure")];
            title = d == "af" ? "Autofocus" : "Auto exposure";
            icon = d == "af" ? "target" : "sun";
            if (bool(c["auto"])) l.state = Look::On;
        } else if (d == "dial") {
            const var c = cam["ctrls"][juce::Identifier(key)];
            title = key.substring(0, 1).toUpperCase() + key.substring(1);
            icon = key == "zoom" ? "zoom" : key == "pan" || key == "tilt" ? "move" : "camera";
            if (c.isObject() && int(c["max"]) > int(c["min"])) {
                const float f = float(int(c["v"]) - int(c["min"])) / float(int(c["max"]) - int(c["min"]));
                l.level = f;
                value = String(juce::roundToInt(f * 100)) + "%";
            }
        }
        else if (d == "track" || d == "aimode") {
            static const char* modes[] = {"No tracking", "Tracking", "Upper body", "Close-up", "Headless", "Lower body", "Desk", "Whiteboard"};
            const int v = int(a["value"]);
            title = d == "track" ? String("Tracking") : String(modes[juce::jlimit(0, 7, v)]);
            icon = "target";
            if (d == "track" ? int(cam["tracking"]) > 0 : (v > 0 && int(cam["tracking"]) == v)) l.state = Look::On;
        } else if (d == "style") {
            static const char* styles[] = {"Headroom", "Standard", "Motion"};
            title = styles[juce::jlimit(0, 2, int(a["value"]))];
            icon = "target";
        } else if (d == "framing") {
            static const char* fr[] = {"Framing off", "Framing: me", "Framing: group"};
            title = fr[juce::jlimit(0, 2, int(a["value"]))];
            icon = "screen";
        } else if (d == "sleep") {
            title = bool(cam["sleeping"]) ? "Asleep" : "Sleep";
            icon = "moon";
            if (bool(cam["sleeping"])) l.state = Look::On;
        }
        if (cam.isVoid() || !bool(cam["present"])) l.state = Look::Dim; // not plugged in, or not ticked for control
    } else if (t == "obs") {
        const var st = mixer["obs"];
        const String d = a["do"].toString();
        if (d == "scene") {
            icon = "screen";
            title = a["scene"].toString();
            if (st["scene"].toString() == title && title.isNotEmpty()) l.state = Look::On;
        } else if (d == "record") {
            icon = "record";
            title = bool(st["recPaused"]) ? "Paused" : bool(st["rec"]) ? "Recording" : "Record";
            if (bool(st["rec"])) l.state = bool(st["recPaused"]) ? Look::On : Look::Alert;
        } else if (d == "recpause") {
            icon = "pause";
            title = "Pause";
            if (bool(st["recPaused"])) l.state = Look::On;
        } else if (d == "stream") {
            icon = "broadcast";
            title = bool(st["stream"]) ? "Live" : "Go live";
            if (bool(st["stream"])) l.state = Look::Alert;
        } else if (d == "vcam") {
            icon = "camera";
            title = "Virtual cam";
            if (bool(st["vcam"])) l.state = Look::On;
        } else if (d == "replay") {
            icon = "repeat";
            title = "Replay";
            if (bool(st["replay"])) l.state = Look::On;
        } else if (d == "replaysave") {
            icon = "save";
            title = "Save replay";
        } else if (d == "mute") {
            title = a["input"].toString();
            const var mu = st["muted"];
            const bool muted = title.isNotEmpty() && mu.hasProperty(juce::Identifier(title)) && bool(mu[juce::Identifier(title)]);
            icon = muted ? "micoff" : "mic";
            if (muted) l.state = Look::Muted;
        } else if (d == "source") {
            title = a["source"].toString();
            const var sc = a["scene"].toString().isNotEmpty() ? st["sources"][juce::Identifier(a["scene"].toString())] : var();
            const bool shown = title.isNotEmpty() && sc.hasProperty(juce::Identifier(title)) && bool(sc[juce::Identifier(title)]);
            icon = shown ? "eye" : "eyeoff";
            if (shown) l.state = Look::On;
        }
        if (!bool(st["connected"])) l.state = Look::Dim; // OBS isn't open or connected
    }
    else if (key["img"].toString().isEmpty() && key["icon"].toString().isEmpty() && key["title"].toString().isEmpty() && !dial) l.empty = true;

    if (dial && t == "vol") {
        const double db = dbOf();
        value = fmtDb(db);
        l.level = levelOf(db);
        // Muted channels show red on the strip too.
        const var p = key["p"];
        if (p["t"].toString() == "mute" && ch["levels"].isObject()) {
            const var lv = ch["levels"][juce::Identifier(mixId == "all" || mixId.isEmpty() ? "monitor" : mixId)];
            if (bool(lv["mute"])) l.state = Look::Muted;
        }
    }
    l.title = key["title"].toString().isNotEmpty() ? key["title"].toString() : title;
    l.icon = key["icon"].toString().isNotEmpty() && l.state != Look::Muted ? key["icon"].toString() : icon;
    l.value = value;
    l.color = !parseColour(key["color"].toString()).isTransparent() ? parseColour(key["color"].toString()) : colour;
    l.hideTitle = bool(key["hide"]);
    if (key["img"].toString().isNotEmpty()) {
        l.imageId = key["img"].toString();
        l.image = loadImage(l.imageId);
        l.empty = false;
    }
    // A two-state key in its second state shows its second look, if it has one.
    if (t == "switch2" && l.state == Look::On) {
        const bool own = key["title2"].toString().isNotEmpty() || key["icon2"].toString().isNotEmpty() || key["img2"].toString().isNotEmpty() || key["color2"].toString().isNotEmpty();
        if (own) l.state = Look::Normal;
        if (key["title2"].toString().isNotEmpty()) l.title = key["title2"].toString();
        if (key["icon2"].toString().isNotEmpty()) l.icon = key["icon2"].toString();
        if (!parseColour(key["color2"].toString()).isTransparent()) l.color = parseColour(key["color2"].toString());
        if (key["img2"].toString().isNotEmpty()) {
            l.imageId = key["img2"].toString();
            l.image = loadImage(l.imageId);
        }
    }
    l.titlePos = key["tpos"].toString() == "top" ? 0 : key["tpos"].toString() == "middle" ? 1 : 2;
    l.titleScale = key["tsize"].toString() == "s" ? 0.8f : key["tsize"].toString() == "l" ? 1.3f : 1.0f;
    l.titleColour = parseColour(key["tcolor"].toString());
    return l;
}

/** Back key look in a folder's top-left slot. */
static Look backLook() {
    Look l;
    l.icon = "back";
    l.title = "Back";
    return l;
}

void DeckManager::refresh(Conn& c, bool force) {
    const var profile = profileById(c.profile);
    const var page = pageById(profile, c.page);
    const bool folder = page["parent"].toString().isNotEmpty();
    const bool ident = identifyUntil.count(c.f.key) && nowMs() < identifyUntil[c.f.key];
    bool anyKey = false;
    for (int i = 0; i < c.m.screenKeys(); ++i) {
        Look l = folder && i == 0 ? backLook() : lookFor(page["keys"][juce::Identifier(String(i))], false, c.profile, c.page, i);
        const String sig = ident ? "#" + String(i) : l.signature();
        if (!force && c.sigs[i] == sig) continue;
        c.sigs[i] = sig;
        const auto sz = keySize(c.m, i);
        const int w = i == c.m.wideKey ? sz.getWidth() * 2 : sz.getWidth(), h = sz.getHeight();
        const juce::Image pic = ident ? drawNumber(i + 1, w, h) : drawKey(l, w, h);
        const Bytes enc = encodeKey(c.m, i, pic);
        if (c.m.family == Family::Ulanzi) {
            if (size_t(i) < c.pngs.size()) c.pngs[size_t(i)] = enc;
            c.bundleDirty = true;
            c.dirtyAt = nowMs();
        } else {
            c.queue(i, keyImage(c.m, i, enc));
            anyKey = true;
        }
    }
    if (anyKey && c.m.family == Family::Mirabox) c.queue(5000, flush(c.m));
    if (c.m.screen == Screen::PlusStrip && c.m.dials > 0) {
        const int w = c.m.screenW / c.m.dials;
        for (int d = 0; d < c.m.dials; ++d) {
            const Look l = lookFor(page["dials"][juce::Identifier(String(d))], true, c.profile, c.page, d);
            const String sig = l.signature();
            if (!force && c.sigs[1000 + d] == sig) continue;
            c.sigs[1000 + d] = sig;
            c.queue(1000 + d, screenImage(c.m, d * w, 0, w, c.m.screenH, encodeScreen(c.m, drawSegment(l, w, c.m.screenH))));
        }
    }
    if (c.m.screen == Screen::NeoInfo) {
        const String top = page["name"].toString(), bottom = juce::Time::getCurrentTime().formatted("%H:%M");
        const String sig = top + "|" + bottom;
        if (force || c.sigs[2000] != sig) {
            c.sigs[2000] = sig;
            c.queue(2000, screenImage(c.m, 0, 0, c.m.screenW, c.m.screenH, encodeScreen(c.m, drawInfo(top, bottom, c.m.screenW, c.m.screenH))));
        }
    }
    // Ulanzi: one bundle for everything, after changes settle and no more than every 1.5 s (the firmware is slow to unpack).
    if (c.m.family == Family::Ulanzi && c.bundleDirty && (force || (nowMs() - c.dirtyAt >= 350 && nowMs() - c.lastBundle >= 1500))) {
        c.bundleDirty = false;
        c.lastBundle = nowMs();
        // The D200 drops off USB for a moment while it unpacks a bundle. When it comes back, don't send it the same pictures again.
        uint64_t hsh = 1469598103934665603ull;
        for (auto& p : c.pngs)
            for (uint8_t b : p) hsh = (hsh ^ b) * 1099511628211ull;
        auto& last = ulanziSent[c.f.key];
        if (!(last.first == hsh && nowMs() - last.second < 30000)) {
            last = {hsh, nowMs()};
            c.queueBundle(c.pngs);
        }
    }
}

/** Key pictures for the page shown in the Deck page, sent only when they change. */
void DeckManager::refreshWatch(bool force) {
    if (!host.emit || watchProfile.isEmpty()) return;
    const var profile = profileById(watchProfile);
    const Model* m = findModel(profile["model"].toString());
    if (!m) return;
    const var page = pageById(profile, watchPage);
    const bool folder = page["parent"].toString().isNotEmpty();
    var keys = obj(), dials = obj();
    bool any = false;
    const int px = 144;
    for (int i = 0; i < m->keyCount(); ++i) {
        const Look l = folder && i == 0 ? backLook() : lookFor(page["keys"][juce::Identifier(String(i))], false, watchProfile, watchPage, i);
        const String sig = l.signature();
        const String k = "k" + String(i);
        if (!force && watchSigs[k] == sig) continue;
        watchSigs[k] = sig;
        const int w = i == m->wideKey ? px * 2 : px;
        const int h = m->keyW > 0 ? px * m->keyH / m->keyW : px;
        put(keys, String(i), dataUri(drawKey(l, w, h)));
        any = true;
    }
    for (int d = 0; d < m->dials; ++d) {
        const Look l = lookFor(page["dials"][juce::Identifier(String(d))], true, watchProfile, watchPage, d);
        const String sig = l.signature();
        const String k = "d" + String(d);
        if (!force && watchSigs[k] == sig) continue;
        watchSigs[k] = sig;
        put(dials, String(d), dataUri(drawSegment(l, 240, 120)));
        any = true;
    }
    if (!any) return;
    var ev = obj();
    put(ev, "profile", watchProfile);
    put(ev, "page", page["id"]);
    put(ev, "keys", keys);
    put(ev, "dials", dials);
    put(ev, "full", force);
    host.emit("deck.keys", ev);
}

// ---------------------------------------------------------------------------------------------- tick
void DeckManager::tick() {
    ++frame;
    {
        std::vector<Found> found;
        bool fresh = false;
        {
            std::lock_guard<std::mutex> l(scanLock);
            if (scanFresh) {
                found = std::move(scanResult);
                fresh = true;
                scanFresh = false;
                if (elgatoRunning != scanElgato) {
                    elgatoRunning = scanElgato;
                    emitView();
                }
            }
        }
        if (fresh) applyScan(found);
    }
    // Decks that were unplugged.
    for (size_t i = conns.size(); i-- > 0;)
        if (conns[i]->gone) disconnect(conns[i]->f.key, false);

    // Input from every deck.
    for (auto& c : conns) {
        std::vector<Event> evs;
        {
            std::lock_guard<std::mutex> l(c->lock);
            evs.swap(c->in);
        }
        for (auto& e : evs) handle(c.get(), c->profile, c->page, c->stack, e);
    }

    // Timers that ran out.
    for (auto& [k, t] : timers)
        if (t.endsAt && nowMs() >= t.endsAt) {
            t.endsAt = 0;
            t.doneAt = nowMs();
        }

    // Long presses that have been held long enough.
    for (auto& [pk, p] : presses) {
        if (p.fired || nowMs() - p.at < 500) continue;
        p.fired = true;
        const String connKey = pk.upToFirstOccurrenceOf("|", false, false), tk = pk.fromFirstOccurrenceOf("|", false, false);
        const String prof = tk.upToFirstOccurrenceOf("/", false, false), pg = tk.fromFirstOccurrenceOf("/", false, false).upToLastOccurrenceOf("/", false, false);
        const var key = pageById(profileById(prof), pg)["keys"][juce::Identifier(tk.fromLastOccurrenceOf("/", false, false))];
        Conn* conn = nullptr;
        for (auto& c : conns)
            if (c->f.key == connKey) conn = c.get();
        if (key["h"].isObject()) {
            String page = conn ? conn->page : pg;
            std::vector<String> none;
            runAction(key["h"], true, true, 0, conn, prof, conn ? conn->page : page, conn ? conn->stack : none, tk + "^");
        } else if (key["a"]["t"].toString() == "counter") { // long press resets
            state("counters").getDynamicObject()->setProperty(tk, 0);
            stateDirty = true;
        } else if (key["a"]["t"].toString() == "stopwatch") watches.erase(tk);
    }

    // Once a second: meters for CPU / memory keys, idle sleep, settings worth keeping.
    if (frame % 30 == 0) {
        if (host.stat) {
            cpu = host.stat("cpu");
            ram = host.stat("ram");
        }
        for (auto& c : conns) {
            const int mins = int(devices()[juce::Identifier(c->f.key)]["sleep"]);
            if (mins > 0 && !c->asleep && nowMs() - c->lastInput > juce::int64(mins) * 60000) {
                c->asleep = true;
                c->queue(3000, brightness(c->m, 0));
            }
        }
        if (stateDirty && frame % 150 == 0) {
            stateDirty = false;
            save();
        }
    }
    if (frame % 15 == 0) smartPages();

    // Live state, ten times a second.
    if (frame % 3 == 0) {
        mixer = host.state ? host.state() : var();
        for (auto& c : conns) refresh(*c, false);
        refreshWatch(false);
    }
}

// ---------------------------------------------------------------------------------------------- actions
var& DeckManager::state(const char* bag) {
    if (!cfg["state"].isObject()) put(cfg, "state", obj());
    auto* st = cfg["state"].getDynamicObject();
    if (!st->getProperty(bag).isObject()) st->setProperty(bag, obj());
    return *st->getProperties().getVarPointer(bag);
}

String DeckManager::soundFile(const String& id) const {
    if (id.length() < 18 || id.containsAnyOf("/\\:")) return {};
    return dir.getChildFile("deck-sounds").getChildFile(id).getFullPathName();
}

/** A copy of the sound kept with the deck settings, so the key still works if the original moves. */
String DeckManager::storeSound(const String& path, String& error) {
    const juce::File src(path);
    if (!src.existsAsFile() || !kSoundExts.contains(src.getFileExtension().substring(1).toLowerCase())) {
        error = "Pick a WAV, MP3, OGG, FLAC or AIFF file";
        return {};
    }
    if (src.getSize() > 50 * 1024 * 1024) {
        error = "That sound is over 50 MB";
        return {};
    }
    juce::MemoryBlock data;
    if (!src.loadFileAsData(data)) {
        error = "That file couldn't be read";
        return {};
    }
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < data.getSize(); ++i) h = (h ^ static_cast<const uint8_t*>(data.getData())[i]) * 1099511628211ull;
    const String id = String::toHexString(juce::int64(h)).paddedLeft('0', 16).substring(0, 16) + "." + src.getFileExtension().substring(1).toLowerCase();
    const juce::File folder = dir.getChildFile("deck-sounds");
    folder.createDirectory();
    if (!folder.getChildFile(id).existsAsFile()) folder.getChildFile(id).replaceWithData(data.getData(), data.getSize());
    return id;
}

/** Runs a macro's steps on the message thread, each after the waits before it. */
void DeckManager::runMacro(const String& script, bool newlineEnter, int delayMs) {
    const auto steps = parseMacro(script, newlineEnter);
    std::weak_ptr<std::atomic<bool>> weak = alive;
    int at = 0;
    for (auto& st : steps) {
        if (st.kind == MacroStep::Pause) {
            at += st.ms;
            continue;
        }
        auto fire = [this, weak, st] {
            auto ok = weak.lock();
            if (!ok || !*ok) return;
            switch (st.kind) {
                case MacroStep::Text: if (host.type) host.type(st.text); break;
                case MacroStep::Chord: if (host.keys) host.keys(st.vks, true, true); break;
                case MacroStep::Down: if (host.keys) host.keys(st.vks, true, false); break;
                case MacroStep::Up: if (host.keys) host.keys(st.vks, false, true); break;
                case MacroStep::Mouse: if (host.mouse) host.mouse(st.text, st.x, st.y); break;
                case MacroStep::Pause: break;
            }
        };
        if (at == 0) fire();
        else juce::Timer::callAfterDelay(at, fire);
        at += delayMs;
    }
}

/** Pages set to follow an app: show them while that app is in front, then go back. */
void DeckManager::smartPages() {
    if (!host.foreground) return;
    const String fg = host.foreground();
    if (fg == lastFg || fg.isEmpty() || fg == "jimmymixer.exe") return; // editing in Jimmy Mixer doesn't count
    lastFg = fg;
    for (auto& c : conns) {
        String match;
        if (auto* pages = profileById(c->profile)["pages"].getArray())
            for (auto& p : *pages)
                if (p["app"].toString().equalsIgnoreCase(fg)) match = p["id"].toString();
        if (match.isNotEmpty() && match != c->page) {
            if (c->autoFrom.isEmpty()) c->autoFrom = c->page;
            c->page = match;
            c->stack.clear();
            refresh(*c, false);
        } else if (match.isEmpty() && c->autoFrom.isNotEmpty()) {
            c->page = c->autoFrom;
            c->autoFrom = {};
            c->stack.clear();
            refresh(*c, false);
        }
    }
}

void DeckManager::navigate(const String& profileId, String& pageId, std::vector<String>& stack, const String& to) {
    const var profile = profileById(profileId);
    auto* pages = profile["pages"].getArray();
    if (!pages || pages->isEmpty()) return;
    const var cur = pageById(profile, pageId);
    if (to == "next" || to == "prev") {
        juce::Array<var> roots;
        for (auto& p : *pages)
            if (p["parent"].toString().isEmpty()) roots.add(p);
        int at = 0;
        for (int i = 0; i < roots.size(); ++i)
            if (roots[i]["id"] == (cur["parent"].toString().isEmpty() ? cur["id"] : var(stack.empty() ? String() : stack.front()))) at = i;
        if (roots.isEmpty()) return;
        at = (at + (to == "next" ? 1 : -1) + roots.size()) % roots.size();
        pageId = roots[at]["id"].toString();
        stack.clear();
        return;
    }
    if (to == "back") {
        if (stack.empty()) pageId = cur["parent"].toString().isNotEmpty() ? cur["parent"].toString() : pageId;
        else {
            pageId = stack.back();
            stack.pop_back();
        }
        return;
    }
    const var target = pageById(profile, to);
    if (target["id"].toString() != to) return;
    if (target["parent"].toString().isNotEmpty()) stack.push_back(pageId); // into a folder
    else stack.clear();
    pageId = to;
}

void DeckManager::runAction(const var& a, bool down, bool up, int turn, Conn* c, const String& profileId, String& pageId,
                            std::vector<String>& stack, const String& timerKey) {
    const String t = a["t"].toString();
    if (t.isEmpty() || !host.run) return;
    const String ch = a["ch"].toString(), mix = a["mix"].toString().isNotEmpty() ? a["mix"].toString() : String("monitor");
    const bool master = ch == "__master";
    auto cmd = [&](const char* name) {
        var r = obj();
        put(r, "cmd", String(name));
        return r;
    };
    if (t == "mute" && down) {
        var r = cmd(master ? "master.mute" : "channel.mute");
        put(r, "id", ch);
        put(r, "mix", master && mix == "all" ? String("monitor") : mix);
        host.run(r);
    } else if (t == "vol" && (turn != 0 || down)) {
        const double step = double(a["step"]);
        var r = cmd(master ? "master.level" : "channel.level");
        put(r, "id", ch);
        put(r, "mix", master && mix == "all" ? String("monitor") : mix);
        put(r, "delta", turn != 0 ? juce::jlimit(-12.0, 12.0, std::abs(step) * turn) : step);
        host.run(r);
    } else if (t == "setvol" && down) {
        var r = cmd(master ? "master.level" : "channel.level");
        put(r, "id", ch);
        put(r, "mix", master && mix == "all" ? String("monitor") : mix);
        put(r, "db", double(a["db"]));
        host.run(r);
    } else if (t == "voice") {
        const bool hold = bool(a["hold"]) && !(down && up); // a multi-action step is a single tap
        if (down || (hold && up)) {
            var r = cmd("voicefx.set");
            put(r, "channel", ch);
            put(r, "voice", hold && up ? String("off") : a["voice"].toString());
            put(r, "toggle", !hold);
            host.run(r);
        }
    } else if (t == "preset" && down) {
        var r = cmd("preset.apply");
        put(r, "id", a["id"]);
        host.run(r);
    } else if (t == "fx" && down) {
        var r = cmd("chain.bypass");
        put(r, "channel", ch);
        host.run(r);
    } else if (t == "switch" && down) host.run(cmd("monitor.switch"));
    else if (t == "page" && (down || turn)) navigate(profileId, pageId, stack, turn < 0 ? String("prev") : turn > 0 ? String("next") : a["to"].toString());
    else if (t == "folder" && down) navigate(profileId, pageId, stack, a["page"].toString());
    else if (t == "back" && down) navigate(profileId, pageId, stack, "back");
    else if (t == "hotkey") {
        const auto vks = win::parseCombo(a["keys"].toString());
        if (vks.empty()) return;
        if (bool(a["hold"])) {
            if (down || up) host.keys(vks, down, up);
        } else if (down) host.keys(vks, true, true);
    } else if (t == "text" && down) host.type(a["text"].toString() + (bool(a["enter"]) ? "\n" : ""));
    else if (t == "open" && down) host.open(a["target"].toString());
    else if (t == "media" && down) host.media(a["key"].toString());
    else if (t == "timer" && down) {
        auto& tm = timers[timerKey];
        if (tm.endsAt) tm = {};
        else tm = {nowMs() + juce::int64(int(a["sec"])) * 1000, 0};
    } else if (t == "bright" && c && (down || turn)) {
        const int to = juce::jlimit(0, 100, int(c->bright) + int(a["step"]) * (turn ? turn : 1));
        c->bright = to;
        put(devices()[juce::Identifier(c->f.key)], "brightness", to);
        c->queue(3000, brightness(c->m, to));
        save();
    } else if (t == "switch2" && down) {
        int& st = toggles[timerKey];
        const var inner = a[st == 0 ? "a1" : "a2"];
        st = 1 - st;
        runAction(inner, true, true, 0, c, profileId, pageId, stack, timerKey + "~");
    } else if (t == "random" && down) {
        if (auto* steps = a["steps"].getArray(); steps && !steps->isEmpty()) {
            const var inner = (*steps)[juce::Random::getSystemRandom().nextInt(steps->size())]["a"];
            runAction(inner, true, true, 0, c, profileId, pageId, stack, timerKey + "~");
        }
    } else if (t == "macro" && down) runMacro(a["script"].toString(), bool(a["enter"]), int(a["delay"]));
    else if (t == "close" && down) { if (host.system) host.system("close", a["exe"].toString()); }
    else if (t == "sound") {
        const String mode = a["mode"].toString();
        const juce::File file(soundFile(a["file"].toString()));
        auto it = voices.find(timerKey);
        const bool playing = it != voices.end() && host.soundPlaying && host.soundPlaying(it->second);
        auto play = [&](bool loop) {
            if (host.playSound && file.existsAsFile()) voices[timerKey] = host.playSound(file, float(double(a["db"])), a["mix"].toString(), loop);
        };
        auto stop = [&] { if (it != voices.end() && host.stopSound) host.stopSound(it->second); };
        if (mode == "hold") { if (down) play(false); if (up) stop(); }
        else if (mode == "toggle" || mode == "loop") { if (down) { if (playing) stop(); else play(mode == "loop"); } }
        else if (down) play(false);
    } else if (t == "soundstop" && down) { if (host.stopAllSounds) host.stopAllSounds(); }
    else if (t == "http" && down) { if (host.http && a["url"].toString().isNotEmpty()) host.http(a["method"].toString(), a["url"].toString(), a["body"].toString(), a["type"].toString()); }
    else if (t == "counter" && down) {
        auto* cs = state("counters").getDynamicObject();
        cs->setProperty(timerKey, int(cs->getProperty(timerKey)) + int(a["step"]));
        stateDirty = true;
    } else if (t == "stopwatch" && down) {
        auto& w = watches[timerKey];
        if (w.startedAt) { w.total += nowMs() - w.startedAt; w.startedAt = 0; }
        else w.startedAt = nowMs();
    } else if (t == "power" && down) { if (host.system) host.system(a["what"].toString(), {}); }
    else if (t == "outdev" && down) { if (host.system && a["id"].toString().isNotEmpty()) host.system("outdev", a["id"].toString()); }
    else if (t == "layout" && down && c) {
        const var p = profileById(a["id"].toString());
        if (p.isObject() && p["model"].toString() == c->m.id && p["id"].toString() != c->profile) {
            const String id = p["id"].toString();
            put(devices()[juce::Identifier(c->f.key)], "profile", id);
            save();
            c->profile = id;
            pageId = pageById(p, "")["id"].toString();
            stack.clear();
            c->autoFrom = {};
            refresh(*c, true);
        }
    } else if (t == "light" && (down || turn)) {
        var r = cmd("lights.set");
        put(r, "id", a["id"]);
        const String d = a["do"].toString();
        const int step = int(a["step"]), kstep = int(a["kstep"]);
        if (turn) { // dials: brightness, or warmth for a "temp" dial
            if (d == "temp" || d == "warmer" || d == "cooler") put(r, "kStep", kstep * turn);
            else put(r, "briStep", step * turn);
        } else if (d == "on") put(r, "power", true);
        else if (d == "off") put(r, "power", false);
        else if (d == "up") put(r, "briStep", step);
        else if (d == "down") put(r, "briStep", -step);
        else if (d == "warmer") put(r, "kStep", -kstep);
        else if (d == "cooler") put(r, "kStep", kstep);
        else if (d == "set") { put(r, "power", true); put(r, "bri", a["bri"]); put(r, "kelvin", a["kelvin"]); }
        else put(r, "power", "toggle");
        host.run(r);
    } else if (t == "cam" && (down || turn)) {
        const String d = a["do"].toString(), id = a["id"].toString();
        const int step = int(a["step"]);
        auto stepCmd = [&](const String& key, int delta) {
            var r = cmd("cams.step");
            put(r, "id", id);
            put(r, "key", key);
            put(r, "delta", delta);
            host.run(r);
        };
        if (turn) stepCmd(d == "dial" ? a["key"].toString() : String("zoom"), turn * step);
        else if (d == "look" || d == "pos") {
            var r = cmd(d == "look" ? "cams.look.apply" : "cams.pos.go");
            put(r, "id", id);
            put(r, d.toRawUTF8(), a[d.toRawUTF8()]);
            host.run(r);
        } else if (d == "home") {
            var r = cmd("cams.home");
            put(r, "id", id);
            host.run(r);
        } else if (d == "zoomin" || d == "zoomout") stepCmd("zoom", d == "zoomin" ? step : -step);
        else if (d == "left" || d == "right") stepCmd("pan", d == "right" ? step : -step);
        else if (d == "up" || d == "down") stepCmd("tilt", d == "up" ? step : -step);
        else if (d == "track" || d == "aimode" || d == "style" || d == "framing" || d == "sleep") {
            var r = cmd("cams.obsbot");
            put(r, "id", id);
            put(r, "what", d);
            put(r, "value", d == "track" || d == "sleep" ? -1 : int(a["value"])); // keys for tracking and sleep toggle
            host.run(r);
        } else if (d == "af" || d == "ae") { // flip between automatic and the current manual value
            const String key = d == "af" ? "focus" : "exposure";
            var c;
            if (auto* cs = mixer["cams"].getArray())
                for (auto& x : *cs)
                    if (x["id"].toString() == id) c = x["ctrls"][juce::Identifier(key)];
            if (!c.isObject()) return;
            var r = cmd("cams.set");
            put(r, "id", id);
            put(r, "key", key);
            put(r, "value", c["v"]);
            put(r, "auto", !bool(c["auto"]));
            host.run(r);
        }
    } else if (t == "obs" && down) {
        var r = cmd("obs.do");
        put(r, "what", a["do"]);
        put(r, "scene", a["scene"]);
        put(r, "input", a["input"]);
        put(r, "source", a["source"]);
        put(r, "mode", a["mode"]);
        host.run(r);
    } else if (t == "sleep" && down && c) {
        c->asleep = true;
        c->queue(3000, brightness(c->m, 0));
    } else if (t == "multi" && down) {
        // Each step after its wait; runs on the message thread, and stops if Jimmy Mixer is closing.
        int at = 0;
        std::weak_ptr<std::atomic<bool>> weak = alive;
        if (auto* steps = a["steps"].getArray())
            for (auto& st : *steps) {
                at += int(st["wait"]);
                const var inner = st["a"];
                auto fire = [this, weak, inner, profileId] {
                    auto ok = weak.lock();
                    if (!ok || !*ok) return;
                    String page;
                    std::vector<String> none;
                    runAction(inner, true, true, 0, nullptr, profileId, page, none, {});
                };
                if (at == 0) fire();
                else juce::Timer::callAfterDelay(at, fire);
            }
    }
}

void DeckManager::handle(Conn* c, const String& profileId, String& pageId, std::vector<String>& stack, const Event& e) {
    if (c) {
        c->lastInput = nowMs();
        if (c->asleep) { // the first touch only wakes it
            if (e.kind == Event::KeyDown || e.kind == Event::DialDown || e.kind == Event::Tap) {
                c->asleep = false;
                c->queue(3000, brightness(c->m, c->bright));
            }
            return;
        }
    }
    const var profile = profileById(profileId);
    const var page = pageById(profile, pageId);
    if (page["id"].toString() != pageId) pageId = page["id"].toString();
    const String before = pageId;
    const Model* m = c ? &c->m : findModel(profile["model"].toString());
    if (!m) return;
    auto pressDial = [&](int d, bool down, bool up) {
        const var dial = page["dials"][juce::Identifier(String(d))];
        var p = dial["p"];
        if (!p.isObject() && dial["a"]["t"].toString() == "vol") { // default press: mute what the dial controls
            p = obj();
            put(p, "t", "mute");
            put(p, "ch", dial["a"]["ch"]);
            put(p, "mix", dial["a"]["mix"]);
        }
        runAction(p, down, up, 0, c, profileId, pageId, stack, profileId + "/" + page["id"].toString() + "/d" + String(d));
    };
    switch (e.kind) {
        case Event::KeyDown:
        case Event::KeyUp: {
            if (page["parent"].toString().isNotEmpty() && e.index == 0) {
                if (e.kind == Event::KeyDown) navigate(profileId, pageId, stack, "back");
                break;
            }
            const var key = page["keys"][juce::Identifier(String(e.index))];
            const String tk = profileId + "/" + page["id"].toString() + "/" + String(e.index);
            const String t = key["a"]["t"].toString();
            // Keys with a long press: a short press runs on release, holding 0.5 s runs the long one (in tick).
            if (key["h"].isObject() || t == "counter" || t == "stopwatch") {
                const String pk = (c ? c->f.key : String("ui")) + "|" + tk;
                if (e.kind == Event::KeyDown) presses[pk] = {nowMs(), false};
                else if (auto it = presses.find(pk); it != presses.end()) {
                    const bool fired = it->second.fired;
                    presses.erase(it);
                    if (!fired) runAction(key["a"], true, true, 0, c, profileId, pageId, stack, tk);
                }
                break;
            }
            runAction(key["a"], e.kind == Event::KeyDown, e.kind == Event::KeyUp, 0, c, profileId, pageId, stack, tk);
            break;
        }
        case Event::DialTurn: {
            const var dial = page["dials"][juce::Identifier(String(e.index))];
            runAction(dial["a"], false, false, e.delta, c, profileId, pageId, stack, {});
            break;
        }
        case Event::DialDown: pressDial(e.index, true, false); break;
        case Event::DialUp: pressDial(e.index, false, true); break;
        case Event::Tap:
            if (m->dials > 0 && m->screenW > 0) {
                const int d = juce::jlimit(0, m->dials - 1, e.x * m->dials / m->screenW);
                pressDial(d, true, false);
                pressDial(d, false, true);
            }
            break;
        case Event::Swipe: navigate(profileId, pageId, stack, e.x2 < e.x ? "next" : "prev"); break;
    }
    if (pageId != before && c) refresh(*c, false);
}

// ---------------------------------------------------------------------------------------------- UI
/** Tells the Deck page about changes, but only when something it shows actually changed (scans run every 2 s). */
void DeckManager::emitView() {
    if (!host.emit) return;
    const var v = view();
    const String json = juce::JSON::toString(v, true);
    if (json == lastView) return;
    lastView = json;
    host.emit("deck.view", v);
}

var DeckManager::view() {
    var v = obj();
    put(v, "enabled", bool(cfg["enabled"]));
    put(v, "elgatoRunning", elgatoRunning);
    juce::Array<var> devs;
    std::set<String> listed;
    auto addDev = [&](const String& key, bool present) {
        if (listed.count(key)) return;
        listed.insert(key);
        const var d = devices()[juce::Identifier(key)];
        const Model* m = findModel(d["model"].toString());
        if (!m) return;
        var o = obj();
        put(o, "key", key);
        put(o, "model", String(m->id));
        put(o, "name", String(m->name));
        put(o, "present", present);
        put(o, "connected", std::any_of(conns.begin(), conns.end(), [&](auto& c) { return c->f.key == key; }));
        for (auto& c : conns)
            if (c->f.key == key) put(o, "page", c->page); // what the deck is showing right now
        put(o, "on", bool(d["on"]));
        if (openFailed.count(key)) put(o, "error", "Couldn't open it. Another app may be using it.");
        put(o, "profile", d["profile"]);
        put(o, "brightness", brightnessOf(key));
        put(o, "sleep", int(d["sleep"]));
        devs.add(o);
    };
    for (auto& f : seen) addDev(f.key, true);
    if (auto* d = devices().getDynamicObject())
        for (auto& p : d->getProperties()) addDev(p.name.toString(), false);
    put(v, "devices", devs);
    put(v, "profiles", cfg["profiles"]);
    juce::Array<var> ms;
    for (auto& m : models()) {
        var o = obj();
        put(o, "id", String(m.id));
        put(o, "name", String(m.name));
        put(o, "cols", m.cols);
        put(o, "rows", m.rows);
        put(o, "keys", m.keyCount());
        put(o, "screenKeys", m.screenKeys());
        put(o, "buttons", m.buttons);
        put(o, "dials", m.dials);
        put(o, "strip", m.screen == Screen::PlusStrip);
        put(o, "wide", m.wideKey);
        put(o, "aspect", m.keyW > 0 ? double(m.keyH) / double(m.keyW) : 1.0);
        ms.add(o);
    }
    put(v, "models", ms);
    return v;
}

var DeckManager::command(const String& cmd, const var& r) {
    auto findPage = [&](const var& profile, const String& id) -> var {
        if (auto* a = profile["pages"].getArray())
            for (auto& p : *a)
                if (p["id"].toString() == id) return p;
        return {};
    };
    auto changed = [&](bool redraw) {
        save();
        if (redraw) {
            for (auto& c : conns) refresh(*c, false);
            refreshWatch(false);
        }
        emitView();
    };

    if (cmd == "deck.view") return okv(view());
    if (cmd == "deck.enable") {
        put(cfg, "enabled", bool(r["on"]));
        enabledFlag = bool(r["on"]);
        save();
        if (!bool(r["on"]))
            while (!conns.empty()) disconnect(conns.back()->f.key, true);
        emitView();
        return okv();
    }
    if (cmd == "deck.device") {
        const String key = r["key"].toString();
        if (!devices().hasProperty(key)) return failv("Unknown deck");
        var d = devices()[juce::Identifier(key)];
        if (r.hasProperty("brightness")) {
            const int b = juce::jlimit(0, 100, int(r["brightness"]));
            put(d, "brightness", b);
            for (auto& c : conns)
                if (c->f.key == key) {
                    c->bright = b;
                    c->queue(3000, brightness(c->m, b));
                }
        }
        if (r.hasProperty("profile")) {
            const var p = profileById(r["profile"].toString());
            if (p.isVoid() || p["model"].toString() != d["model"].toString()) return failv("That layout is for a different deck");
            put(d, "profile", p["id"]);
            for (auto& c : conns)
                if (c->f.key == key) {
                    c->profile = p["id"].toString();
                    c->page = pageById(p, "")["id"].toString();
                    c->stack.clear();
                    refresh(*c, true);
                }
        }
        if (r.hasProperty("sleep")) put(d, "sleep", juce::jlimit(0, 240, int(r["sleep"])));
        if (r.hasProperty("on")) {
            put(d, "on", bool(r["on"]));
            save();
            applyScan(seen); // connects or lets go right away
            return okv();
        }
        changed(false);
        return okv();
    }
    if (cmd == "deck.forget") { // remove a deck that isn't plugged in from the list
        const String key = r["key"].toString();
        if (std::any_of(seen.begin(), seen.end(), [&](auto& f) { return f.key == key; })) return failv("Unplug it first");
        if (auto* d = devices().getDynamicObject()) d->removeProperty(key);
        changed(false);
        return okv();
    }
    if (cmd == "deck.pick") { // the Open action's "Browse": a native file dialog, the path comes back as an event
        if (!host.pickFile) return failv("Not available");
        std::weak_ptr<std::atomic<bool>> weak = alive;
        host.pickFile("*", [this, weak](juce::String path) {
            auto ok = weak.lock();
            if (!ok || !*ok || !host.emit) return;
            var o = obj();
            put(o, "path", path);
            host.emit("deck.picked", o);
        });
        return okv();
    }
    if (cmd == "deck.sound") { // the Sound action's "Pick": a native file dialog; the file is copied in, the key gets the copy
        if (!host.pickFile) return failv("Not available");
        std::weak_ptr<std::atomic<bool>> weak = alive;
        host.pickFile("*.wav;*.mp3;*.ogg;*.flac;*.aif;*.aiff", [this, weak](juce::String path) {
            auto ok = weak.lock();
            if (!ok || !*ok || !host.emit) return;
            String err;
            const String id = storeSound(path, err);
            var o = obj();
            put(o, "file", id);
            put(o, "name", juce::File(path).getFileNameWithoutExtension().substring(0, 60));
            put(o, "error", err);
            host.emit("deck.sound", o);
        });
        return okv();
    }
    if (cmd == "deck.import.list") { // Stream Deck profiles in the Stream Deck app's folder
        var o = obj();
        put(o, "profiles", installedProfiles());
        return okv(o);
    }
    if (cmd == "deck.import") {
        const String from = r["from"].toString(), model = findModel(r["model"].toString()) ? r["model"].toString() : String();
        if (from == "installed") {
            const String id = r["id"].toString();
            const String sub = id.upToFirstOccurrenceOf("/", false, false), name = id.fromFirstOccurrenceOf("/", false, false);
            if ((sub != "ProfilesV3" && sub != "ProfilesV2") || !name.endsWith(".sdProfile") || !name.dropLastCharacters(10).containsOnly("ABCDEFabcdef0123456789-"))
                return failv("Unknown profile");
            const juce::File folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Elgato").getChildFile("StreamDeck").getChildFile(sub).getChildFile(name);
            Files files;
            String err;
            if (!readProfileFolder(folder, files, err)) return failv(err);
            return finishImport(files, model);
        }
        // A .streamDeckProfile file: picked in a native dialog, read on the message thread when it comes back.
        if (!host.pickFile) return failv("Not available");
        std::weak_ptr<std::atomic<bool>> weak = alive;
        host.pickFile("*.streamDeckProfile;*.zip", [this, weak, model](juce::String path) {
            auto ok = weak.lock();
            if (!ok || !*ok) return;
            Files files;
            String err;
            const var res = readProfileZip(juce::File(path), files, err) ? finishImport(files, model) : failv(err);
            if (host.emit) host.emit("deck.imported", res);
        });
        return okv();
    }
    if (cmd == "deck.identify") {
        identifyUntil[r["key"].toString()] = nowMs() + 3000;
        for (auto& c : conns)
            if (c->f.key == r["key"].toString()) refresh(*c, false);
        return okv();
    }

    // ---- profiles and pages
    if (cmd == "deck.profile.add") {
        const Model* m = findModel(r["model"].toString());
        if (!m) return failv("Unknown deck model");
        var p = obj();
        const String id = newId("pr");
        put(p, "id", id);
        put(p, "name", str(r["name"], 40).isNotEmpty() ? str(r["name"], 40) : String(m->name));
        put(p, "model", String(m->id));
        juce::Array<var> pages;
        pages.add(defaultPage(*m, "Main"));
        put(p, "pages", pages);
        cfg["profiles"].getArray()->add(p);
        changed(false);
        var o = obj();
        put(o, "id", id);
        return okv(o);
    }
    const var profile = profileById(r["profile"].toString());
    if (cmd == "deck.profile.rename") {
        if (profile.isVoid()) return failv("Unknown layout");
        const String n = str(r["name"], 40);
        if (n.isEmpty()) return failv("Name it");
        put(profile, "name", n);
        changed(false);
        return okv();
    }
    if (cmd == "deck.profile.remove") {
        if (profile.isVoid()) return failv("Unknown layout");
        auto* a = cfg["profiles"].getArray();
        for (int i = 0; i < a->size(); ++i)
            if (a->getReference(i)["id"] == profile["id"]) a->remove(i--);
        if (auto* d = devices().getDynamicObject())
            for (auto& p : d->getProperties())
                if (p.value["profile"] == profile["id"]) put(p.value, "profile", "");
        for (auto& c : conns)
            if (c->profile == profile["id"].toString()) {
                c->profile = ensureProfileFor(c->m);
                put(devices()[juce::Identifier(c->f.key)], "profile", c->profile);
                c->page = pageById(profileById(c->profile), "")["id"].toString();
                c->stack.clear();
                refresh(*c, true);
            }
        changed(false);
        return okv();
    }
    if (profile.isVoid()) return failv("Unknown layout");
    const Model* model = findModel(profile["model"].toString());
    if (!model) return failv("Unknown deck model");
    auto* pages = profile["pages"].getArray();

    if (cmd == "deck.page.add") {
        const String parent = r["parent"].toString();
        if (parent.isNotEmpty() && findPage(profile, parent).isVoid()) return failv("Unknown page");
        if (pages->size() >= 100) return failv("That's a lot of pages. Remove some first.");
        var p = obj();
        const String id = newId("pg");
        put(p, "id", id);
        put(p, "name", str(r["name"], 40).isNotEmpty() ? str(r["name"], 40) : String(parent.isNotEmpty() ? "Folder" : "Page ") + (parent.isNotEmpty() ? "" : String(pages->size() + 1)));
        put(p, "parent", parent);
        put(p, "keys", obj());
        put(p, "dials", obj());
        pages->add(p);
        changed(false);
        var o = obj();
        put(o, "id", id);
        return okv(o);
    }
    const String pageId = r["page"].toString();
    const var page = findPage(profile, pageId);
    if (page.isVoid()) return failv("Unknown page");
    if (cmd == "deck.page.rename") {
        const String n = str(r["name"], 40);
        if (n.isEmpty()) return failv("Name it");
        put(page, "name", n);
        changed(true);
        return okv();
    }
    if (cmd == "deck.page.remove") {
        int roots = 0;
        for (auto& p : *pages) roots += p["parent"].toString().isEmpty() ? 1 : 0;
        if (page["parent"].toString().isEmpty() && roots <= 1) return failv("A layout needs at least one page");
        // The page, every folder inside it, and keys that open them.
        std::set<String> gone{pageId};
        for (bool more = true; more;) {
            more = false;
            for (auto& p : *pages)
                if (gone.count(p["parent"].toString()) && !gone.count(p["id"].toString())) {
                    gone.insert(p["id"].toString());
                    more = true;
                }
        }
        for (int i = 0; i < pages->size(); ++i)
            if (gone.count(pages->getReference(i)["id"].toString())) pages->remove(i--);
        for (auto& p : *pages)
            if (auto* k = p["keys"].getDynamicObject()) {
                juce::Array<juce::Identifier> drop;
                for (auto& kv : k->getProperties())
                    if (kv.value["a"]["t"].toString() == "folder" && gone.count(kv.value["a"]["page"].toString())) drop.add(kv.name);
                for (auto& n : drop) k->removeProperty(n);
            }
        for (auto& c : conns)
            if (c->profile == profile["id"].toString() && gone.count(c->page)) {
                c->page = pageById(profile, "")["id"].toString();
                c->stack.clear();
            }
        changed(true);
        return okv();
    }
    if (cmd == "deck.page.app") { // show this page while an app is in front ("" = never)
        const String exe = r["app"].toString().trim().toLowerCase();
        if (exe.isNotEmpty() && !(win::isProgramName(exe) && exe.endsWith(".exe"))) return failv("Type the app's .exe name, like obs64.exe");
        put(page, "app", exe);
        lastFg = {}; // check again now
        changed(false);
        return okv();
    }
    if (cmd == "deck.page.move") { // reorder top-level pages
        const int to = juce::jlimit(0, pages->size() - 1, int(r["index"]));
        for (int i = 0; i < pages->size(); ++i)
            if (pages->getReference(i)["id"].toString() == pageId) {
                const var p = pages->getReference(i);
                pages->remove(i);
                pages->insert(to, p);
                break;
            }
        changed(false);
        return okv();
    }

    // ---- keys
    const bool dial = r["kind"].toString() == "dial";
    const int count = dial ? model->dials : model->keyCount();
    const char* field = dial ? "dials" : "keys";
    if (cmd == "deck.set") {
        const int i = int(r["index"]);
        if (i < 0 || i >= count) return failv("No such key");
        if (!dial && page["parent"].toString().isNotEmpty() && i == 0) return failv("That's the folder's back key");
        if (!page[field].isObject()) put(page, field, obj());
        var cleaned = cleanKey(r["value"], dial);
        // "New folder": a folder key with no page gets one.
        if (!dial && cleaned["a"]["t"].toString() == "folder" && findPage(profile, cleaned["a"]["page"].toString()).isVoid()) {
            var p = obj();
            const String id = newId("pg");
            put(p, "id", id);
            put(p, "name", cleaned["title"].toString().isNotEmpty() ? cleaned["title"].toString() : String("Folder"));
            put(p, "parent", pageId);
            put(p, "keys", obj());
            put(p, "dials", obj());
            pages->add(p);
            put(cleaned["a"], "page", id);
        }
        if (cleaned.isVoid()) page[field].getDynamicObject()->removeProperty(String(i));
        else put(page[field], String(i), cleaned);
        changed(true);
        return okv();
    }
    if (cmd == "deck.swap") {
        const int a = int(r["a"]), b = int(r["b"]);
        if (a < 0 || b < 0 || a >= count || b >= count) return failv("No such key");
        if (!dial && page["parent"].toString().isNotEmpty() && (a == 0 || b == 0)) return failv("That's the folder's back key");
        if (!page[field].isObject()) put(page, field, obj());
        auto* d = page[field].getDynamicObject();
        const var ka = d->getProperty(String(a)), kb = d->getProperty(String(b));
        d->removeProperty(String(a));
        d->removeProperty(String(b));
        if (!kb.isVoid()) d->setProperty(String(a), kb);
        if (!ka.isVoid()) d->setProperty(String(b), ka);
        changed(true);
        return okv();
    }
    if (cmd == "deck.watch") { // the Deck page shows this page: stream its key pictures
        watchProfile = profile["id"].toString();
        watchPage = pageId;
        watchSigs.clear();
        mixer = host.state ? host.state() : var();
        refreshWatch(true);
        return okv();
    }
    if (cmd == "deck.press") { // the on-screen deck: works the same as the hardware
        String pg = pageId;
        std::vector<String> stack = watchStack;
        Event e{Event::KeyDown, int(r["index"])};
        if (dial) {
            if (r.hasProperty("turn")) e = {Event::DialTurn, int(r["index"]), juce::jlimit(-10, 10, int(r["turn"]))};
            else e.kind = bool(r["down"]) ? Event::DialDown : Event::DialUp;
        } else e.kind = bool(r["down"]) ? Event::KeyDown : Event::KeyUp;
        if (e.index < 0 || e.index >= count) return failv("No such key");
        handle(nullptr, profile["id"].toString(), pg, stack, e);
        watchStack = stack;
        mixer = host.state ? host.state() : var();
        refreshWatch(false);
        var o = obj();
        put(o, "page", pg);
        return okv(o);
    }
    if (cmd == "deck.image") {
        String err;
        const String id = storeImage(r["data"].toString(), err);
        if (id.isEmpty()) return failv(err);
        var o = obj();
        put(o, "id", id);
        return okv(o);
    }
    return failv("Unknown command: " + cmd);
}

} // namespace jm::deck
