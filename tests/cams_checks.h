// Cameras (engine/src/cams): a pretend PTZ webcam that forgets its settings when unplugged, like real ones do.
// Included by engine_test.cpp (uses its CHECK macro).
#pragma once

#include "cams/Cams.h"

namespace camcheck {
using namespace jm::cams;
using juce::String;
using juce::var;

struct FakeCams final : Backend {
    struct One {
        CamInfo info;
        std::map<String, Ctrl> ctrls;
        bool plugged = true;
    };
    std::vector<One> cams;
    std::vector<std::tuple<String, String, int, bool>> writes;
    static Ctrl c(const char* key, int mn, int mx, int def, bool canAuto) {
        Ctrl x;
        x.key = key; x.min = mn; x.max = mx; x.def = def; x.value = def; x.canAuto = canAuto; x.isAuto = canAuto;
        return x;
    }
    void factoryReset(One& o) { for (auto& [k, x] : o.ctrls) { x.value = x.def; x.isAuto = x.canAuto; } }
    FakeCams() {
        One ptz;
        ptz.info = {"\\\\?\\usb#vid_6e30&pid_fef3#tiny2lite", "OBSBOT Tiny 2 Lite StreamCamera"};
        for (auto x : {c("brightness", 0, 100, 50, false), c("contrast", 0, 100, 50, false), c("whitebalance", 2000, 10000, 5000, true),
                       c("focus", 0, 100, 40, true), c("exposure", -11, -2, -6, true), c("zoom", 100, 400, 100, false),
                       c("pan", -129, 129, 0, false), c("tilt", -59, 59, 0, false)})
            ptz.ctrls[x.key] = x;
        One flip;
        flip.info = {"\\\\?\\usb#vid_6e30&pid_fef8#meetflip", "OBSBOT Meet Flip"};
        for (auto x : {c("brightness", 0, 255, 128, false), c("zoom", 0, 100, 0, false)}) flip.ctrls[x.key] = x;
        cams = {ptz, flip};
    }
    One* get(const String& id) { for (auto& o : cams) if (o.info.id == id && o.plugged) return &o; return nullptr; }
    std::vector<CamInfo> list() override {
        std::vector<CamInfo> out;
        for (auto& o : cams) if (o.plugged) out.push_back(o.info);
        return out;
    }
    std::vector<Ctrl> read(const String& id) override {
        std::vector<Ctrl> out;
        if (auto* o = get(id)) for (auto& [k, x] : o->ctrls) out.push_back(x);
        return out;
    }
    bool write(const String& id, const String& key, int value, bool autoMode) override {
        auto* o = get(id);
        if (!o || !o->ctrls.count(key)) return false;
        writes.emplace_back(id, key, value, autoMode);
        o->ctrls[key].value = value;
        o->ctrls[key].isAuto = autoMode;
        return true;
    }
};

inline var jo(std::initializer_list<std::pair<const char*, var>> kv) {
    auto* o = new juce::DynamicObject();
    for (auto& [k, v] : kv) o->setProperty(k, v);
    return var(o);
}

/** A stand-in for OBSBOT Center's OSC server: answers GetDeviceInfo, writes down everything else. */
struct FakeCenter {
    juce::DatagramSocket sock{false};
    int port = 0;
    std::atomic<bool> quit{false};
    std::mutex m;
    juce::StringArray got;
    int sel = 0;
    std::thread th;
    FakeCenter() {
        for (int p = 46284; p < 46384 && !port; ++p)
            if (sock.bindToPort(p, "127.0.0.1")) port = p;
        th = std::thread([this] {
            while (!quit) {
                if (sock.waitUntilReady(true, 50) != 1) continue;
                char buf[2048];
                String from;
                int fromPort = 0;
                const int n = sock.read(buf, sizeof(buf), false, from, fromPort);
                String addr;
                std::vector<oscmsg::Arg> args;
                if (n <= 0 || !oscmsg::decode(buf, size_t(n), addr, args)) continue;
                if (addr == "/OBSBOT/WebCam/General/GetDeviceInfo") {
                    const auto reply = oscmsg::encode("/OBSBOT/WebCam/General/DeviceInfo",
                                                      {1, String("OBSBOT Tiny 2 Lite"), 1, String("OBSBOT Meet Flip"), 0, String(), 0, String(), sel, 1});
                    sock.write(from, fromPort, reply.getData(), int(reply.getSize()));
                    continue;
                }
                std::lock_guard<std::mutex> l(m);
                if (addr.endsWith("SelectDevice") && !args.empty() && std::holds_alternative<int>(args[0])) sel = std::get<int>(args[0]);
                got.add(addr + " " + String(args.empty() || !std::holds_alternative<int>(args[0]) ? -99 : std::get<int>(args[0])));
            }
        });
    }
    ~FakeCenter() { quit = true; if (th.joinable()) th.join(); }
    juce::StringArray seen() { std::lock_guard<std::mutex> l(m); return got; }
};

inline void runObsbot() {
    std::printf("\n== OBSBOT extras (through OBSBOT Center)\n");
    {
        const auto pkt = oscmsg::encode("/a/b", {7, String("hi"), -1});
        String addr;
        std::vector<oscmsg::Arg> args;
        CHECK(oscmsg::decode(pkt.getData(), pkt.getSize(), addr, args) && addr == "/a/b" && args.size() == 3 && std::get<int>(args[0]) == 7
                  && std::get<String>(args[1]) == "hi" && std::get<int>(args[2]) == -1,
              "OSC messages read back");
        CHECK(pkt.getSize() % 4 == 0, "...padded to 4 bytes");
        const char junk[] = "/x\0\0,iii\0\0\0\0\0";
        CHECK(!oscmsg::decode(junk, sizeof(junk) - 1, addr, args), "a message cut short is refused");
    }
    CHECK(ObsbotLink::family("OBSBOT Tiny 2 Lite StreamCamera") == "tiny" && ObsbotLink::family("OBSBOT Meet Flip") == "meet" && ObsbotLink::family("Logitech C920").isEmpty(),
          "OBSBOT cameras are told apart by name");
    const juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("jm-obsbot-test");
    tmp.deleteRecursively();
    FakeCenter center;
    CHECK(center.port > 0, "pretend OBSBOT Center is listening");
    ObsbotLink link(tmp, nullptr);
    CHECK(!bool(link.run("OBSBOT Tiny 2 Lite StreamCamera", "track", -1)["ok"]), "OBSBOT extras start switched off");
    link.settings(jo({{"enabled", true}, {"port", center.port}}));
    CHECK(link.waitConnected(3000) && link.view()["slots"][1] == "OBSBOT Meet Flip", "switching on finds OBSBOT Center and its cameras");
    CHECK(!bool(link.run("OBSBOT Tiny 2 Lite StreamCamera", "framing", 1)["ok"]) && !bool(link.run("OBSBOT Meet Flip", "track", 1)["ok"]),
          "each camera only gets the extras its series has");
    CHECK(!bool(link.run("OBSBOT Tiny 2 Lite StreamCamera", "aimode", 12)["ok"]) && !bool(link.run("Logitech C920", "sleep", 1)["ok"]), "out-of-range values and other cameras are refused");
    link.run("OBSBOT Tiny 2 Lite StreamCamera", "track", -1);
    link.run("OBSBOT Tiny 2 Lite StreamCamera", "aimode", 3);
    link.run("OBSBOT Tiny 2 Lite StreamCamera", "track", -1);
    link.run("OBSBOT Tiny 2 Lite StreamCamera", "track", -1);
    link.run("OBSBOT Meet Flip", "framing", 2);
    link.run("OBSBOT Meet Flip", "sleep", 1);
    juce::StringArray seen;
    for (int i = 0; i < 100 && (seen = center.seen()).size() < 7; ++i) juce::Thread::sleep(50);
    CHECK(seen.size() >= 7 && seen[0] == "/OBSBOT/WebCam/Tiny/SetAiMode 1", "a tracking key switches tracking on");
    CHECK(seen.size() >= 7 && seen[1] == "/OBSBOT/WebCam/Tiny/SetAiMode 3" && seen[2] == "/OBSBOT/WebCam/Tiny/SetAiMode 0" && seen[3] == "/OBSBOT/WebCam/Tiny/SetAiMode 3",
          "...off again, and back on in the last mode picked");
    CHECK(seen.size() >= 7 && seen[4] == "/OBSBOT/WebCam/General/SelectDevice 1" && seen[5] == "/OBSBOT/WebCam/Meet/SetAutoFraming 2",
          "the Meet Flip is picked in OBSBOT Center before its auto framing is set");
    CHECK(seen.size() >= 7 && seen[6] == "/OBSBOT/WebCam/General/WakeSleep 0", "sleep sends the camera to sleep");
    link.settings(jo({{"enabled", false}}));
    tmp.deleteRecursively();
}

inline void run() {
    std::printf("\n== Cameras\n");
    const juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("jm-cams-test");
    tmp.deleteRecursively();
    auto* fake = new FakeCams();
    const String tiny = fake->cams[0].info.id, flip = fake->cams[1].info.id;
    {
        CamManager cm(tmp, nullptr, std::unique_ptr<Backend>(fake), false);
        auto ctrlOf = [&](const String& id, const String& key) {
            const var v = cm.view();
            for (auto& c : *v["cams"].getArray())
                if (c["id"].toString() == id)
                    for (auto& x : *c["ctrls"].getArray())
                        if (x["key"].toString() == key) return x;
            return var();
        };
        CHECK(!bool(cm.view()["enabled"]), "camera control starts switched off");
        cm.workOnce();
        CHECK(cm.view()["cams"].size() == 0, "...and doesn't look for cameras while off");
        cm.command("cams.enable", jo({{"on", true}}));
        cm.workOnce();
        CHECK(cm.view()["cams"].size() == 2, "switching on lists every webcam");
        CHECK(!bool(cm.command("cams.set", jo({{"id", tiny}, {"key", "brightness"}, {"value", 70}}))["ok"]), "an unticked camera is never changed");
        cm.command("cams.cam", jo({{"id", tiny}, {"on", true}}));
        cm.workOnce();
        CHECK(int(ctrlOf(tiny, "brightness")["value"]) == 50 && bool(ctrlOf(tiny, "focus")["canAuto"]) && !ctrlOf(tiny, "roll").isObject(),
              "ticking a camera reads the settings it has (and only those)");

        cm.command("cams.set", jo({{"id", tiny}, {"key", "brightness"}, {"value", 70}}));
        cm.command("cams.set", jo({{"id", tiny}, {"key", "focus"}, {"value", 55}, {"auto", false}}));
        cm.command("cams.set", jo({{"id", tiny}, {"key", "contrast"}, {"value", 9000}}));
        cm.workOnce();
        CHECK(fake->cams[0].ctrls["brightness"].value == 70 && fake->cams[0].ctrls["focus"].value == 55 && !fake->cams[0].ctrls["focus"].isAuto,
              "picture settings are sent, with manual focus");
        CHECK(fake->cams[0].ctrls["contrast"].value == 100, "values stay in the camera's range");
        CHECK(!bool(cm.command("cams.set", jo({{"id", flip}, {"key", "focus"}, {"value", 5}}))["ok"]), "a setting the camera doesn't have is refused");

        const var saved = cm.command("cams.look.save", jo({{"id", tiny}, {"name", "Desk"}}));
        CHECK(bool(saved["ok"]), "the current picture can be saved as a look");
        cm.command("cams.keep", jo({{"id", tiny}, {"look", saved["look"]}}));
        cm.command("cams.set", jo({{"id", tiny}, {"key", "zoom"}, {"value", 250}}));
        cm.command("cams.set", jo({{"id", tiny}, {"key", "pan"}, {"value", 40}}));
        cm.workOnce();
        const var pos = cm.command("cams.pos.save", jo({{"id", tiny}, {"name", "Whiteboard"}}));
        CHECK(bool(pos["ok"]) && !bool(cm.command("cams.pos.save", jo({{"id", tiny}, {"name", ""}}))["ok"]), "a pan / tilt / zoom position can be saved (with a name)");
        cm.command("cams.home", jo({{"id", tiny}}));
        cm.workOnce();
        CHECK(fake->cams[0].ctrls["pan"].value == 0 && fake->cams[0].ctrls["zoom"].value == 100, "home centres the camera and zooms all the way out");
        cm.command("cams.pos.go", jo({{"id", tiny}, {"pos", pos["pos"]}}));
        cm.workOnce();
        CHECK(fake->cams[0].ctrls["pan"].value == 40 && fake->cams[0].ctrls["zoom"].value == 250, "going to a saved position moves it back");
        cm.command("cams.step", jo({{"id", tiny}, {"key", "zoom"}, {"delta", 2}}));
        cm.workOnce();
        CHECK(fake->cams[0].ctrls["zoom"].value == 262, "a dial click zooms by a fiftieth of the range");

        // Unplug: the camera forgets everything. Plug back in: the kept look comes back by itself.
        fake->cams[0].plugged = false;
        juce::Thread::sleep(3100);
        cm.workOnce();
        CHECK(!bool(cm.view()["cams"][0]["present"]) && bool(cm.view()["cams"][1]["present"]), "an unplugged camera is shown as missing");
        fake->factoryReset(fake->cams[0]);
        fake->cams[0].plugged = true;
        juce::Thread::sleep(3100);
        cm.workOnce(); // sees it again, asks for its settings
        cm.workOnce(); // reads them, puts the kept look back
        cm.workOnce(); // sends it
        CHECK(fake->cams[0].ctrls["brightness"].value == 70 && fake->cams[0].ctrls["focus"].value == 55 && !fake->cams[0].ctrls["focus"].isAuto,
              "a kept look goes back on by itself when the camera is plugged back in");
        CHECK(fake->cams[0].ctrls["pan"].value == 0, "...without moving it (looks are picture only)");

        cm.command("cams.reset", jo({{"id", tiny}}));
        cm.workOnce();
        CHECK(fake->cams[0].ctrls["brightness"].value == 50 && fake->cams[0].ctrls["focus"].isAuto, "reset puts the camera's own defaults back, automatic where it can be");
        cm.command("cams.look.apply", jo({{"id", tiny}, {"look", saved["look"]}}));
        cm.workOnce();
        CHECK(fake->cams[0].ctrls["brightness"].value == 70, "applying a look");
        const var st = cm.state();
        CHECK(st.size() == 1 && st[0]["looks"][0]["name"] == "Desk" && int(st[0]["ctrls"]["zoom"]["v"]) >= 100, "deck keys see ticked cameras, their looks and settings");
    }
    {
        CamManager again(tmp, nullptr, std::make_unique<FakeCams>(), false);
        const var v = again.view();
        CHECK(bool(v["enabled"]) && v["cams"].size() == 1 && bool(v["cams"][0]["ticked"]) && v["cams"][0]["looks"].size() == 1 && v["cams"][0]["positions"].size() == 1,
              "ticked cameras, looks and positions are remembered");
    }
    tmp.deleteRecursively();
}
} // namespace camcheck
