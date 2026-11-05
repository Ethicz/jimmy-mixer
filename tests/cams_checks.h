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
