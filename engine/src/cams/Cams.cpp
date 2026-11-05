#include "Cams.h"

#include <set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX // keep windows.h from defining min/max macros
#endif
#include <windows.h>
#include <dshow.h>
#endif

namespace jm::cams {

namespace {
using juce::String;
using juce::var;

juce::int64 nowMs() { return juce::Time::currentTimeMillis(); }
var obj() { return var(new juce::DynamicObject()); }
void put(var& o, const char* k, const var& v) {
    if (auto* d = o.getDynamicObject()) d->setProperty(k, v);
}
String cleanName(const String& s) {
    String o;
    for (auto c : s.trim().substring(0, 40))
        if (c >= 32 && c != '<' && c != '>' && c != '"') o << String::charToString(c);
    return o;
}
bool okCamId(const String& s) {
    if (s.isEmpty() || s.length() > 512) return false;
    for (auto c : s)
        if (c < 32 || c == 127) return false;
    return true;
}
bool isPtz(const String& k) { return k == "pan" || k == "tilt" || k == "roll" || k == "zoom"; }
} // namespace

const juce::StringArray& controlKeys() {
    static const juce::StringArray k{"brightness", "contrast", "saturation", "sharpness", "gamma", "hue", "whitebalance", "exposure", "gain",
                                     "backlight", "focus", "iris", "zoom", "pan", "tilt", "roll"};
    return k;
}

// ---------------------------------------------------------------------------------------------- DirectShow
#ifdef _WIN32
namespace {
template <typename T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    Com(Com&& o) noexcept : p(o.p) { o.p = nullptr; }
    Com& operator=(Com&& o) noexcept { if (this != &o) { reset(); p = o.p; o.p = nullptr; } return *this; }
    ~Com() { reset(); }
    void reset() { if (p) p->Release(); p = nullptr; }
    T** out() { reset(); return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// key -> (true: IAMCameraControl, false: IAMVideoProcAmp), property number
const std::map<String, std::pair<bool, long>>& propMap() {
    static const std::map<String, std::pair<bool, long>> m{
        {"brightness", {false, VideoProcAmp_Brightness}}, {"contrast", {false, VideoProcAmp_Contrast}}, {"hue", {false, VideoProcAmp_Hue}},
        {"saturation", {false, VideoProcAmp_Saturation}}, {"sharpness", {false, VideoProcAmp_Sharpness}}, {"gamma", {false, VideoProcAmp_Gamma}},
        {"whitebalance", {false, VideoProcAmp_WhiteBalance}}, {"backlight", {false, VideoProcAmp_BacklightCompensation}}, {"gain", {false, VideoProcAmp_Gain}},
        {"pan", {true, CameraControl_Pan}}, {"tilt", {true, CameraControl_Tilt}}, {"roll", {true, CameraControl_Roll}}, {"zoom", {true, CameraControl_Zoom}},
        {"exposure", {true, CameraControl_Exposure}}, {"iris", {true, CameraControl_Iris}}, {"focus", {true, CameraControl_Focus}}};
    return m;
}

String readProp(IPropertyBag* bag, const wchar_t* name) {
    VARIANT v;
    VariantInit(&v);
    String s;
    if (SUCCEEDED(bag->Read(name, &v, nullptr)) && v.vt == VT_BSTR && v.bstrVal) s = String(v.bstrVal);
    VariantClear(&v);
    return s;
}

class DShow final : public Backend {
public:
    void threadStart() override { com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    void threadEnd() override {
        filters.clear();
        if (com) CoUninitialize();
    }

    std::vector<CamInfo> list() override {
        std::vector<CamInfo> out;
        std::map<String, Com<IBaseFilter>> keep;
        Com<ICreateDevEnum> de;
        if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum, reinterpret_cast<void**>(de.out())))) return out;
        Com<IEnumMoniker> em;
        if (de->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, em.out(), 0) != S_OK) { filters.clear(); return out; } // S_FALSE: no cameras
        Com<IMoniker> mk;
        while (em->Next(1, mk.out(), nullptr) == S_OK && out.size() < 16) {
            Com<IPropertyBag> bag;
            if (FAILED(mk->BindToStorage(nullptr, nullptr, IID_IPropertyBag, reinterpret_cast<void**>(bag.out())))) continue;
            CamInfo c;
            c.name = cleanName(readProp(bag.p, L"FriendlyName"));
            c.id = readProp(bag.p, L"DevicePath");
            if (c.id.isEmpty()) c.id = "name:" + c.name; // virtual cameras (OBS's) have no device path
            if (!okCamId(c.id)) continue;
            auto it = filters.find(c.id);
            if (it != filters.end()) keep[c.id] = std::move(it->second);
            else {
                Com<IBaseFilter> f;
                if (SUCCEEDED(mk->BindToObject(nullptr, nullptr, IID_IBaseFilter, reinterpret_cast<void**>(f.out())))) keep[c.id] = std::move(f);
            }
            out.push_back(c);
        }
        filters = std::move(keep); // unplugged cameras are let go
        return out;
    }

    std::vector<Ctrl> read(const String& id) override {
        std::vector<Ctrl> out;
        auto it = filters.find(id);
        if (it == filters.end() || !it->second) return out;
        Com<IAMVideoProcAmp> amp;
        Com<IAMCameraControl> cam;
        it->second->QueryInterface(IID_IAMVideoProcAmp, reinterpret_cast<void**>(amp.out()));
        it->second->QueryInterface(IID_IAMCameraControl, reinterpret_cast<void**>(cam.out()));
        for (auto& key : controlKeys()) {
            const auto& [isCam, prop] = propMap().at(key);
            long mn = 0, mx = 0, st = 0, df = 0, caps = 0, val = 0, flags = 0;
            bool ok = false;
            if (isCam && cam) ok = SUCCEEDED(cam->GetRange(prop, &mn, &mx, &st, &df, &caps)) && SUCCEEDED(cam->Get(prop, &val, &flags));
            if (!isCam && amp) ok = SUCCEEDED(amp->GetRange(prop, &mn, &mx, &st, &df, &caps)) && SUCCEEDED(amp->Get(prop, &val, &flags));
            if (!ok || mx <= mn) continue;
            Ctrl c;
            c.key = key;
            c.min = int(mn);
            c.max = int(mx);
            c.step = std::max(1, int(st));
            c.def = int(df);
            c.value = int(val);
            c.canAuto = (caps & 0x1) != 0;  // *_Flags_Auto
            c.isAuto = (flags & 0x1) != 0;
            out.push_back(c);
        }
        return out;
    }

    bool write(const String& id, const String& key, int value, bool autoMode) override {
        auto it = filters.find(id);
        auto p = propMap().find(key);
        if (it == filters.end() || !it->second || p == propMap().end()) return false;
        const long flags = autoMode ? 0x1 : 0x2; // *_Flags_Auto / *_Flags_Manual
        if (p->second.first) {
            Com<IAMCameraControl> cam;
            return SUCCEEDED(it->second->QueryInterface(IID_IAMCameraControl, reinterpret_cast<void**>(cam.out()))) && SUCCEEDED(cam->Set(p->second.second, value, flags));
        }
        Com<IAMVideoProcAmp> amp;
        return SUCCEEDED(it->second->QueryInterface(IID_IAMVideoProcAmp, reinterpret_cast<void**>(amp.out()))) && SUCCEEDED(amp->Set(p->second.second, value, flags));
    }

private:
    bool com = false;
    std::map<String, Com<IBaseFilter>> filters; // opened once per camera (not streaming), released when it's unplugged
};
} // namespace
std::unique_ptr<Backend> makeSystemBackend() { return std::make_unique<DShow>(); }
#else
namespace {
struct NoCams final : Backend {
    std::vector<CamInfo> list() override { return {}; }
    std::vector<Ctrl> read(const String&) override { return {}; }
    bool write(const String&, const String&, int, bool) override { return false; }
};
} // namespace
std::unique_ptr<Backend> makeSystemBackend() { return std::make_unique<NoCams>(); }
#endif

// ---------------------------------------------------------------------------------------------- manager
CamManager::CamManager(const juce::File& d, std::function<void(const String&, const var&)> e, std::unique_ptr<Backend> b, bool startWorker)
    : dir(d), emit(std::move(e)), backend(b ? std::move(b) : makeSystemBackend()) {
    obsbot = std::make_unique<ObsbotLink>(dir, [this] { viewDirty = true; }, startWorker);
    load();
    if (startWorker)
        th = std::thread([this] {
            backend->threadStart();
            worker();
            backend->threadEnd();
        });
}

CamManager::~CamManager() {
    obsbot.reset();
    {
        std::lock_guard<std::mutex> l(m);
        quit = true;
    }
    cv.notify_all();
    if (th.joinable()) th.join();
}

String CamManager::newId(const char* prefix) { return String(prefix) + String::toHexString(juce::Random::getSystemRandom().nextInt64()).substring(0, 10) + String(++idCounter); }

void CamManager::load() {
    const var cfg = juce::JSON::parse(dir.getChildFile("cams.json"));
    enabled = bool(cfg["enabled"]);
    if (auto* a = cfg["cams"].getArray())
        for (auto& v : *a) {
            Cam c;
            c.id = v["id"].toString();
            if (!okCamId(c.id) || cams.size() >= 16) continue;
            c.name = cleanName(v["name"].toString());
            c.ticked = bool(v["ticked"]);
            c.keep = v["keep"].toString().substring(0, 40);
            if (auto* ls = v["looks"].getArray())
                for (auto& lv : *ls) {
                    if (c.looks.size() >= 20) break;
                    Look l{lv["id"].toString().substring(0, 40), cleanName(lv["name"].toString()), {}};
                    if (auto* vals = lv["values"].getDynamicObject())
                        for (auto& p : vals->getProperties())
                            if (controlKeys().contains(p.name.toString()) && !isPtz(p.name.toString()))
                                l.values[p.name.toString()] = {int(p.value["v"]), bool(p.value["auto"])};
                    if (l.id.isNotEmpty()) c.looks.push_back(l);
                }
            if (auto* ps = v["positions"].getArray())
                for (auto& pv : *ps) {
                    if (c.positions.size() >= 20) break;
                    Pos p{pv["id"].toString().substring(0, 40), cleanName(pv["name"].toString()), int(pv["pan"]), int(pv["tilt"]), int(pv["zoom"])};
                    if (p.id.isNotEmpty()) c.positions.push_back(p);
                }
            cams[c.id] = std::move(c);
        }
}

void CamManager::save() {
    var cfg = obj();
    put(cfg, "enabled", enabled);
    juce::Array<var> a;
    for (auto& [id, c] : cams) {
        if (!c.ticked && c.looks.empty() && c.positions.empty()) continue; // nothing worth remembering
        var o = obj();
        put(o, "id", c.id);
        put(o, "name", c.name);
        put(o, "ticked", c.ticked);
        put(o, "keep", c.keep);
        juce::Array<var> ls;
        for (auto& l : c.looks) {
            var lo = obj();
            put(lo, "id", l.id);
            put(lo, "name", l.name);
            var vals = obj();
            for (auto& [k, v] : l.values) {
                var one = obj();
                put(one, "v", v.first);
                put(one, "auto", v.second);
                put(vals, k.toRawUTF8(), one);
            }
            put(lo, "values", vals);
            ls.add(lo);
        }
        put(o, "looks", ls);
        juce::Array<var> ps;
        for (auto& p : c.positions) {
            var po = obj();
            put(po, "id", p.id);
            put(po, "name", p.name);
            put(po, "pan", p.pan);
            put(po, "tilt", p.tilt);
            put(po, "zoom", p.zoom);
            ps.add(po);
        }
        put(o, "positions", ps);
        a.add(o);
    }
    put(cfg, "cams", a);
    dir.createDirectory();
    dir.getChildFile("cams.json").replaceWithText(juce::JSON::toString(cfg, false), false, false, "\n");
}

CamManager::Cam* CamManager::find(const String& id) {
    auto it = cams.find(id);
    return it == cams.end() ? nullptr : &it->second;
}

const Ctrl* CamManager::ctrl(const Cam& c, const String& key) const {
    for (auto& x : c.ctrls)
        if (x.key == key) return &x;
    return nullptr;
}

void CamManager::queueLook(Cam& c, const Look& l) {
    for (auto& [k, v] : l.values) {
        const Ctrl* x = ctrl(c, k);
        if (!x) continue;
        const bool a = v.second && x->canAuto;
        c.pending[k] = {juce::jlimit(x->min, x->max, v.first), a};
    }
}

var CamManager::viewLocked() const {
    var o = obj();
    put(o, "ok", true);
    put(o, "enabled", enabled);
    juce::Array<var> a;
    for (auto& [id, c] : cams) {
        var v = obj();
        put(v, "id", c.id);
        put(v, "name", c.name);
        put(v, "present", c.present);
        put(v, "ticked", c.ticked);
        put(v, "keep", c.keep);
        juce::Array<var> ls, ps, cs;
        for (auto& l : c.looks) { var lo = obj(); put(lo, "id", l.id); put(lo, "name", l.name); ls.add(lo); }
        for (auto& p : c.positions) { var po = obj(); put(po, "id", p.id); put(po, "name", p.name); ps.add(po); }
        for (auto& x : c.ctrls) {
            var co = obj();
            put(co, "key", x.key);
            put(co, "min", x.min);
            put(co, "max", x.max);
            put(co, "step", x.step);
            put(co, "def", x.def);
            put(co, "value", x.value);
            put(co, "canAuto", x.canAuto);
            put(co, "isAuto", x.isAuto);
            cs.add(co);
        }
        put(v, "looks", ls);
        put(v, "positions", ps);
        put(v, "ctrls", cs);
        a.add(v);
    }
    put(o, "cams", a);
    if (obsbot) put(o, "obsbot", obsbot->view());
    return o;
}

var CamManager::view() const {
    std::lock_guard<std::mutex> l(m);
    return viewLocked();
}

var CamManager::state() const {
    std::lock_guard<std::mutex> lk(m);
    juce::Array<var> a;
    if (enabled)
        for (auto& [id, c] : cams)
            if (c.ticked) {
                var v = obj();
                put(v, "id", c.id);
                put(v, "name", c.name);
                put(v, "present", c.present);
                var vals = obj();
                for (auto& x : c.ctrls) {
                    var one = obj();
                    put(one, "v", x.value);
                    put(one, "min", x.min);
                    put(one, "max", x.max);
                    put(one, "auto", x.isAuto);
                    put(vals, x.key.toRawUTF8(), one);
                }
                put(v, "ctrls", vals);
                juce::Array<var> ls, ps;
                for (auto& l : c.looks) { var lo = obj(); put(lo, "id", l.id); put(lo, "name", l.name); ls.add(lo); }
                for (auto& p : c.positions) { var po = obj(); put(po, "id", p.id); put(po, "name", p.name); ps.add(po); }
                put(v, "looks", ls);
                put(v, "positions", ps);
                if (obsbot && ObsbotLink::family(c.name).isNotEmpty()) { // what OBSBOT Center was last told (for key lights)
                    const var ob = obsbot->view();
                    put(v, "obsbot", ObsbotLink::family(c.name));
                    put(v, "tracking", int(ob["modes"][juce::Identifier(c.name + "#on")]));
                    put(v, "sleeping", bool(ob["sleeping"]));
                }
                a.add(v);
            }
    return a;
}

void CamManager::tick() {
    if (viewDirty.exchange(false) && emit) emit("cams.view", view());
}

// ---------------------------------------------------------------------------------------------- commands
var CamManager::command(const String& cmd, const var& r) {
    auto fail = [](const String& e) { var o = obj(); put(o, "ok", false); put(o, "error", e); return o; };
    auto okv = [](const var& extra = {}) {
        var o = extra.isObject() ? extra : obj();
        put(o, "ok", true);
        return o;
    };
    std::unique_lock<std::mutex> lk(m);
    auto changed = [&](bool persist) {
        if (persist) save();
        viewDirty = true;
        lk.unlock();
        cv.notify_all();
    };
    if (cmd == "cams.view") return viewLocked();
    if (cmd == "cams.obsbot.settings") { // window only (the engine keeps it off the deck list)
        lk.unlock();
        const var res = obsbot->settings(r);
        viewDirty = true;
        return res;
    }
    if (cmd == "cams.enable") {
        enabled = bool(r["on"]);
        listWanted = true;
        changed(true);
        return view();
    }
    if (!enabled) return fail("Camera control is off");
    Cam* c = find(r["id"].toString());
    if (!c) return fail("Unknown camera");
    if (cmd == "cams.cam") {
        if (r.hasProperty("on")) c->ticked = bool(r["on"]);
        if (c->ticked) c->readWanted = true;
        changed(true);
        return view();
    }
    if (cmd == "cams.read") {
        c->readWanted = true;
        changed(false);
        return okv();
    }
    if (!c->ticked) return fail("Tick this camera in Settings > Cameras first");
    if (cmd == "cams.set" || cmd == "cams.step") {
        const String key = r["key"].toString();
        const Ctrl* x = ctrl(*c, key);
        if (!x) return fail("This camera doesn't have that setting");
        int v = x->value;
        if (cmd == "cams.set") v = int(r["value"]);
        else v += juce::jlimit(-20, 20, int(r["delta"])) * std::max(x->step, (x->max - x->min) / 50);
        v = juce::jlimit(x->min, x->max, x->min + ((v - x->min) / std::max(1, x->step)) * std::max(1, x->step));
        const bool a = cmd == "cams.set" && bool(r["auto"]) && x->canAuto;
        c->pending[key] = {v, a};
        for (auto& y : c->ctrls)
            if (y.key == key) { y.value = v; y.isAuto = a; }
        changed(false);
        return okv();
    }
    if (cmd == "cams.obsbot") { // OBSBOT extras: AI tracking, tracking style, auto framing, sleep / wake
        const String name = c->name;
        lk.unlock();
        return obsbot->run(name, r["what"].toString(), r["value"].isVoid() ? -1 : int(r["value"]));
    }
    if (cmd == "cams.home") {
        for (auto& key : {"pan", "tilt", "roll", "zoom"})
            if (const Ctrl* x = ctrl(*c, key)) c->pending[key] = {String(key) == "zoom" ? x->min : juce::jlimit(x->min, x->max, x->def), false};
        changed(false);
        return okv();
    }
    if (cmd == "cams.reset") { // every setting back to the camera's own default, automatic where it can be
        for (auto& x : c->ctrls) c->pending[x.key] = {x.def, x.canAuto};
        c->readWanted = true;
        changed(false);
        return okv();
    }
    if (cmd == "cams.look.save") {
        const String name = cleanName(r["name"].toString());
        if (name.isEmpty()) return fail("Give the look a name");
        if (c->looks.size() >= 20) return fail("That's the most looks a camera can keep");
        Look l{newId("lk"), name, {}};
        for (auto& x : c->ctrls)
            if (!isPtz(x.key)) l.values[x.key] = {x.value, x.isAuto};
        if (l.values.empty()) return fail("This camera has no picture settings to save");
        c->looks.push_back(l);
        var extra = obj();
        put(extra, "look", l.id);
        changed(true);
        return okv(extra);
    }
    if (cmd == "cams.look.apply" || cmd == "cams.look.remove" || cmd == "cams.keep") {
        const String lid = r["look"].toString();
        auto it = std::find_if(c->looks.begin(), c->looks.end(), [&](const Look& l) { return l.id == lid; });
        if (cmd == "cams.keep" && lid.isEmpty()) { c->keep = {}; changed(true); return okv(); }
        if (it == c->looks.end()) return fail("Unknown look");
        if (cmd == "cams.look.apply") { queueLook(*c, *it); c->readWanted = true; changed(false); return okv(); }
        if (cmd == "cams.keep") { c->keep = lid; queueLook(*c, *it); changed(true); return okv(); }
        if (c->keep == lid) c->keep = {};
        c->looks.erase(it);
        changed(true);
        return okv();
    }
    if (cmd == "cams.pos.save") {
        const String name = cleanName(r["name"].toString());
        if (name.isEmpty()) return fail("Give the position a name");
        const Ctrl *pan = ctrl(*c, "pan"), *tilt = ctrl(*c, "tilt"), *zoom = ctrl(*c, "zoom");
        if (!pan && !tilt && !zoom) return fail("This camera can't pan, tilt or zoom");
        if (c->positions.size() >= 20) return fail("That's the most positions a camera can keep");
        Pos p{newId("ps"), name, pan ? pan->value : 0, tilt ? tilt->value : 0, zoom ? zoom->value : 0};
        c->positions.push_back(p);
        var extra = obj();
        put(extra, "pos", p.id);
        changed(true);
        return okv(extra);
    }
    if (cmd == "cams.pos.go" || cmd == "cams.pos.remove") {
        const String pid = r["pos"].toString();
        auto it = std::find_if(c->positions.begin(), c->positions.end(), [&](const Pos& p) { return p.id == pid; });
        if (it == c->positions.end()) return fail("Unknown position");
        if (cmd == "cams.pos.remove") { c->positions.erase(it); changed(true); return okv(); }
        for (auto& [key, val] : std::initializer_list<std::pair<const char*, int>>{{"pan", it->pan}, {"tilt", it->tilt}, {"zoom", it->zoom}})
            if (const Ctrl* x = ctrl(*c, key)) {
                const int v = juce::jlimit(x->min, x->max, val);
                c->pending[key] = {v, false};
                for (auto& y : c->ctrls)
                    if (y.key == String(key)) { y.value = v; y.isAuto = false; }
            }
        changed(false);
        return okv();
    }
    return fail("Unknown command: " + cmd);
}

// ---------------------------------------------------------------------------------------------- the worker
void CamManager::workOnce() {
    bool doList = false;
    std::vector<std::tuple<String, String, int, bool>> writes;
    std::vector<String> reads;
    {
        std::lock_guard<std::mutex> lk(m);
        if (!enabled) return;
        doList = listWanted || nowMs() - lastList >= 3000;
        if (doList) { listWanted = false; lastList = nowMs(); }
        for (auto& [id, c] : cams) {
            if (!c.present || !c.ticked) continue;
            for (auto& [k, v] : c.pending) writes.emplace_back(id, k, v.first, v.second);
            c.pending.clear();
            if (c.readWanted) { reads.push_back(id); c.readWanted = false; }
        }
    }
    std::vector<CamInfo> found;
    if (doList) found = backend->list();
    for (auto& [id, k, v, a] : writes) backend->write(id, k, v, a);
    std::map<String, std::vector<Ctrl>> got;
    for (auto& id : reads) got[id] = backend->read(id);

    std::lock_guard<std::mutex> lk(m);
    const String before = juce::JSON::toString(viewLocked(), true);
    bool cfgChanged = false;
    if (doList) {
        std::set<String> wasHere;
        for (auto& [id, c] : cams) {
            if (c.present) wasHere.insert(id);
            c.present = std::any_of(found.begin(), found.end(), [&](const CamInfo& f) { return f.id == id; });
        }
        for (auto& f : found) {
            auto it = cams.find(f.id);
            if (it == cams.end()) {
                if (cams.size() >= 16) continue;
                Cam c;
                c.id = f.id;
                c.name = f.name;
                cams[f.id] = std::move(c);
                it = cams.find(f.id);
            }
            Cam& c = it->second;
            const bool arrived = !wasHere.count(f.id);
            c.present = true;
            if (c.name != f.name && f.name.isNotEmpty()) { c.name = f.name; cfgChanged = cfgChanged || c.ticked; }
            if (arrived && c.ticked) c.readWanted = true; // read its controls (and put its kept look back once we know them)
        }
        // Forget cameras that are gone and were never set up.
        for (auto it = cams.begin(); it != cams.end();)
            it = (!it->second.present && !it->second.ticked && it->second.looks.empty() && it->second.positions.empty()) ? cams.erase(it) : std::next(it);
    }
    for (auto& [id, ctrls] : got) {
        Cam* c = find(id);
        if (!c) continue;
        const bool first = c->ctrls.empty();
        c->ctrls = ctrls;
        // A camera that just appeared gets its kept look back (webcams forget their settings when unplugged).
        if (first && c->keep.isNotEmpty())
            for (auto& l : c->looks)
                if (l.id == c->keep) queueLook(*c, l);
        // Writes made since the read was asked for win over what the camera said.
        for (auto& [k, v] : c->pending)
            for (auto& x : c->ctrls)
                if (x.key == k) { x.value = v.first; x.isAuto = v.second; }
    }
    for (auto& [id, c] : cams)
        if (!c.present) c.ctrls.clear(); // so its kept look goes back on when it returns
    if (cfgChanged) save();
    if (juce::JSON::toString(viewLocked(), true) != before) viewDirty = true;
}

void CamManager::worker() {
    while (true) {
        {
            std::unique_lock<std::mutex> lk(m);
            cv.wait_for(lk, std::chrono::milliseconds(250), [this] {
                if (quit || listWanted) return true;
                for (auto& [id, c] : cams)
                    if (c.present && c.ticked && (!c.pending.empty() || c.readWanted)) return true;
                return false;
            });
            if (quit) return;
        }
        workOnce();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
}

} // namespace jm::cams
