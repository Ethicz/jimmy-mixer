#include "Obsbot.h"

namespace jm::cams {

namespace {
using juce::String;
using juce::var;
var obj() { return var(new juce::DynamicObject()); }
void put(var& o, const char* k, const var& v) {
    if (auto* d = o.getDynamicObject()) d->setProperty(k, v);
}
const char* kGetInfo = "/OBSBOT/WebCam/General/GetDeviceInfo";
const char* kInfo = "/OBSBOT/WebCam/General/DeviceInfo";
} // namespace

// ---------------------------------------------------------------------------------------------- OSC (ints and strings)
namespace oscmsg {
static void padded(juce::MemoryOutputStream& o, const String& s) {
    const size_t n = s.getNumBytesAsUTF8();
    o.write(s.toRawUTF8(), n);
    for (size_t pad = 4 - (n % 4); pad > 0; --pad) o.writeByte(0); // at least one NUL, then up to a multiple of 4
}

juce::MemoryBlock encode(const String& address, const std::vector<Arg>& args) {
    juce::MemoryOutputStream o;
    padded(o, address);
    String tags = ",";
    for (auto& a : args) tags << (std::holds_alternative<int>(a) ? "i" : "s");
    padded(o, tags);
    for (auto& a : args) {
        if (auto* i = std::get_if<int>(&a)) {
            const uint32_t u = uint32_t(*i);
            for (int k = 3; k >= 0; --k) o.writeByte(char((u >> (k * 8)) & 0xFF));
        } else padded(o, std::get<String>(a));
    }
    return o.getMemoryBlock();
}

static bool readStr(const uint8_t* b, size_t n, size_t& at, String& out) {
    size_t end = at;
    while (end < n && b[end] != 0) ++end;
    if (end >= n || end - at > 256) return false;
    out = String::fromUTF8(reinterpret_cast<const char*>(b + at), int(end - at));
    at = (end + 4) & ~size_t(3);
    return at <= n;
}

bool decode(const void* data, size_t size, String& address, std::vector<Arg>& args) {
    const auto* b = static_cast<const uint8_t*>(data);
    if (!b || size < 4 || size > 8192) return false;
    size_t at = 0;
    String tags;
    if (!readStr(b, size, at, address) || !address.startsWith("/")) return false;
    if (at >= size) return true;
    if (!readStr(b, size, at, tags) || !tags.startsWith(",") || tags.length() > 40) return false;
    for (int k = 1; k < tags.length(); ++k) {
        const auto t = tags[k];
        if (t == 'i' || t == 'f') {
            if (at + 4 > size) return false;
            const uint32_t u = uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | b[at + 3];
            at += 4;
            if (t == 'i') args.push_back(int(int32_t(u)));
            else {
                float f;
                std::memcpy(&f, &u, 4);
                args.push_back(std::isfinite(f) ? int(std::lround(f)) : 0);
            }
        } else if (t == 's' || t == 'S') {
            String s;
            if (!readStr(b, size, at, s)) return false;
            args.push_back(s);
        } else if (t == 'T' || t == 'F') args.push_back(t == 'T' ? 1 : 0);
        else return false;
    }
    return true;
}
} // namespace oscmsg

// ---------------------------------------------------------------------------------------------- the link
ObsbotLink::ObsbotLink(const juce::File& d, std::function<void()> c, bool startWorker) : dir(d), changed(std::move(c)) {
    const var cfg = juce::JSON::parse(dir.getChildFile("obsbot.json"));
    enabled = bool(cfg["enabled"]);
    port = juce::jlimit(1024, 65535, cfg["port"].isVoid() ? 16284 : int(cfg["port"]));
    status = enabled ? "Looking for OBSBOT Center" : "Off";
    for (int i = 0; i < 4; ++i) slots.add({});
    if (startWorker) th = std::thread([this] { worker(); });
}

ObsbotLink::~ObsbotLink() {
    {
        std::lock_guard<std::mutex> l(m);
        quit = true;
    }
    cv.notify_all();
    if (th.joinable()) th.join();
}

void ObsbotLink::save() {
    var cfg = obj();
    put(cfg, "enabled", enabled);
    put(cfg, "port", port);
    dir.createDirectory();
    dir.getChildFile("obsbot.json").replaceWithText(juce::JSON::toString(cfg, false), false, false, "\n");
}

String ObsbotLink::family(const String& name) {
    const String n = name.toLowerCase();
    if (!n.contains("obsbot")) return {};
    if (n.contains("tiny")) return "tiny";
    if (n.contains("meet")) return "meet";
    return {};
}

var ObsbotLink::view() const {
    std::lock_guard<std::mutex> l(m);
    var o = obj();
    put(o, "enabled", enabled);
    put(o, "port", port);
    put(o, "connected", connected);
    put(o, "status", status);
    put(o, "sleeping", sleeping);
    juce::Array<var> s;
    for (auto& n : slots) s.add(n);
    put(o, "slots", s);
    var modes = obj();
    for (auto& [cam, mode] : lastMode) if (cam.isNotEmpty()) modes.getDynamicObject()->setProperty(juce::Identifier(cam), mode);
    put(o, "modes", modes);
    return o;
}

var ObsbotLink::settings(const var& r) {
    auto fail = [](const String& e) { var o = obj(); put(o, "ok", false); put(o, "error", e); return o; };
    {
        std::lock_guard<std::mutex> l(m);
        if (r.hasProperty("port")) {
            const int p = int(r["port"]);
            if (p < 1024 || p > 65535) return fail("Use the port shown in OBSBOT Center (usually 16284)");
            port = p;
        }
        if (r.hasProperty("enabled")) enabled = bool(r["enabled"]);
        status = enabled ? "Looking for OBSBOT Center" : "Off";
        connected = false;
        save();
    }
    cv.notify_all();
    if (changed) changed();
    var o = view();
    put(o, "ok", true);
    return o;
}

var ObsbotLink::run(const String& camera, const String& what, int value) {
    auto fail = [](const String& e) { var o = obj(); put(o, "ok", false); put(o, "error", e); return o; };
    static const juce::StringArray kWhat{"aimode", "track", "style", "framing", "sleep"};
    if (!kWhat.contains(what)) return fail("Unknown OBSBOT action");
    const String fam = family(camera);
    if (fam.isEmpty()) return fail("That isn't an OBSBOT camera Jimmy Mixer knows");
    if ((what == "aimode" || what == "track" || what == "style") && fam != "tiny") return fail("AI tracking is on the Tiny series");
    if (what == "framing" && fam != "meet") return fail("Auto framing is on the Meet series");
    const int lim = what == "aimode" ? 7 : what == "style" || what == "framing" ? 2 : 1;
    if (value < -1 || value > lim) return fail("That value isn't one OBSBOT Center takes");
    {
        std::lock_guard<std::mutex> l(m);
        if (!enabled) return fail("OBSBOT extras are off");
        if (jobs.size() >= 20) jobs.pop_front();
        jobs.push_back({camera, what, value});
    }
    cv.notify_all();
    var o = obj();
    put(o, "ok", true);
    return o;
}

bool ObsbotLink::waitConnected(int ms) {
    for (int i = 0; i < ms / 20; ++i) {
        { std::lock_guard<std::mutex> l(m); if (connected) return true; }
        juce::Thread::sleep(20);
    }
    return false;
}

int ObsbotLink::slotFor(const String& name) const {
    auto norm = [](String s) { return s.toLowerCase().replace("obsbot", "").replace("streamcamera", "").replace("camera", "").trim(); };
    const String want = norm(name);
    int only = -1, count = 0;
    for (int i = 0; i < slots.size(); ++i) {
        const String have = norm(slots[i]);
        if (have.isEmpty()) continue;
        ++count;
        only = i;
        if (want.contains(have) || have.contains(want)) return i;
    }
    return count == 1 ? only : -1;
}

void ObsbotLink::send(juce::DatagramSocket& s, int p, const String& address, const std::vector<oscmsg::Arg>& args) {
    const auto pkt = oscmsg::encode(address, args);
    s.write("127.0.0.1", p, pkt.getData(), int(pkt.getSize()));
}

bool ObsbotLink::ask(juce::DatagramSocket& s, int p) {
    send(s, p, kGetInfo, {0});
    const auto until = juce::Time::getMillisecondCounter() + 800;
    while (juce::Time::getMillisecondCounter() < until) {
        if (s.waitUntilReady(true, 100) != 1) continue;
        char buf[4096];
        String from;
        int fromPort = 0;
        const int n = s.read(buf, sizeof(buf), false, from, fromPort);
        if (n <= 0 || from != "127.0.0.1") continue; // only this PC
        String address;
        std::vector<oscmsg::Arg> args;
        if (!oscmsg::decode(buf, size_t(n), address, args) || address != kInfo) continue;
        std::lock_guard<std::mutex> l(m);
        for (int i = 0; i < 4; ++i) {
            const size_t at = size_t(i * 2 + 1);
            const bool on = at - 1 < args.size() && std::holds_alternative<int>(args[at - 1]) && std::get<int>(args[at - 1]) == 1;
            slots.set(i, on && at < args.size() && std::holds_alternative<String>(args[at]) ? std::get<String>(args[at]).substring(0, 60) : String());
        }
        if (args.size() > 8 && std::holds_alternative<int>(args[8])) selected = std::get<int>(args[8]);
        if (args.size() > 9 && std::holds_alternative<int>(args[9])) sleeping = std::get<int>(args[9]) == 0;
        connected = true;
        status = "Connected to OBSBOT Center";
        return true;
    }
    return false;
}

void ObsbotLink::worker() {
    std::unique_ptr<juce::DatagramSocket> sock;
    uint32_t lastAsk = 0;
    while (true) {
        Job job;
        bool haveJob = false;
        int p = 0;
        {
            std::unique_lock<std::mutex> l(m);
            cv.wait_for(l, std::chrono::milliseconds(500), [this] { return quit || (enabled && !jobs.empty()); });
            if (quit) return;
            if (!enabled) { sock.reset(); continue; }
            p = port;
            if (!jobs.empty()) { job = jobs.front(); jobs.pop_front(); haveJob = true; }
        }
        if (!sock) {
            sock = std::make_unique<juce::DatagramSocket>(false);
            if (!sock->bindToPort(0, "127.0.0.1")) { sock.reset(); continue; }
        }
        const uint32_t now = juce::Time::getMillisecondCounter();
        if (haveJob || now - lastAsk > 5000) {
            lastAsk = now;
            if (!ask(*sock, p)) {
                std::lock_guard<std::mutex> l(m);
                const bool was = connected;
                connected = false;
                status = "Waiting for OBSBOT Center (open it, then Settings > OSC: on, port " + String(p) + ")";
                if (was && changed) changed();
                continue; // the job is dropped: nothing to send it to
            }
            if (changed) changed();
        }
        if (!haveJob) continue;
        int slot, sel;
        {
            std::lock_guard<std::mutex> l(m);
            slot = slotFor(job.camera);
            sel = selected;
        }
        if (slot < 0) {
            std::lock_guard<std::mutex> l(m);
            status = "OBSBOT Center doesn't list " + job.camera;
            if (changed) changed();
            continue;
        }
        if (slot != sel) { // commands go to the camera selected in OBSBOT Center
            send(*sock, p, "/OBSBOT/WebCam/General/SelectDevice", {slot});
            { std::lock_guard<std::mutex> l(m); selected = slot; }
            juce::Thread::sleep(200);
        }
        int v = job.value;
        if (job.what == "aimode" || job.what == "track") {
            std::lock_guard<std::mutex> l(m);
            int& last = lastMode[job.camera];        // the tracking mode last picked (what "on" goes back to)
            int& now = lastMode[job.camera + "#on"]; // what's on now (0 = no tracking)
            const int back = last > 0 ? last : 1;
            if (job.what == "track") v = v == 0 ? 0 : v == 1 ? back : (now > 0 ? 0 : back); // -1 toggles
            if (v > 0) last = v;
            now = v;
        }
        if (job.what == "aimode" || job.what == "track") send(*sock, p, "/OBSBOT/WebCam/Tiny/SetAiMode", {v});
        else if (job.what == "style") send(*sock, p, "/OBSBOT/WebCam/Tiny/SetTrackingMode", {v});
        else if (job.what == "framing") send(*sock, p, "/OBSBOT/WebCam/Meet/SetAutoFraming", {v});
        else if (job.what == "sleep") {
            bool sleepNow;
            { std::lock_guard<std::mutex> l(m); sleepNow = v == -1 ? !sleeping : v == 1; sleeping = sleepNow; }
            send(*sock, p, "/OBSBOT/WebCam/General/WakeSleep", {sleepNow ? 0 : 1});
        }
        if (changed) changed();
    }
}

} // namespace jm::cams
