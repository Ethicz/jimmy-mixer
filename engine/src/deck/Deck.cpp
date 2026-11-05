#include "Deck.h"
#include "DeckIcons.h"

#include "../win/Hid.h"
#include "../win/SysInput.h"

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

const juce::StringArray kKeyTypes{"mute", "vol", "setvol", "voice", "preset", "fx", "switch", "page", "folder", "back", "hotkey", "text", "open", "media", "multi", "timer", "bright"};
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
        put(o, "target", win::isWebAddress(target) || juce::File::isAbsolutePath(target) ? target : String());
    } else if (t == "media") put(o, "key", kMedia.contains(a["key"].toString()) ? a["key"].toString() : String("playpause"));
    else if (t == "timer") put(o, "sec", juce::jlimit(1, 24 * 3600, a["sec"].isVoid() ? 300 : int(a["sec"])));
    else if (t == "bright") put(o, "step", juce::jlimit(-100, 100, a["step"].isVoid() ? 10 : int(a["step"])));
    else if (t == "multi") {
        if (depth > 0) return {}; // no multi-actions inside multi-actions
        juce::Array<var> steps;
        if (auto* s = a["steps"].getArray())
            for (auto& st : *s) {
                if (steps.size() >= 30) break;
                const var inner = cleanAction(st["a"], depth + 1);
                const String it = inner["t"].toString();
                if (inner.isVoid() || it == "page" || it == "folder" || it == "back" || it == "timer") continue;
                var step = obj();
                put(step, "a", inner);
                put(step, "wait", juce::jlimit(0, 10000, int(st["wait"])));
                steps.add(step);
            }
        put(o, "steps", steps);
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
    const String title = str(k["title"], 40), icon = k["icon"].toString(), colour = k["color"].toString(), img = k["img"].toString();
    if (title.isNotEmpty()) put(o, "title", title);
    if (iconPaths().count(icon.toStdString())) put(o, "icon", icon);
    if (!parseColour(colour).isTransparent()) put(o, "color", colour);
    if (img.length() == 16 && img.containsOnly("0123456789abcdef")) put(o, "img", img);
    if (bool(k["hide"])) put(o, "hide", true);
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
    juce::Image img = juce::ImageFileFormat::loadFrom(raw.getData(), raw.getDataSize());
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

    // Live state, ten times a second.
    if (frame % 3 == 0) {
        mixer = host.state ? host.state() : var();
        for (auto& c : conns) refresh(*c, false);
        refreshWatch(false);
    }
}

// ---------------------------------------------------------------------------------------------- actions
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
            runAction(key["a"], e.kind == Event::KeyDown, e.kind == Event::KeyUp, 0, c, profileId, pageId, stack,
                      profileId + "/" + page["id"].toString() + "/" + String(e.index));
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
        put(o, "on", bool(d["on"]));
        if (openFailed.count(key)) put(o, "error", "Couldn't open it. Another app may be using it.");
        put(o, "profile", d["profile"]);
        put(o, "brightness", brightnessOf(key));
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
        host.pickFile([this, weak](juce::String path) {
            auto ok = weak.lock();
            if (!ok || !*ok || !host.emit) return;
            var o = obj();
            put(o, "path", path);
            host.emit("deck.picked", o);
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
