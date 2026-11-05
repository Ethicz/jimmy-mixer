#include "Obs.h"
#include "../win/Hid.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX // keep windows.h from defining min/max macros
#endif
#include <windows.h>
#include <dpapi.h>
#include <shellapi.h>
#endif

namespace jm::obs {

namespace {
using juce::String;
using juce::var;

var obj() { return var(new juce::DynamicObject()); }
void put(var& o, const char* k, const var& v) {
    if (auto* d = o.getDynamicObject()) d->setProperty(k, v);
}
/** A key that comes from OBS (a scene or source name, any language). */
void putName(var& o, const String& k, const var& v) {
    if (auto* d = o.getDynamicObject(); d && k.isNotEmpty()) d->setProperty(juce::Identifier(k), v);
}
/** OBS names: short, printable. Anything else is refused rather than sent. */
bool okName(const String& s) {
    if (s.isEmpty() || s.length() > 256) return false;
    for (auto c : s)
        if (c < 32 || c == 127) return false;
    return true;
}
String b64(const void* d, size_t n) { return juce::Base64::toBase64(d, n); }
String b64(const juce::MemoryBlock& mb) { return b64(mb.getData(), mb.getSize()); }
juce::MemoryBlock sha256(const String& s) {
    const auto raw = juce::SHA256(s.toRawUTF8(), s.getNumBytesAsUTF8()).getRawData();
    return raw;
}
const juce::StringArray kDo{"scene", "record", "recpause", "stream", "vcam", "replay", "replaysave", "mute", "source"};
constexpr int kEvents = 1 | 4 | 8 | 64 | 128; // General, Scenes, Inputs, Outputs, SceneItems
constexpr size_t kMaxMessage = 8 * 1024 * 1024;
} // namespace

// ---------------------------------------------------------------------------------------------- SHA-1 (RFC 3174)
juce::MemoryBlock sha1(const void* data, size_t size) {
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::vector<uint8_t> msg(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    const uint64_t bits = uint64_t(size) * 8;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) msg.push_back(0);
    for (int i = 7; i >= 0; --i) msg.push_back(uint8_t(bits >> (i * 8)));
    auto rol = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t(msg[off + i * 4]) << 24 | uint32_t(msg[off + i * 4 + 1]) << 16 | uint32_t(msg[off + i * 4 + 2]) << 8 | uint32_t(msg[off + i * 4 + 3]);
        for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            const uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    uint8_t out[20];
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = uint8_t(h[i] >> (24 - j * 8));
    return juce::MemoryBlock(out, 20);
}

String acceptFor(const String& key) {
    const String s = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    return b64(sha1(s.toRawUTF8(), s.getNumBytesAsUTF8()));
}

String authFor(const String& password, const String& salt, const String& challenge) {
    const String secret = b64(sha256(password + salt));
    return b64(sha256(secret + challenge));
}

// ---------------------------------------------------------------------------------------------- frames (RFC 6455)
juce::MemoryBlock frame(int opcode, const String& text, bool mask) { return frame(opcode, text.toRawUTF8(), text.getNumBytesAsUTF8(), mask); }

juce::MemoryBlock frame(int opcode, const void* data, size_t n, bool mask) {
    juce::MemoryOutputStream out;
    out.writeByte(char(0x80 | (opcode & 0x0F)));
    const uint8_t m = mask ? 0x80 : 0;
    if (n < 126) out.writeByte(char(m | uint8_t(n)));
    else if (n < 65536) {
        out.writeByte(char(m | 126));
        out.writeByte(char(n >> 8));
        out.writeByte(char(n & 0xFF));
    } else {
        out.writeByte(char(m | 127));
        for (int i = 7; i >= 0; --i) out.writeByte(char((uint64_t(n) >> (i * 8)) & 0xFF));
    }
    uint8_t key[4] = {0, 0, 0, 0};
    if (mask) {
        auto& rnd = juce::Random::getSystemRandom();
        for (auto& k : key) k = uint8_t(rnd.nextInt(256));
        out.write(key, 4);
    }
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) out.writeByte(char(p[i] ^ key[i % 4]));
    return out.getMemoryBlock();
}

bool takeFrame(juce::MemoryBlock& buf, int& opcode, bool& fin, juce::MemoryBlock& payload, bool& bad, bool expectMasked) {
    bad = false;
    const auto* b = static_cast<const uint8_t*>(buf.getData());
    const size_t have = buf.getSize();
    if (have < 2) return false;
    fin = (b[0] & 0x80) != 0;
    opcode = b[0] & 0x0F;
    const bool masked = (b[1] & 0x80) != 0;
    if ((b[0] & 0x70) != 0 || masked != expectMasked) { bad = true; return false; }
    uint64_t len = b[1] & 0x7F;
    size_t at = 2;
    if (len == 126) {
        if (have < 4) return false;
        len = uint64_t(b[2]) << 8 | b[3];
        at = 4;
    } else if (len == 127) {
        if (have < 10) return false;
        len = 0;
        for (int i = 0; i < 8; ++i) len = len << 8 | b[2 + i];
        at = 10;
    }
    if (len > kMaxMessage) { bad = true; return false; }
    uint8_t key[4] = {0, 0, 0, 0};
    if (masked) {
        if (have < at + 4) return false;
        std::memcpy(key, b + at, 4);
        at += 4;
    }
    if (have < at + len) return false;
    payload.setSize(size_t(len));
    auto* p = static_cast<uint8_t*>(payload.getData());
    for (size_t i = 0; i < len; ++i) p[i] = b[at + i] ^ key[i % 4];
    buf.removeSection(0, at + size_t(len));
    return true;
}

// ---------------------------------------------------------------------------------------------- password storage
String protect(const String& secret) {
    if (secret.isEmpty()) return {};
#ifdef _WIN32
    DATA_BLOB in{DWORD(secret.getNumBytesAsUTF8()), reinterpret_cast<BYTE*>(const_cast<char*>(secret.toRawUTF8()))};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Jimmy Mixer: OBS", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    const String s = "dpapi:" + b64(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return s;
#else
    return "b64:" + b64(secret.toRawUTF8(), secret.getNumBytesAsUTF8());
#endif
}

String unprotect(const String& stored) {
    juce::MemoryOutputStream raw;
#ifdef _WIN32
    if (!stored.startsWith("dpapi:") || !juce::Base64::convertFromBase64(raw, stored.substring(6))) return {};
    DATA_BLOB in{DWORD(raw.getDataSize()), static_cast<BYTE*>(const_cast<void*>(raw.getData()))};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    const String s = String::fromUTF8(reinterpret_cast<const char*>(out.pbData), int(out.cbData));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return s;
#else
    if (!stored.startsWith("b64:") || !juce::Base64::convertFromBase64(raw, stored.substring(4))) return {};
    return String::fromUTF8(static_cast<const char*>(raw.getData()), int(raw.getDataSize()));
#endif
}

// ---------------------------------------------------------------------------------------------- manager
ObsManager::ObsManager(const juce::File& d, std::function<void(const String&, const var&)> e, bool startWorker) : dir(d), emit(std::move(e)) {
    pluginFrom = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getSiblingFile("OBS");
    pluginTo = juce::File::getSpecialLocation(juce::File::commonApplicationDataDirectory).getChildFile("obs-studio").getChildFile("plugins").getChildFile("jimmy-mixer");
    load();
    if (startWorker) th = std::thread([this] { worker(); });
}

ObsManager::~ObsManager() {
    {
        std::lock_guard<std::mutex> l(m);
        quit = true;
    }
    cv.notify_all();
    if (th.joinable()) th.join();
}

void ObsManager::load() {
    const var cfg = juce::JSON::parse(dir.getChildFile("obs.json"));
    enabled = bool(cfg["enabled"]);
    sendMix = bool(cfg["sendMixes"]);
    port = juce::jlimit(1024, 65535, cfg["port"].isVoid() ? 4455 : int(cfg["port"]));
    pwStored = cfg["password"].toString();
    status = enabled ? "Connecting" : "Off";
}

void ObsManager::save() {
    var cfg = obj();
    put(cfg, "enabled", enabled);
    put(cfg, "sendMixes", sendMix);
    put(cfg, "port", port);
    put(cfg, "password", pwStored);
    dir.createDirectory();
    dir.getChildFile("obs.json").replaceWithText(juce::JSON::toString(cfg, false), false, false, "\n");
}

void ObsManager::setStatus(const String& s, bool c) {
    std::lock_guard<std::mutex> l(m);
    if (status == s && connected == c) return;
    status = s;
    connected = c;
    if (!c) {
        scenes.clear();
        scene = {};
        inputs.clear();
        items.clear();
        recording = recPaused = streaming = vcam = replay = false;
        pending.clear();
        outbox.clear();
    }
    viewDirty = true;
}

var ObsManager::viewLocked() const {
    var o = obj();
    put(o, "ok", true);
    put(o, "enabled", enabled);
    put(o, "sendMixes", sendMix);
    put(o, "plugin", plugin);
    put(o, "port", port);
    put(o, "hasPassword", pwStored.isNotEmpty());
    put(o, "connected", connected);
    put(o, "status", status);
    put(o, "version", version);
    juce::Array<var> sc;
    for (auto& s : scenes) sc.add(s);
    put(o, "scenes", sc);
    put(o, "scene", scene);
    put(o, "recording", recording);
    put(o, "recPaused", recPaused);
    put(o, "streaming", streaming);
    put(o, "vcam", vcam);
    put(o, "replay", replay);
    juce::Array<var> in;
    for (auto& [name, i] : inputs) {
        var v = obj();
        put(v, "name", name);
        put(v, "audio", i.muted >= 0);
        put(v, "muted", i.muted == 1);
        in.add(v);
    }
    put(o, "inputs", in);
    var src = obj();
    for (auto& [s, list] : items) {
        juce::Array<var> a;
        for (auto& it : list) {
            var v = obj();
            put(v, "name", it.name);
            put(v, "enabled", it.enabled);
            a.add(v);
        }
        putName(src, s, a);
    }
    put(o, "sources", src);
    return o;
}

var ObsManager::view() const {
    std::lock_guard<std::mutex> l(m);
    return viewLocked();
}

var ObsManager::state() const {
    std::lock_guard<std::mutex> l(m);
    var o = obj();
    put(o, "connected", connected);
    if (!connected) return o;
    put(o, "scene", scene);
    put(o, "rec", recording);
    put(o, "recPaused", recPaused);
    put(o, "stream", streaming);
    put(o, "vcam", vcam);
    put(o, "replay", replay);
    var mu = obj();
    for (auto& [name, i] : inputs)
        if (i.muted >= 0) putName(mu, name, i.muted == 1);
    put(o, "muted", mu);
    var src = obj();
    for (auto& [s, list] : items) {
        var one = obj();
        for (auto& it : list) putName(one, it.name, it.enabled);
        putName(src, s, one);
    }
    put(o, "sources", src);
    return o;
}

void ObsManager::tick() {
    if (viewDirty.exchange(false) && emit) emit("obs.view", view());
}

bool ObsManager::waitConnected(int ms) {
    const auto until = juce::Time::getMillisecondCounter() + uint32_t(ms);
    while (juce::Time::getMillisecondCounter() < until) {
        {
            std::lock_guard<std::mutex> l(m);
            if (connected && !scenes.isEmpty()) return true;
        }
        juce::Thread::sleep(20);
    }
    return false;
}

// ---------------------------------------------------------------------------------------------- commands
var ObsManager::command(const String& cmd, const var& r) {
    auto fail = [](const String& e) { var o = obj(); put(o, "ok", false); put(o, "error", e); return o; };
    if (cmd == "obs.view") {
        const String p = pluginState();
        { std::lock_guard<std::mutex> l(m); plugin = p; }
        return view();
    }
    if (cmd == "obs.plugin") return bool(r["remove"]) ? removePlugin(bool(r["admin"])) : installPlugin(bool(r["admin"]));
    if (cmd == "obs.settings") {
        if (r.hasProperty("sendMixes")) { // doesn't touch the connection
            std::lock_guard<std::mutex> l(m);
            sendMix = bool(r["sendMixes"]);
            save();
            viewDirty = true;
            if (!r.hasProperty("enabled") && !r.hasProperty("port") && !r.hasProperty("password") && !r.hasProperty("clearPassword")) return viewLocked();
        }
        {
            std::lock_guard<std::mutex> l(m);
            if (r.hasProperty("enabled")) enabled = bool(r["enabled"]);
            if (r.hasProperty("port")) {
                const int p = int(r["port"]);
                if (p < 1024 || p > 65535) return fail("Use the port shown in OBS (usually 4455)");
                port = p;
            }
            if (bool(r["clearPassword"])) pwStored = {};
            else if (r["password"].toString().isNotEmpty()) {
                const String pw = r["password"].toString();
                if (pw.length() > 128) return fail("That password is too long");
                pwStored = protect(pw);
            }
            ++settingsGen;
            status = enabled ? "Connecting" : "Off";
            save();
            viewDirty = true;
        }
        cv.notify_all();
        return view();
    }
    if (cmd != "obs.do") return fail("Unknown command: " + cmd);

    std::unique_lock<std::mutex> l(m);
    if (!enabled) return fail("OBS control is off");
    if (!connected) return fail("OBS isn't connected");
    const String what = r["what"].toString();
    if (!kDo.contains(what)) return fail("Unknown OBS action");
    var data = obj();
    String type;
    const String mode = r["mode"].toString(); // "toggle" (default), "on", "off"
    if (what == "scene") {
        const String s = r["scene"].toString();
        if (!okName(s) || !scenes.contains(s)) return fail("No scene called that in OBS");
        put(data, "sceneName", s);
        type = "SetCurrentProgramScene";
    } else if (what == "record") type = mode == "on" ? "StartRecord" : mode == "off" ? "StopRecord" : "ToggleRecord";
    else if (what == "recpause") type = "ToggleRecordPause";
    else if (what == "stream") type = mode == "on" ? "StartStream" : mode == "off" ? "StopStream" : "ToggleStream";
    else if (what == "vcam") type = mode == "on" ? "StartVirtualCam" : mode == "off" ? "StopVirtualCam" : "ToggleVirtualCam";
    else if (what == "replay") type = mode == "on" ? "StartReplayBuffer" : mode == "off" ? "StopReplayBuffer" : "ToggleReplayBuffer";
    else if (what == "replaysave") type = "SaveReplayBuffer";
    else if (what == "mute") {
        const String in = r["input"].toString();
        auto it = inputs.find(in);
        if (!okName(in) || it == inputs.end() || it->second.muted < 0) return fail("No audio source called that in OBS");
        put(data, "inputName", in);
        if (mode == "on" || mode == "off") {
            put(data, "inputMuted", mode == "on");
            type = "SetInputMute";
        } else type = "ToggleInputMute";
    } else if (what == "source") {
        const String s = r["scene"].toString(), src = r["source"].toString();
        auto sc = items.find(s);
        if (!okName(s) || !okName(src) || sc == items.end()) return fail("No scene called that in OBS");
        const Item* found = nullptr;
        for (auto& it : sc->second)
            if (it.name == src) found = &it;
        if (!found) return fail("No source called that in that scene");
        put(data, "sceneName", s);
        put(data, "sceneItemId", found->id);
        put(data, "sceneItemEnabled", mode == "on" ? true : mode == "off" ? false : !found->enabled);
        type = "SetSceneItemEnabled";
    }
    l.unlock();
    request(type, data, "do");
    var o = obj();
    put(o, "ok", true);
    return o;
}

void ObsManager::request(const String& type, const var& data, const String& tag) {
    {
        std::lock_guard<std::mutex> l(m);
        if (pending.size() > 500) return; // OBS isn't answering; don't pile up
        const String id = "jm" + String(nextId++);
        pending[id] = tag;
        var d = obj();
        put(d, "requestType", type);
        put(d, "requestId", id);
        if (data.isObject()) put(d, "requestData", data);
        var msg = obj();
        put(msg, "op", 6);
        put(msg, "d", d);
        outbox.push_back(juce::JSON::toString(msg, true));
    }
    cv.notify_all();
}

void ObsManager::refreshAll() {
    request("GetVersion", {}, "version");
    request("GetSceneList", {}, "scenes");
    request("GetRecordStatus", {}, "rec");
    request("GetStreamStatus", {}, "stream");
    request("GetVirtualCamStatus", {}, "vcam");
    request("GetReplayBufferStatus", {}, "replay");
    request("GetInputList", {}, "inputs");
}

void ObsManager::handleResponse(const String& tag, const String&, const var& d, bool ok) {
    std::vector<std::pair<String, var>> more; // follow-up requests, sent after the lock is let go
    {
        std::lock_guard<std::mutex> l(m);
        viewDirty = true;
        if (tag == "version") version = d["obsVersion"].toString().substring(0, 20);
        else if (tag == "scenes" && ok) {
            std::vector<std::pair<int, String>> list;
            if (auto* a = d["scenes"].getArray())
                for (auto& s : *a)
                    if (okName(s["sceneName"].toString()) && list.size() < 200) list.emplace_back(int(s["sceneIndex"]), s["sceneName"].toString());
            std::sort(list.begin(), list.end(), [](auto& x, auto& y) { return x.first > y.first; }); // top of OBS's list first
            scenes.clear();
            for (auto& [i, n] : list) scenes.add(n);
            scene = d["currentProgramSceneName"].toString();
            for (auto it = items.begin(); it != items.end();) it = scenes.contains(it->first) ? std::next(it) : items.erase(it);
            for (auto& s : scenes) {
                var q = obj();
                put(q, "sceneName", s);
                more.emplace_back("items:" + s, q);
            }
        } else if (tag.startsWith("items:") && ok) {
            const String s = tag.substring(6);
            std::vector<Item> list;
            if (auto* a = d["sceneItems"].getArray())
                for (auto& it : *a)
                    if (okName(it["sourceName"].toString()) && list.size() < 300)
                        list.push_back({juce::int64(it["sceneItemId"]), it["sourceName"].toString(), bool(it["sceneItemEnabled"])});
            items[s] = std::move(list);
        } else if (tag == "rec") {
            recording = ok && bool(d["outputActive"]);
            recPaused = ok && bool(d["outputPaused"]);
        } else if (tag == "stream") streaming = ok && bool(d["outputActive"]);
        else if (tag == "vcam") vcam = ok && bool(d["outputActive"]);
        else if (tag == "replay") replay = ok && bool(d["outputActive"]);
        else if (tag == "inputs" && ok) {
            std::map<String, Input> next;
            if (auto* a = d["inputs"].getArray())
                for (auto& in : *a) {
                    const String n = in["inputName"].toString();
                    if (!okName(n) || next.size() >= 200) continue;
                    Input i;
                    i.name = n;
                    i.kind = in["inputKind"].toString().substring(0, 80);
                    auto old = inputs.find(n);
                    i.muted = old != inputs.end() ? old->second.muted : -1;
                    next[n] = i;
                    var q = obj();
                    put(q, "inputName", n);
                    more.emplace_back("mute:" + n, q);
                }
            inputs = std::move(next);
        } else if (tag.startsWith("mute:")) {
            auto it = inputs.find(tag.substring(5));
            if (it != inputs.end()) it->second.muted = ok ? (bool(d["inputMuted"]) ? 1 : 0) : -1;
        }
    }
    for (auto& [t, q] : more) request(t.startsWith("items:") ? "GetSceneItemList" : "GetInputMute", q, t);
}

void ObsManager::handleEvent(const String& type, const var& d) {
    String again;
    var q;
    {
        std::lock_guard<std::mutex> l(m);
        viewDirty = true;
        if (type == "CurrentProgramSceneChanged") scene = d["sceneName"].toString();
        else if (type == "SceneListChanged" || type == "SceneCreated" || type == "SceneRemoved" || type == "SceneNameChanged") again = "scenes";
        else if (type == "SceneItemCreated" || type == "SceneItemRemoved" || type == "SceneItemListReindexed") {
            again = "items:" + d["sceneName"].toString();
            q = obj();
            put(q, "sceneName", d["sceneName"]);
        } else if (type == "SceneItemEnableStateChanged") {
            auto sc = items.find(d["sceneName"].toString());
            if (sc != items.end())
                for (auto& it : sc->second)
                    if (it.id == juce::int64(d["sceneItemId"])) it.enabled = bool(d["sceneItemEnabled"]);
        } else if (type == "InputCreated" || type == "InputRemoved" || type == "InputNameChanged") again = "inputs";
        else if (type == "InputMuteStateChanged") {
            auto it = inputs.find(d["inputName"].toString());
            if (it != inputs.end()) it->second.muted = bool(d["inputMuted"]) ? 1 : 0;
        } else if (type == "RecordStateChanged") {
            const String st = d["outputState"].toString();
            recording = bool(d["outputActive"]);
            if (st == "OBS_WEBSOCKET_OUTPUT_PAUSED") recPaused = true;
            else if (st == "OBS_WEBSOCKET_OUTPUT_RESUMED" || !recording) recPaused = false;
        } else if (type == "StreamStateChanged") streaming = bool(d["outputActive"]);
        else if (type == "VirtualcamStateChanged") vcam = bool(d["outputActive"]);
        else if (type == "ReplayBufferStateChanged") replay = bool(d["outputActive"]);
        else if (type == "ExitStarted") status = "OBS is closing";
    }
    if (again == "scenes") request("GetSceneList", {}, "scenes");
    else if (again == "inputs") request("GetInputList", {}, "inputs");
    else if (again.startsWith("items:") && okName(again.substring(6))) request("GetSceneItemList", q, again);
}

void ObsManager::onMessage(const var& msg) {
    const int op = int(msg["op"]);
    const var d = msg["d"];
    if (op == 5) handleEvent(d["eventType"].toString(), d["eventData"]);
    else if (op == 7) {
        String tag;
        {
            std::lock_guard<std::mutex> l(m);
            auto it = pending.find(d["requestId"].toString());
            if (it == pending.end()) return;
            tag = it->second;
            pending.erase(it);
        }
        handleResponse(tag, d["requestType"].toString(), d["responseData"], bool(d["requestStatus"]["result"]));
    }
}

// ---------------------------------------------------------------------------------------------- the OBS plugin
// It ships next to JimmyMixer.exe (OBS\jimmy-mixer.dll, checked by the installer against the build's checksums,
// which also writes OBS\jimmy-mixer.sha256). Installing copies it into OBS's own plugin folder, in both the
// current layout (OBS 32+) and the older bin\64bit one, and checks the copies.
namespace {
String fileHash(const juce::File& f) {
    juce::FileInputStream in(f);
    if (!in.openedOk() || f.getSize() > 64 * 1024 * 1024) return {};
    return juce::SHA256(in).toHexString().toUpperCase();
}
const char* kLocale = "JimmyMixerMix=\"Jimmy Mixer mix\"\n";
} // namespace

String ObsManager::pluginState() {
    const juce::File dll = pluginFrom.getChildFile("jimmy-mixer.dll");
    const String want = pluginFrom.getChildFile("jimmy-mixer.sha256").loadFileAsString().trim().toUpperCase();
    if (!dll.existsAsFile() || want.length() != 64 || fileHash(dll) != want) return "missing";
    const juce::File a = pluginTo.getChildFile("jimmy-mixer.dll"), b = pluginTo.getChildFile("bin").getChildFile("64bit").getChildFile("jimmy-mixer.dll");
    if (!a.existsAsFile() && !b.existsAsFile()) return "notInstalled";
    return fileHash(a) == want && fileHash(b) == want ? "installed" : "update";
}

var ObsManager::installPlugin(bool admin) {
    auto fail = [](const String& e, bool needAdmin = false) { var o = obj(); put(o, "ok", false); put(o, "error", e); put(o, "needAdmin", needAdmin); return o; };
    const juce::File dll = pluginFrom.getChildFile("jimmy-mixer.dll");
    const String want = pluginFrom.getChildFile("jimmy-mixer.sha256").loadFileAsString().trim().toUpperCase();
    if (!dll.existsAsFile() || want.length() != 64 || fileHash(dll) != want) return fail("The OBS part of Jimmy Mixer is missing or damaged. Run INSTALL again.");
    if (win::processRunning(L"obs64.exe")) return fail("Close OBS first, then try again.");
    const juce::File binDir = pluginTo.getChildFile("bin").getChildFile("64bit"), loc = pluginTo.getChildFile("data").getChildFile("locale");
#ifdef _WIN32
    if (admin) {
        // One fixed script, our own paths only, run elevated after you click Yes in Windows' prompt.
        auto q = [](const juce::File& f) { return "'" + f.getFullPathName().replace("'", "''") + "'"; };
        const String script = "$ErrorActionPreference='Stop';"
                              "New-Item -ItemType Directory -Force -Path " + q(binDir) + "," + q(loc) + " | Out-Null;"
                              "Copy-Item -LiteralPath " + q(dll) + " -Destination " + q(pluginTo.getChildFile("jimmy-mixer.dll")) + " -Force;"
                              "Copy-Item -LiteralPath " + q(dll) + " -Destination " + q(binDir.getChildFile("jimmy-mixer.dll")) + " -Force;"
                              "Set-Content -LiteralPath " + q(loc.getChildFile("en-US.ini")) + " -Value 'JimmyMixerMix=\"Jimmy Mixer mix\"'";
        const String args = "-NoProfile -NonInteractive -WindowStyle Hidden -Command \"" + script.replace("\"", "\\\"") + "\"";
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOASYNC;
        sei.lpVerb = L"runas";
        sei.lpFile = L"powershell.exe";
        sei.lpParameters = args.toWideCharPointer();
        sei.nShow = SW_HIDE;
        if (!ShellExecuteExW(&sei)) return fail("Windows didn't run the install (the prompt was closed).");
        var o = obj();
        put(o, "ok", true);
        put(o, "pending", true);
        return o;
    }
#else
    juce::ignoreUnused(admin);
#endif
    bool ok = binDir.createDirectory() && loc.createDirectory();
    ok = ok && dll.copyFileTo(pluginTo.getChildFile("jimmy-mixer.dll")) && dll.copyFileTo(binDir.getChildFile("jimmy-mixer.dll"));
    ok = ok && loc.getChildFile("en-US.ini").replaceWithText(kLocale);
    if (!ok) return fail("Windows didn't let Jimmy Mixer write to OBS's plugin folder.", true);
    const String st = pluginState();
    { std::lock_guard<std::mutex> l(m); plugin = st; viewDirty = true; }
    if (st != "installed") return fail("The copy in OBS's plugin folder doesn't match. Try again.");
    return view();
}

var ObsManager::removePlugin(bool admin) {
    auto fail = [](const String& e, bool needAdmin = false) { var o = obj(); put(o, "ok", false); put(o, "error", e); put(o, "needAdmin", needAdmin); return o; };
    if (pluginTo.getFileName() != "jimmy-mixer") return fail("Unexpected plugin folder"); // only ever our own folder
    if (win::processRunning(L"obs64.exe")) return fail("Close OBS first, then try again.");
#ifdef _WIN32
    if (admin) {
        const String script = "Remove-Item -LiteralPath '" + pluginTo.getFullPathName().replace("'", "''") + "' -Recurse -Force";
        const String args = "-NoProfile -NonInteractive -WindowStyle Hidden -Command \"" + script + "\"";
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOASYNC;
        sei.lpVerb = L"runas";
        sei.lpFile = L"powershell.exe";
        sei.lpParameters = args.toWideCharPointer();
        sei.nShow = SW_HIDE;
        if (!ShellExecuteExW(&sei)) return fail("Windows didn't run it (the prompt was closed).");
        var o = obj();
        put(o, "ok", true);
        put(o, "pending", true);
        return o;
    }
#else
    juce::ignoreUnused(admin);
#endif
    if (pluginTo.exists() && !pluginTo.deleteRecursively()) return fail("Windows didn't let Jimmy Mixer remove it from OBS's plugin folder.", true);
    const String st = pluginState();
    { std::lock_guard<std::mutex> l(m); plugin = st; viewDirty = true; }
    return view();
}

// ---------------------------------------------------------------------------------------------- connection
bool ObsManager::sendText(juce::StreamingSocket& s, const String& text) {
    const auto f = frame(1, text, true);
    return s.write(f.getData(), int(f.getSize())) == int(f.getSize());
}

bool ObsManager::session() {
    int gen, p;
    String pw;
    {
        std::lock_guard<std::mutex> l(m);
        gen = settingsGen;
        p = port;
        pw = unprotect(pwStored);
    }
    juce::StreamingSocket s;
    if (!s.connect("127.0.0.1", p, 1500)) {
        setStatus("Waiting for OBS (open OBS, then Tools > WebSocket Server Settings > Enable)", false);
        return true;
    }
    // Handshake.
    juce::MemoryBlock keyBytes;
    keyBytes.setSize(16);
    juce::Random::getSystemRandom().fillBitsRandomly(keyBytes.getData(), keyBytes.getSize());
    const String key = b64(keyBytes);
    const String req = "GET / HTTP/1.1\r\nHost: 127.0.0.1:" + String(p) + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key
                       + "\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: obswebsocket.json\r\n\r\n";
    if (s.write(req.toRawUTF8(), int(req.getNumBytesAsUTF8())) != int(req.getNumBytesAsUTF8())) return true;
    juce::MemoryBlock buf;
    String head;
    const auto until = juce::Time::getMillisecondCounter() + 3000;
    while (juce::Time::getMillisecondCounter() < until) {
        if (s.waitUntilReady(true, 100) == 1) {
            char tmp[4096];
            const int n = s.read(tmp, sizeof(tmp), false);
            if (n <= 0) return true;
            buf.append(tmp, size_t(n));
            const String sofar = String::fromUTF8(static_cast<const char*>(buf.getData()), int(buf.getSize()));
            const int end = sofar.indexOf("\r\n\r\n");
            if (end >= 0) {
                head = sofar.substring(0, end);
                buf.removeSection(0, size_t(head.getNumBytesAsUTF8() + 4));
                break;
            }
            if (buf.getSize() > 8192) return true;
        }
    }
    juce::StringArray lines;
    lines.addLines(head);
    String accept;
    for (auto& ln : lines)
        if (ln.upToFirstOccurrenceOf(":", false, false).trim().equalsIgnoreCase("Sec-WebSocket-Accept")) accept = ln.fromFirstOccurrenceOf(":", false, false).trim();
    if (!lines[0].startsWith("HTTP/1.1 101") || accept != acceptFor(key)) {
        setStatus("Something else is using OBS's port", false);
        return true;
    }

    String text; // a message arriving in pieces
    bool identified = false;
    auto lastPing = juce::Time::getMillisecondCounter();
    while (true) {
        // Settings changed or shutting down: leave politely.
        {
            std::unique_lock<std::mutex> l(m);
            if (quit || settingsGen != gen || !enabled) {
                l.unlock();
                const auto f = frame(8, {}, true);
                s.write(f.getData(), int(f.getSize()));
                return true;
            }
            if (identified)
                while (!outbox.empty()) {
                    const String msg = outbox.front();
                    outbox.pop_front();
                    l.unlock();
                    if (!sendText(s, msg)) return true;
                    l.lock();
                }
        }
        if (juce::Time::getMillisecondCounter() - lastPing > 20000) { // keeps the connection honest
            const auto f = frame(9, "jm", true);
            if (s.write(f.getData(), int(f.getSize())) != int(f.getSize())) return true;
            lastPing = juce::Time::getMillisecondCounter();
        }
        const int ready = s.waitUntilReady(true, 30);
        if (ready < 0) { setStatus("OBS closed the connection", false); return true; }
        if (ready == 1) {
            char tmp[16384];
            const int n = s.read(tmp, sizeof(tmp), false);
            if (n <= 0) { setStatus("OBS closed the connection", false); return true; }
            buf.append(tmp, size_t(n));
        }
        int op = 0;
        bool fin = false, bad = false;
        juce::MemoryBlock payload;
        while (takeFrame(buf, op, fin, payload, bad, false)) {
            if (op == 8) { // close: 4009 is a wrong password
                const auto* pb = static_cast<const uint8_t*>(payload.getData());
                const int code = payload.getSize() >= 2 ? (pb[0] << 8 | pb[1]) : 0;
                if (code == 4009) { setStatus("Wrong OBS password", false); return false; }
                setStatus("OBS closed the connection", false);
                return true;
            }
            if (op == 9) {
                const auto f = frame(10, payload.getData(), std::min<size_t>(payload.getSize(), 125), true);
                s.write(f.getData(), int(f.getSize()));
                continue;
            }
            if (op == 10) continue;
            if (op == 1 || op == 0) {
                text += String::fromUTF8(static_cast<const char*>(payload.getData()), int(payload.getSize()));
                if (size_t(text.getNumBytesAsUTF8()) > kMaxMessage) return true;
                if (!fin) continue;
                const var msg = juce::JSON::parse(text);
                text = {};
                const int mop = int(msg["op"]);
                if (mop == 0) { // Hello: log in
                    var d = obj();
                    put(d, "rpcVersion", 1);
                    put(d, "eventSubscriptions", kEvents);
                    const var auth = msg["d"]["authentication"];
                    if (auth.isObject()) {
                        if (pw.isEmpty()) { setStatus("OBS needs its WebSocket password", false); return false; }
                        put(d, "authentication", authFor(pw, auth["salt"].toString(), auth["challenge"].toString()));
                    }
                    var id = obj();
                    put(id, "op", 1);
                    put(id, "d", d);
                    if (!sendText(s, juce::JSON::toString(id, true))) return true;
                } else if (mop == 2) { // Identified
                    identified = true;
                    setStatus("Connected", true);
                    refreshAll();
                } else if (identified) onMessage(msg);
            }
        }
        if (bad) { setStatus("OBS sent something unexpected", false); return true; }
    }
}

void ObsManager::worker() {
    int wait = 0;
    while (true) {
        {
            std::unique_lock<std::mutex> l(m);
            const int gen = settingsGen;
            cv.wait_for(l, std::chrono::milliseconds(wait), [&] { return quit || settingsGen != gen; });
            if (quit) return;
            if (!enabled) { wait = 1000; continue; }
        }
        const bool keepTrying = session();
        String st;
        {
            std::lock_guard<std::mutex> l(m);
            st = !enabled ? String("Off") : connected ? String("Connecting") : status;
        }
        setStatus(st, false);
        if (!keepTrying) { // wrong or missing password: wait for new settings
            std::unique_lock<std::mutex> l(m);
            const int gen = settingsGen;
            cv.wait(l, [&] { return quit || settingsGen != gen; });
            if (quit) return;
            wait = 0;
            continue;
        }
        wait = 3000; // OBS isn't open: look again in a few seconds
    }
}

} // namespace jm::obs
