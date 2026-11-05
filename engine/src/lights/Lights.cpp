#include "Lights.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX // keep windows.h from defining min/max macros
#endif
#include <windows.h>
#include <windns.h>
#endif

namespace jm::lights {

namespace {
using juce::String;
using juce::var;

juce::int64 nowMs() { return juce::Time::currentTimeMillis(); }
var obj() { return var(new juce::DynamicObject()); }
void put(var& o, const char* k, const var& v) {
    if (auto* d = o.getDynamicObject()) d->setProperty(k, v);
}
bool okId(const String& s) { return s.isNotEmpty() && s.length() <= 48 && s.containsOnly("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_."); }
String cleanName(const String& s) {
    String o;
    for (auto c : s.trim().substring(0, 40))
        if (c >= 32 && c != '<' && c != '>' && c != '"') o << juce::String::charToString(c);
    return o;
}

/** The default way to talk to a light: plain HTTP on the home network, short timeout, small replies. */
Reply juceHttp(const String& method, const String& address, const String& body) {
    Reply r;
    juce::URL u(address);
    const bool hasBody = method != "GET";
    if (hasBody) u = u.withPOSTData(body);
    int status = 0;
    auto opts = juce::URL::InputStreamOptions(hasBody ? juce::URL::ParameterHandling::inPostData : juce::URL::ParameterHandling::inAddress)
                    .withConnectionTimeoutMs(1500)
                    .withHttpRequestCmd(method)
                    .withNumRedirectsToFollow(0)
                    .withStatusCode(&status)
                    .withExtraHeaders(hasBody ? "Content-Type: application/json" : "");
    auto in = u.createInputStream(opts);
    if (!in) return r;
    juce::MemoryBlock mb;
    in->readIntoMemoryBlock(mb, 64 * 1024);
    r.status = status;
    r.body = String::fromUTF8(static_cast<const char*>(mb.getData()), int(std::min<size_t>(mb.getSize(), 64 * 1024)));
    return r;
}

#ifdef _WIN32
// ---- mDNS discovery with Windows' own DNS-SD (Windows 10 1809+), loaded at run time so nothing breaks on older
// systems. The lights announce themselves as "_elg._tcp.local".
struct BrowseReq { ULONG Version; ULONG InterfaceIndex; PCWSTR QueryName; void* callback; PVOID context; };
struct ResolveReq { ULONG Version; ULONG InterfaceIndex; PWSTR QueryName; void* callback; PVOID context; };
struct Cancel { PVOID reserved; };
struct Instance {
    LPWSTR pszInstanceName;
    LPWSTR pszHostName;
    DWORD* ip4Address;
    void* ip6Address;
    WORD wPort, wPriority, wWeight;
    DWORD dwPropertyCount;
    PWSTR* keys;
    PWSTR* values;
    DWORD dwInterfaceIndex;
};
using BrowseFn = DWORD(WINAPI*)(BrowseReq*, Cancel*);
using BrowseCancelFn = DWORD(WINAPI*)(Cancel*);
using ResolveFn = DWORD(WINAPI*)(ResolveReq*, Cancel*);
using ResolveCancelFn = DWORD(WINAPI*)(Cancel*);
using FreeInstanceFn = VOID(WINAPI*)(Instance*);
using DnsFreeFn = VOID(WINAPI*)(PVOID, int);
constexpr DWORD kPending = 9506; // DNS_REQUEST_PENDING

// Shared with Windows' callbacks; freed only once Windows says it's done with it (or leaked on a timeout).
struct Ctx {
    std::mutex m;
    std::vector<std::wstring> names;
    Found found;
    bool ok = false;
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DnsFreeFn dnsFree = nullptr;
    FreeInstanceFn freeInstance = nullptr;
    ~Ctx() { CloseHandle(done); }
};

VOID WINAPI onBrowse(DWORD status, PVOID context, PDNS_RECORD records) {
    auto* c = static_cast<Ctx*>(context);
    {
        std::lock_guard<std::mutex> l(c->m);
        for (auto* r = reinterpret_cast<DNS_RECORDW*>(records); r; r = r->pNext)
            if (r->wType == DNS_TYPE_PTR && r->Data.PTR.pNameHost && c->names.size() < 32) c->names.emplace_back(r->Data.PTR.pNameHost);
    }
    if (records && c->dnsFree) c->dnsFree(records, 1 /* DnsFreeRecordList */);
    if (status == ERROR_CANCELLED) SetEvent(c->done);
}

VOID WINAPI onResolve(DWORD status, PVOID context, Instance* inst) {
    auto* c = static_cast<Ctx*>(context);
    if (status == ERROR_SUCCESS && inst && inst->ip4Address) {
        const auto* b = reinterpret_cast<const unsigned char*>(inst->ip4Address);
        std::lock_guard<std::mutex> l(c->m);
        c->found.host = String(int(b[0])) + "." + String(int(b[1])) + "." + String(int(b[2])) + "." + String(int(b[3]));
        c->found.port = inst->wPort ? int(inst->wPort) : 9123;
        c->ok = true;
    }
    if (inst && c->freeInstance) c->freeInstance(inst);
    SetEvent(c->done);
}

std::vector<Found> scanWindows() {
    std::vector<Found> out;
    HMODULE dll = GetModuleHandleW(L"dnsapi.dll");
    if (!dll) dll = LoadLibraryExW(L"dnsapi.dll", nullptr, 0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
    if (!dll) return out;
    auto browse = reinterpret_cast<BrowseFn>(GetProcAddress(dll, "DnsServiceBrowse"));
    auto browseCancel = reinterpret_cast<BrowseCancelFn>(GetProcAddress(dll, "DnsServiceBrowseCancel"));
    auto resolve = reinterpret_cast<ResolveFn>(GetProcAddress(dll, "DnsServiceResolve"));
    auto resolveCancel = reinterpret_cast<ResolveCancelFn>(GetProcAddress(dll, "DnsServiceResolveCancel"));
    auto freeInstance = reinterpret_cast<FreeInstanceFn>(GetProcAddress(dll, "DnsServiceFreeInstance"));
    auto dnsFree = reinterpret_cast<DnsFreeFn>(GetProcAddress(dll, "DnsFree"));
    if (!browse || !browseCancel || !resolve || !resolveCancel || !freeInstance || !dnsFree) return out;

    auto* b = new Ctx();
    b->dnsFree = dnsFree;
    BrowseReq req{1, 0, L"_elg._tcp.local", reinterpret_cast<void*>(&onBrowse), b};
    Cancel cancel{};
    if (browse(&req, &cancel) != kPending) { delete b; return out; }
    Sleep(2500); // lights answer within a second or two
    browseCancel(&cancel);
    std::vector<std::wstring> names;
    if (WaitForSingleObject(b->done, 2000) == WAIT_OBJECT_0) {
        names = b->names;
        delete b;
    } else {
        std::lock_guard<std::mutex> l(b->m); // Windows may still call back: keep it alive (a few bytes, once)
        names = b->names;
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    for (auto& n : names) {
        auto* r = new Ctx();
        r->freeInstance = freeInstance;
        std::wstring q = n;
        ResolveReq rq{1, 0, q.data(), reinterpret_cast<void*>(&onResolve), r};
        Cancel rc{};
        if (resolve(&rq, &rc) != kPending) { delete r; continue; }
        if (WaitForSingleObject(r->done, 2000) == WAIT_OBJECT_0) {
            if (r->ok) out.push_back(r->found);
            delete r;
        } else {
            resolveCancel(&rc);
            if (WaitForSingleObject(r->done, 1000) == WAIT_OBJECT_0) delete r; // otherwise leaked on purpose
        }
    }
    return out;
}
#endif
} // namespace

bool isHomeAddress(const String& host) {
    juce::StringArray p;
    p.addTokens(host.trim(), ".", "");
    if (p.size() != 4) return false;
    int b[4];
    for (int i = 0; i < 4; ++i) {
        if (p[i].isEmpty() || p[i].length() > 3 || !p[i].containsOnly("0123456789")) return false;
        b[i] = p[i].getIntValue();
        if (b[i] > 255) return false;
    }
    if (b[3] == 0 || b[3] == 255) return false;
    return b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254);
}

int toMired(int kelvin) { return juce::jlimit(143, 344, juce::roundToInt(1000000.0 / juce::jlimit(2900, 7000, kelvin))); }
int toKelvin(int mired) { return juce::jlimit(2900, 7000, int(std::lround(1000000.0 / juce::jlimit(143, 344, mired) / 50.0)) * 50); }

// ---------------------------------------------------------------------------------------------- manager
LightManager::LightManager(const juce::File& d, std::function<void(const String&, const var&)> e, bool startWorker) : dir(d), emit(std::move(e)) {
    http = juceHttp;
#ifdef _WIN32
    scanner = scanWindows;
#else
    scanner = [] { return std::vector<Found>{}; };
#endif
    load();
    if (startWorker) {
        workerRunning = true;
        th = std::thread([this] { worker(); });
    }
}

LightManager::~LightManager() {
    {
        std::lock_guard<std::mutex> l(m);
        quit = true;
    }
    cv.notify_all();
    if (th.joinable()) th.join();
}

void LightManager::load() {
    const var cfg = juce::JSON::parse(dir.getChildFile("lights.json"));
    enabled = bool(cfg["enabled"]);
    if (auto* a = cfg["lights"].getArray())
        for (auto& v : *a) {
            Light l;
            l.id = v["id"].toString();
            l.host = v["host"].toString();
            l.port = juce::jlimit(1, 65535, v["port"].isVoid() ? 9123 : int(v["port"]));
            if (!okId(l.id) || !isHomeAddress(l.host) || lights.size() >= 32) continue;
            l.name = cleanName(v["name"].toString());
            l.product = cleanName(v["product"].toString());
            l.ticked = bool(v["ticked"]);
            lights[l.id] = l;
        }
}

void LightManager::save() {
    var cfg = obj();
    put(cfg, "enabled", enabled);
    juce::Array<var> a;
    for (auto& [id, l] : lights) {
        var o = obj();
        put(o, "id", l.id);
        put(o, "name", l.name);
        put(o, "product", l.product);
        put(o, "host", l.host);
        put(o, "port", l.port);
        put(o, "ticked", l.ticked);
        a.add(o);
    }
    put(cfg, "lights", a);
    dir.createDirectory();
    dir.getChildFile("lights.json").replaceWithText(juce::JSON::toString(cfg, false), false, false, "\n");
}

String LightManager::url(const Light& l, const char* path) const { return "http://" + l.host + ":" + String(l.port) + path; }

juce::var LightManager::viewLocked() const {
    var o = obj();
    put(o, "ok", true);
    put(o, "enabled", enabled);
    put(o, "scanning", scanning);
    put(o, "addError", addError);
    juce::Array<var> a;
    for (auto& [id, l] : lights) {
        var v = obj();
        put(v, "id", l.id);
        put(v, "name", l.name);
        put(v, "product", l.product);
        put(v, "host", l.host);
        put(v, "ticked", l.ticked);
        put(v, "present", l.present);
        put(v, "power", l.power);
        put(v, "bri", l.bri);
        put(v, "kelvin", toKelvin(l.mired));
        a.add(v);
    }
    put(o, "lights", a);
    return o;
}

juce::var LightManager::view() const {
    std::lock_guard<std::mutex> l(m);
    return viewLocked();
}

juce::var LightManager::state() const {
    std::lock_guard<std::mutex> lk(m);
    juce::Array<var> a;
    if (enabled)
        for (auto& [id, l] : lights)
            if (l.ticked) {
                var v = obj();
                put(v, "id", l.id);
                put(v, "name", l.name);
                put(v, "power", l.power);
                put(v, "bri", l.bri);
                put(v, "kelvin", toKelvin(l.mired));
                put(v, "present", l.present);
                a.add(v);
            }
    return a;
}

void LightManager::markChanged() { viewDirty = true; }

void LightManager::tick() {
    if (viewDirty.exchange(false) && emit) emit("lights.view", view());
}

// ---------------------------------------------------------------------------------------------- commands
juce::var LightManager::command(const String& cmd, const var& r) {
    auto fail = [](const String& e) { var o = obj(); put(o, "ok", false); put(o, "error", e); return o; };
    auto done = [&](bool notifyWorker = true) {
        if (notifyWorker) cv.notify_all();
        markChanged();
        return view();
    };
    std::unique_lock<std::mutex> lk(m);
    if (cmd == "lights.view") return viewLocked();
    if (cmd == "lights.enable") {
        enabled = bool(r["on"]);
        if (enabled) scanWanted = true;
        save();
        lk.unlock();
        return done();
    }
    if (cmd == "lights.scan") {
        if (!enabled) return fail("Switch on light control first");
        scanWanted = true;
        scanning = true;
        lk.unlock();
        return done();
    }
    if (cmd == "lights.add") {
        if (!enabled) return fail("Switch on light control first");
        const String host = r["host"].toString().trim();
        if (!isHomeAddress(host)) return fail("Type the light's address on your home network, like 192.168.1.20");
        if (addWanted.size() < 4) addWanted.push_back(host);
        addError = {};
        scanning = true;
        lk.unlock();
        return done();
    }
    const String id = r["id"].toString();
    if (cmd == "lights.light") {
        auto it = lights.find(id);
        if (it == lights.end()) return fail("Unknown light");
        if (r.hasProperty("on")) it->second.ticked = bool(r["on"]);
        if (r.hasProperty("name")) {
            const String n = cleanName(r["name"].toString());
            if (n.isNotEmpty()) it->second.name = n;
        }
        save();
        lk.unlock();
        return done();
    }
    if (cmd == "lights.forget") {
        if (!lights.erase(id)) return fail("Unknown light");
        save();
        lk.unlock();
        return done(false);
    }
    if (cmd == "lights.identify") {
        if (!enabled || !lights.count(id)) return fail("Unknown light");
        identifyWanted.push_back(id);
        lk.unlock();
        cv.notify_all();
        var o = obj();
        put(o, "ok", true);
        return o;
    }
    if (cmd == "lights.set") {
        if (!enabled) return fail("Light control is off");
        std::vector<Light*> targets;
        for (auto& [lid, l] : lights)
            if (l.ticked && (id == "all" || lid == id)) targets.push_back(&l);
        if (targets.empty()) return fail("No light to change");
        // Toggling several lights: if any is on, they all go off; otherwise all on.
        bool anyOn = false;
        for (auto* l : targets) anyOn = anyOn || l->power;
        for (auto* l : targets) {
            const var p = r["power"];
            if (p.isBool()) l->power = bool(p);
            else if (p.toString() == "toggle") l->power = !anyOn;
            if (r.hasProperty("bri")) l->bri = juce::jlimit(1, 100, int(r["bri"]));
            if (r.hasProperty("briStep")) {
                l->bri = juce::jlimit(1, 100, l->bri + juce::jlimit(-100, 100, int(r["briStep"])));
                if (int(r["briStep"]) > 0) l->power = true; // brightening a light that's off turns it on
            }
            if (r.hasProperty("kelvin")) l->mired = toMired(int(r["kelvin"]));
            if (r.hasProperty("kStep")) l->mired = toMired(toKelvin(l->mired) + juce::jlimit(-4000, 4000, int(r["kStep"])));
            l->dirty = true;
            l->changedAt = nowMs();
        }
        lk.unlock();
        cv.notify_all();
        markChanged();
        var o = obj();
        put(o, "ok", true);
        return o;
    }
    return fail("Unknown command: " + cmd);
}

// ---------------------------------------------------------------------------------------------- the worker
bool LightManager::probe(const String& host, int port, Light& out) {
    Light tmp;
    tmp.host = host;
    tmp.port = port;
    const Reply info = http("GET", url(tmp, "/elgato/accessory-info"), {});
    if (info.status != 200) return false;
    const var j = juce::JSON::parse(info.body);
    if (!j.isObject()) return false;
    String id = j["serialNumber"].toString().trim();
    if (!okId(id)) id = "ip-" + host.replaceCharacter('.', '-');
    out.id = id;
    out.host = host;
    out.port = port;
    out.product = cleanName(j["productName"].toString());
    out.name = cleanName(j["displayName"].toString());
    if (out.name.isEmpty()) out.name = out.product.isNotEmpty() ? out.product : String("Light");
    return poll(out);
}

bool LightManager::poll(Light& l) {
    const Reply r = http("GET", url(l, "/elgato/lights"), {});
    if (r.status != 200) return false;
    const var j = juce::JSON::parse(r.body);
    const var first = j["lights"][0];
    if (!first.isObject()) return false;
    l.power = int(first["on"]) != 0;
    l.bri = juce::jlimit(0, 100, int(first["brightness"]));
    l.mired = juce::jlimit(143, 344, int(first["temperature"]));
    return true;
}

bool LightManager::send(Light& l) {
    var one = obj();
    put(one, "on", l.power ? 1 : 0);
    put(one, "brightness", l.bri);
    put(one, "temperature", l.mired);
    var body = obj();
    put(body, "numberOfLights", 1);
    juce::Array<var> arr;
    arr.add(one);
    put(body, "lights", arr);
    return http("PUT", url(l, "/elgato/lights"), juce::JSON::toString(body, true)).status == 200;
}

void LightManager::workOnce() {
    // 1. Decide what to do (under the lock), 2. talk to lights (no lock), 3. merge the answers (under the lock).
    bool doScan = false, doPoll = false;
    std::vector<String> adds, idents;
    std::vector<Light> toSend, toPoll;
    {
        std::lock_guard<std::mutex> lk(m);
        if (!enabled) return;
        const auto now = nowMs();
        // Look around again every few minutes, but only while a ticked light is missing (it may have a new address).
        bool missing = false;
        for (auto& [id, l] : lights) missing = missing || (l.ticked && !l.present);
        doScan = scanWanted || (missing && now - lastScan > 3 * 60 * 1000);
        if (doScan) { scanWanted = false; lastScan = now; }
        adds.swap(addWanted);
        idents.swap(identifyWanted);
        for (auto& [id, l] : lights)
            if (l.ticked && l.dirty) {
                toSend.push_back(l);
                l.dirty = false;
            }
        doPoll = now - lastPoll >= 3000;
        if (doPoll) {
            lastPoll = now;
            for (auto& [id, l] : lights)
                if (l.ticked) toPoll.push_back(l);
        }
    }
    // Changes first: they're what someone is waiting to see.
    std::vector<std::pair<String, bool>> sent;
    for (auto& l : toSend) sent.emplace_back(l.id, send(l));
    for (auto& id : idents) {
        Light l;
        {
            std::lock_guard<std::mutex> lk(m);
            auto it = lights.find(id);
            if (it == lights.end()) continue;
            l = it->second;
        }
        http("POST", url(l, "/elgato/identify"), {});
    }
    std::vector<Light> seen;
    String err;
    for (auto& host : adds) {
        Light l;
        if (probe(host, 9123, l)) seen.push_back(l);
        else err = "No light answered at " + host;
    }
    if (doScan && scanner)
        for (auto& f : scanner()) {
            if (!isHomeAddress(f.host) || f.port < 1 || f.port > 65535) continue;
            Light l;
            if (probe(f.host, f.port, l)) seen.push_back(l);
        }
    std::vector<std::pair<Light, bool>> polled;
    for (auto& l : toPoll) {
        Light copy = l;
        const bool ok = poll(copy);
        polled.emplace_back(copy, ok);
    }

    std::lock_guard<std::mutex> lk(m);
    const String before = juce::JSON::toString(viewLocked(), true);
    bool cfgChanged = false;
    for (auto& [id, ok] : sent) {
        auto it = lights.find(id);
        if (it == lights.end()) continue;
        it->second.present = ok;
        if (!ok) it->second.dirty = true; // try again next round
    }
    for (auto& s : seen) {
        auto it = lights.find(s.id);
        if (it == lights.end()) {
            if (lights.size() >= 32) continue;
            lights[s.id] = s;
            lights[s.id].present = true;
            cfgChanged = true;
        } else {
            Light& l = it->second;
            if (l.host != s.host || l.port != s.port) { l.host = s.host; l.port = s.port; cfgChanged = true; }
            if (l.product.isEmpty()) l.product = s.product;
            l.present = true;
            if (!l.dirty && nowMs() - l.changedAt > 1500) { l.power = s.power; l.bri = s.bri; l.mired = s.mired; }
        }
    }
    for (auto& [p, ok] : polled) {
        auto it = lights.find(p.id);
        if (it == lights.end()) continue;
        Light& l = it->second;
        l.present = ok;
        // A change made here in the last moment wins over what the light said before it got it.
        if (ok && !l.dirty && nowMs() - l.changedAt > 1500) { l.power = p.power; l.bri = p.bri; l.mired = p.mired; }
    }
    if (!adds.empty()) addError = err;
    if (doScan || !adds.empty()) scanning = false;
    if (cfgChanged) save();
    if (juce::JSON::toString(viewLocked(), true) != before) markChanged();
}

void LightManager::worker() {
    while (true) {
        {
            std::unique_lock<std::mutex> lk(m);
            cv.wait_for(lk, std::chrono::milliseconds(100), [this] {
                if (quit) return true;
                if (scanWanted || !addWanted.empty() || !identifyWanted.empty()) return true;
                for (auto& [id, l] : lights)
                    if (l.dirty && l.ticked) return true;
                return false;
            });
            if (quit) return;
        }
        workOnce();
        std::this_thread::sleep_for(std::chrono::milliseconds(40)); // at most ~25 updates a second per light
    }
}

} // namespace jm::lights
