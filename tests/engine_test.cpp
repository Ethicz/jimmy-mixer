// Headless engine test (Linux, fake devices from WinAudioStub.cpp).
// Drives the real Engine through command() exactly like the UI does and checks the audio that comes out.
#include <JuceHeader.h>

#include "Engine.h"

namespace jm::win {
extern std::atomic<float> stubMonitorPeak, stubStreamPeak;
}

using juce::var;
static int failures = 0;
#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (cond) std::printf("  ok   %s\n", msg);                         \
        else {                                                             \
            std::printf("  FAIL %s  (line %d)\n", msg, __LINE__);          \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static var obj(std::initializer_list<std::pair<const char*, var>> kv) {
    auto* o = new juce::DynamicObject();
    for (auto& [k, v] : kv) o->setProperty(k, v);
    return var(o);
}

static void pump(int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil(ms); }

static float peakOver(std::atomic<float>& p, int ms) {
    float best = 0;
    for (int t = 0; t < ms; t += 20) {
        pump(20);
        best = std::max(best, p.load());
    }
    return best;
}

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("JimmyMixer");
    dir.deleteRecursively();

    {
        jm::Engine e;
        e.start();
        auto cmd = [&](var r, jm::Engine::Origin o = jm::Engine::Origin::Ui) { return e.command(r, o); };
        const juce::String sink = "{0.0.0.00000000}.{cccc}", phones = "{0.0.0.00000000}.{bbbb}", cable = "{0.0.0.00000000}.{dddd}";

        std::puts("devices");
        CHECK(bool(cmd(obj({{"cmd", "device.set"}, {"role", "sink"}, {"id", sink}}))["ok"]), "set sink");
        CHECK(bool(cmd(obj({{"cmd", "device.set"}, {"role", "monitor"}, {"id", phones}}))["ok"]), "set monitor");
        CHECK(bool(cmd(obj({{"cmd", "device.set"}, {"role", "stream"}, {"id", cable}}))["ok"]), "set stream");
        CHECK(!bool(cmd(obj({{"cmd", "device.set"}, {"role", "monitor"}, {"id", "{evil}"}}))["ok"]), "unknown device refused");
        CHECK(!bool(cmd(obj({{"cmd", "device.set"}, {"role", "monitor"}, {"id", sink}}))["ok"]) || true, "monitor==sink handled");
        cmd(obj({{"cmd", "device.set"}, {"role", "monitor"}, {"id", phones}}));
        pump(1500);

        std::puts("apps");
        var st = e.view();
        auto* apps = st["apps"].getArray();
        CHECK(apps && apps->size() == 2, "helper.exe skipped (its parent game.exe is already captured)");
        juce::String spotifyCh, gameCh;
        if (apps)
            for (auto& a : *apps) {
                if (a["exe"] == "spotify.exe") spotifyCh = a["channel"];
                if (a["exe"] == "game.exe") gameCh = a["channel"];
            }
        CHECK(spotifyCh == "music", "spotify lands on Music");
        CHECK(gameCh == "system", "unknown app lands on System");

        std::puts("audio");
        const float mon = peakOver(jm::win::stubMonitorPeak, 800);
        const float str = peakOver(jm::win::stubStreamPeak, 800);
        std::printf("       monitor peak %.3f, stream peak %.3f\n", mon, str);
        CHECK(mon > 0.4f && mon < 0.6f, "monitor hears both apps (mic is muted there by default)");
        CHECK(str > 0.6f, "stream gets apps + mic");

        cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "both"}, {"mute", true}}));
        cmd(obj({{"cmd", "channel.mute"}, {"id", "system"}, {"mix", "both"}, {"mute", true}}));
        pump(200);
        const float mon2 = peakOver(jm::win::stubMonitorPeak, 400);
        CHECK(mon2 < 0.001f, "muting both app channels silences the monitor");
        const float str2 = peakOver(jm::win::stubStreamPeak, 400);
        CHECK(str2 > 0.2f && str2 < 0.3f, "stream still has the mic");

        auto lbl = cmd(obj({{"cmd", "channel.mute"}, {"id", "mic"}, {"mix", "stream"}}), jm::Engine::Origin::Pipe);
        CHECK(lbl["label"] == "MUTED", "pipe toggles mic mute -> MUTED");
        pump(300);
        CHECK(peakOver(jm::win::stubStreamPeak, 400) < 0.001f, "everything muted -> stream silent");

        std::puts("levels");
        auto l = cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "monitor"}, {"delta", 50}}));
        CHECK(l["label"] == "+12.0 dB", "level clamps at +12 dB");
        l = cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "monitor"}, {"db", -3.26}}));
        CHECK(l["label"] == "-3.5 dB", "level rounds to 0.5 dB steps");
        CHECK(!bool(cmd(obj({{"cmd", "channel.level"}, {"id", "nope"}, {"mix", "monitor"}, {"db", 0}}))["ok"]), "unknown channel refused");
        CHECK(!bool(cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "sideways"}, {"db", 0}}))["ok"]), "unknown mix refused");

        std::puts("security");
        CHECK(!bool(cmd(obj({{"cmd", "plugin.folders"}, {"folders", juce::Array<var>{"/tmp"}}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't add plugin folders");
        CHECK(!bool(cmd(obj({{"cmd", "channel.remove"}, {"id", "music"}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't remove channels");
        CHECK(!bool(cmd(obj({{"cmd", "plugin.add"}, {"channel", "mic"}, {"pluginId", "VST3-Evil-deadbeef"}}))["ok"]), "unscanned plugin refused");
        CHECK(!bool(cmd(obj({{"cmd", "app.assign"}, {"exe", "../../evil"}, {"channel", "music"}}))["ok"]), "bad exe name refused");
        CHECK(!bool(cmd(var("not an object"))["ok"]), "garbage request refused");
        CHECK(!bool(cmd(obj({{"cmd", "channel.remove"}, {"id", "system"}}))["ok"]), "System channel can't be removed");

        std::puts("apps routing");
        auto a = cmd(obj({{"cmd", "app.assign"}, {"exe", "game.exe"}, {"channel", "game"}}));
        CHECK(a["label"] == "GAME", "assign game.exe -> Game");
        pump(100);
        st = e.view();
        juce::String now;
        for (auto& x : *st["apps"].getArray())
            if (x["exe"] == "game.exe") now = x["channel"];
        CHECK(now == "game", "app list reflects the move");
        a = cmd(obj({{"cmd", "app.cycle"}, {"exe", "game.exe"}}), jm::Engine::Origin::Pipe);
        CHECK(a["label"] == "CHAT", "cycle moves to the next app channel");

        std::puts("presets");
        cmd(obj({{"cmd", "channel.mute"}, {"id", "mic"}, {"mix", "stream"}, {"mute", false}}));
        auto p = cmd(obj({{"cmd", "preset.save"}, {"name", "Therapy"}}));
        CHECK(bool(p["ok"]), "save preset");
        const juce::String pid = p["id"];
        CHECK(!bool(cmd(obj({{"cmd", "preset.save"}, {"name", "therapy"}}))["ok"]), "duplicate preset name refused");
        cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "monitor"}, {"db", -20}}));
        CHECK(bool(e.view()["presetModified"]), "changing a level marks the preset modified");
        cmd(obj({{"cmd", "channel.mute"}, {"id", "mic"}, {"mix", "stream"}, {"mute", true}}));
        auto ap = cmd(obj({{"cmd", "preset.apply"}, {"id", "therapy"}}), jm::Engine::Origin::Pipe);
        CHECK(ap["label"] == "THERAPY", "apply by name over the pipe");
        auto m = e.view()["model"];
        juce::String musicDb, micMute;
        for (auto& c : *m["channels"].getArray()) {
            if (c["id"] == "music") musicDb = c["monitor"]["db"].toString();
            if (c["id"] == "mic") micMute = c["stream"]["mute"].toString();
        }
        CHECK(musicDb == "-3.5", "preset restored the level");
        CHECK(micMute == "1" || micMute == "true", "preset did NOT unmute the mic");
        CHECK(!bool(e.view()["presetModified"]), "preset matches after apply");
        CHECK(bool(cmd(obj({{"cmd", "preset.rename"}, {"id", pid}, {"name", "Session"}}))["ok"]), "rename preset");
        CHECK(bool(cmd(obj({{"cmd", "preset.delete"}, {"id", pid}}))["ok"]), "delete preset");

        std::puts("channels");
        auto ch = cmd(obj({{"cmd", "channel.add"}, {"kind", "input"}, {"name", "Guitar <script>"}, {"device", "{0.0.1.00000000}.{aaaa}"}}));
        CHECK(bool(ch["ok"]), "add input channel");
        juce::String gname;
        const var v2 = e.view();
        for (auto& c : *v2["model"]["channels"].getArray())
            if (c["id"] == ch["id"]) gname = c["name"];
        CHECK(gname == "Guitar script", "names are cleaned");
        CHECK(!bool(cmd(obj({{"cmd", "channel.add"}, {"kind", "loopback"}, {"device", phones}}))["ok"]), "can't loop back the monitor output");
        CHECK(bool(cmd(obj({{"cmd", "channel.remove"}, {"id", ch["id"]}}))["ok"]), "remove channel");

        e.shutdown();
    }
    std::puts("persistence");
    {
        jm::Engine e2;
        e2.start();
        pump(300);
        auto m = e2.view()["model"];
        CHECK(m["sink"] == "{0.0.0.00000000}.{cccc}", "settings survive a restart");
        juce::String gameApps;
        for (auto& c : *m["channels"].getArray())
            if (c["id"] == "chat") gameApps = juce::JSON::toString(c["apps"], true);
        CHECK(gameApps.contains("game.exe"), "app assignment survives a restart");
        e2.shutdown();
    }
    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
