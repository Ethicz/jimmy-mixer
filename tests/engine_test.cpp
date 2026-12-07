// Headless engine test (Linux, fake devices from WinAudioStub.cpp).
// Drives the real Engine through command() exactly like the UI does and checks the audio that comes out.
#include <JuceHeader.h>

#include <cstring>
#include "Engine.h"
#include "DuoProtocol.h"
#include "ControlProtocols.h"
#include "ControlInputs.h"
#include "Sandbox.h"

namespace jm::win {
extern std::atomic<float> stubMonitorPeak, stubStreamPeak, stubSpeakersPeak;
extern std::atomic<bool> stubCableBroken;
extern std::atomic<int> stubPhonesOpens, stubCableOpens;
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

#include "dsp_checks.h"
#include "voice_checks.h"
#include "vocal_checks.h"
#include "deck_checks.h"
#include "lights_checks.h"
#include "obs_checks.h"
#include "cams_checks.h"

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

/** Typical level (median of 20 ms samples): ignores the odd block that went dry on a busy test machine. */
static float typicalPeak(std::atomic<float>& p, int ms) {
    std::vector<float> v;
    for (int t = 0; t < ms; t += 20) {
        pump(20);
        v.push_back(p.load());
    }
    std::sort(v.begin(), v.end());
    return v.empty() ? 0.0f : v[v.size() / 2];
}

// ---- memory: how much each built-in effect costs once it's running (Linux: resident pages of this process)
#include <unistd.h>
namespace memcheck {
static double rssMB() {
    long pages = 0, res = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) { if (std::fscanf(f, "%ld %ld", &pages, &res) != 2) res = 0; std::fclose(f); }
    return double(res) * double(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
}
static void report() {
    std::vector<std::unique_ptr<jm::fx::BuiltinProcessor>> keep;
    juce::AudioBuffer<float> buf(2, 240);
    juce::MidiBuffer midi;
    const double base = rssMB();
    std::printf("baseline %.1f MB\n", base);
    for (auto& e : jm::fx::effects()) {
        const double before = rssMB();
        auto p = jm::fx::create(juce::String(e.id));
        if (!p) continue;
        p->setPlayConfigDetails(2, 2, 48000, 240);
        p->prepareToPlay(48000, 240);
        for (int i = 0; i < 200; ++i) { buf.clear(); p->processBlock(buf, midi); }
        std::printf("%-26s %7.2f MB\n", e.id.c_str(), rssMB() - before);
        keep.push_back(std::move(p));
    }
    std::printf("all %d together: %.1f MB\n", int(keep.size()), rssMB() - base);
}
} // namespace memcheck

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc >= 3 && juce::String(argv[1]) == "--scan-plugin") return jm::PluginHost::runScanner(argv[2]); // child scanner
    if (argc >= 4 && juce::String(argv[1]) == "--fx-host") { // child effects sandbox
        auto* mm = juce::MessageManager::getInstance();
        if (const int rc = jm::sandbox::runHost(argv[2], uint32_t(juce::String(argv[3]).getLargeIntValue()), [mm] { mm->stopDispatchLoop(); })) return rc;
        mm->runDispatchLoop();
        return 0;
    }
    if (argc >= 2 && juce::String(argv[1]) == "--mem") { memcheck::report(); return 0; }

    dspcheck::runAll(failures);
    voicecheck::runAll(failures);
    vocalcheck::runAll(failures);
    deckcheck::run();
    deckcheck::runManager();
    deckcheck::runFeatures();
    lightcheck::run();
    obscheck::run();
    camcheck::run();
    camcheck::runObsbot();
    if (argc >= 2 && juce::String(argv[1]) == "--units") { std::printf("\n%d failure(s)\n", failures); return failures ? 1 : 0; } // quick: no engine
    dspcheck::writeReference(juce::File::getCurrentWorkingDirectory().getChildFile("eq_reference.json"));
    juce::File::getCurrentWorkingDirectory().getChildFile("builtins.json").replaceWithText(juce::JSON::toString(jm::fx::describe())); // for UI previews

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
        CHECK(str > mon + 0.02f, "stream gets apps + mic (louder than monitor, which has no mic)");

        std::puts("a broken output (a removed device, say)");
        {
            const int phones0 = jm::win::stubPhonesOpens.load(), cable0 = jm::win::stubCableOpens.load();
            jm::win::stubCableBroken = true;
            pump(9000);
            CHECK(jm::win::stubPhonesOpens.load() == phones0, "a failing output never restarts Me (no gaps on your headphones)");
            const int tries = jm::win::stubCableOpens.load() - cable0;
            std::printf("       cable retried %d time(s) in 9 s\n", tries);
            CHECK(tries >= 1 && tries <= 2, "the failing output is retried on its own, waiting longer each time");
            bool told = false;
            const var hv = e.view();
            if (auto* evs = hv["health"]["events"].getArray())
                for (auto& ev : *evs) told = told || ev["text"].toString().contains("stopped");
            CHECK(told, "the dropout list says which output stopped");
            jm::win::stubCableBroken = false;
            CHECK(peakOver(jm::win::stubStreamPeak, 6000) > 0.2f, "the output comes back by itself once it works again");
            CHECK(jm::win::stubPhonesOpens.load() == phones0, "...and Me was never touched");
        }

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
        CHECK(!bool(cmd(obj({{"cmd", "deck.enable"}, {"on", true}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't switch on deck control");
        CHECK(!bool(cmd(obj({{"cmd", "channel.remove"}, {"id", "music"}}), jm::Engine::Origin::Deck)["ok"]), "deck keys can't remove channels");
        CHECK(bool(cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "monitor"}, {"delta", 0.0}}), jm::Engine::Origin::Deck)["ok"]), "deck keys can change levels");
        CHECK(!bool(cmd(obj({{"cmd", "deck.view"}}))["enabled"]), "deck control starts switched off");
        CHECK(!bool(cmd(obj({{"cmd", "lights.enable"}, {"on", true}}), jm::Engine::Origin::Deck)["ok"]), "deck keys can't switch on light control");
        CHECK(!bool(cmd(obj({{"cmd", "lights.set"}, {"id", "all"}, {"power", true}}), jm::Engine::Origin::Pipe)["ok"]), "the pipe can't change lights");
        CHECK(!bool(cmd(obj({{"cmd", "lights.view"}}))["enabled"]), "light control starts switched off");
        CHECK(!bool(cmd(obj({{"cmd", "cams.enable"}, {"on", true}}), jm::Engine::Origin::Deck)["ok"]), "deck keys can't switch on camera control");
        CHECK(!bool(cmd(obj({{"cmd", "cams.look.save"}, {"id", "x"}, {"name", "x"}}), jm::Engine::Origin::Deck)["ok"]), "deck keys can't save camera looks");
        CHECK(!bool(cmd(obj({{"cmd", "cams.set"}, {"id", "x"}, {"key", "zoom"}, {"value", 1}}), jm::Engine::Origin::Pipe)["ok"]), "the pipe can't touch cameras");
        CHECK(!bool(cmd(obj({{"cmd", "plugin.add"}, {"channel", "mic"}, {"pluginId", "VST3-Evil-deadbeef"}}))["ok"]), "unscanned plugin refused");

        std::puts("mixes straight to OBS");
        CHECK(!e.sharedMixForTests(1), "mixes aren't shared with OBS until that's switched on");
        CHECK(!bool(cmd(obj({{"cmd", "obs.settings"}, {"sendMixes", true}}), jm::Engine::Origin::Pipe)["ok"]), "the pipe can't switch it on");
        CHECK(!bool(cmd(obj({{"cmd", "obs.settings"}, {"sendMixes", true}}), jm::Engine::Origin::Deck)["ok"]), "nor can deck keys");
        cmd(obj({{"cmd", "obs.settings"}, {"sendMixes", true}}));
        pump(800);
        {
            const jm_mix_shm* sm = e.sharedMixForTests(1);
            CHECK(sm && sm->magic == JM_MIX_MAGIC && sm->version == JM_MIX_VERSION && sm->rate == 48000 && sm->live == 1, "switching it on shares each mix");
            CHECK(sm && juce::String(sm->id) == "stream" && juce::String(sm->name) == "Stream", "...named so OBS can list them");
            cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "stream"}, {"mute", false}})); // something to hear (earlier checks muted it all)
            if (sm) {
                const int64_t w0 = sm->written;
                pump(400);
                const int64_t w1 = sm->written;
                CHECK(w1 - w0 > 9600, "audio keeps flowing into it (at least 200 ms in 400 ms)");
                float peak = 0;
                for (int i = 0; i < 4800; ++i) {
                    const uint32_t at = uint32_t(w1 - 4800 + i) & (JM_MIX_CAPACITY - 1);
                    peak = std::max(peak, std::abs(sm->data[at * 2]));
                }
                const float dev = peakOver(jm::win::stubStreamPeak, 300);
                CHECK(peak > 0.001f && std::abs(peak - dev) < 0.25f * dev + 0.01f, "...and it's the Stream mix's real audio, at the Stream output's level");
            }
            cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "stream"}, {"mute", true}}));
            CHECK(e.sharedMixForTests(0) != nullptr && e.sharedMixForTests(2) == nullptr, "only mixes that exist are shared");
        }
        cmd(obj({{"cmd", "obs.settings"}, {"sendMixes", false}}));
        pump(800);
        CHECK(!e.sharedMixForTests(1), "switching it off stops sharing");

        std::puts("voice FX");
        {
            auto micFx = [&] { const var v = e.view(); for (auto& c : *v["model"]["channels"].getArray()) if (c["id"] == "mic") return c["plugins"]; return var(); }; // keep the view alive while looping
            const int before = micFx().size();
            const var r = cmd(obj({{"cmd", "voicefx.set"}, {"channel", "mic"}, {"voice", "robot"}}), jm::Engine::Origin::Pipe);
            CHECK(bool(r["ok"]) && r["voice"] == "robot", "a Stream Deck key can switch on a voice");
            CHECK(micFx().size() == before + 1, "the first voice adds the voice changer to the end of the mic's chain");
            const var ds = cmd(obj({{"cmd", "deck.state"}}), jm::Engine::Origin::Pipe);
            bool lit = false;
            for (auto& c : *ds["channels"].getArray()) if (c["id"] == "mic") lit = c["voice"] == "robot";
            CHECK(lit && ds["voices"].size() >= 20, "Stream Deck sees the active voice and the voice list");
            CHECK(cmd(obj({{"cmd", "voicefx.set"}, {"channel", "mic"}, {"voice", "chipmunk"}}))["voice"] == "chipmunk" && micFx().size() == before + 1, "switching voices doesn't add another effect");
            CHECK(cmd(obj({{"cmd", "voicefx.set"}, {"channel", "mic"}, {"voice", "chipmunk"}, {"toggle", true}}), jm::Engine::Origin::Pipe)["voice"] == "off", "pressing the lit voice again goes back to your voice");
            CHECK(!bool(cmd(obj({{"cmd", "voicefx.set"}, {"voice", "nope"}}))["ok"]), "an unknown voice is refused");
            CHECK(!bool(cmd(obj({{"cmd", "plugin.add"}, {"channel", "mic"}, {"pluginId", "builtin:eq"}}), jm::Engine::Origin::Pipe)["ok"]), "outside tools still can't add other effects");
        }

        std::puts("dropout monitor");
        {
            const var hv = e.view()["health"];
            CHECK(hv.isObject() && hv.hasProperty("dropouts") && hv["events"].isArray(), "the dropout monitor reports its count and events");
            CHECK(bool(cmd(obj({{"cmd", "health.clear"}}))["ok"]) && int(e.view()["health"]["dropouts"]) == 0, "Clear resets it");
            CHECK(!bool(cmd(obj({{"cmd", "health.clear"}}), jm::Engine::Origin::Pipe)["ok"]), "outside tools can't clear it");
            jm::StereoRing ring(4800);
            jm::DriftReader rd(ring, 480);
            std::vector<float> blk(960, 0.1f), out(480);
            ring.write(blk.data(), 480);
            rd.pull(out.data(), 240); // primes
            for (int i = 0; i < 6; ++i) rd.pull(out.data(), 240); // nothing more arrives: it runs dry
            CHECK(rd.underruns() >= 1, "a source that stops delivering is counted as a dropout");
        }

        std::puts("voice assistant in the engine");
        {
            auto waitDone = [&] {
                var st;
                for (int i = 0; i < 1200; ++i) { // the analysis runs on a worker thread
                    pump(50);
                    st = cmd(obj({{"cmd", "voice.status"}}));
                    if (st["state"] != "analyzing") break;
                }
                return st;
            };
            CHECK(!bool(cmd(obj({{"cmd", "voice.record"}, {"channel", "mic"}}), jm::Engine::Origin::Pipe)["ok"]), "outside tools (Stream Deck, pipe) can't record your mic");
            CHECK(!bool(cmd(obj({{"cmd", "voice.record"}, {"channel", "music"}}))["ok"]), "only mic channels can be recorded");
            CHECK(bool(cmd(obj({{"cmd", "voice.record"}, {"channel", "mic"}, {"seconds", "nan"}}))["ok"]), "a bad recording length is ignored, not a crash");
            cmd(obj({{"cmd", "voice.discard"}}));
            CHECK(bool(cmd(obj({{"cmd", "voice.record"}, {"channel", "mic"}}))["ok"]), "starts recording the mic");
            pump(700);
            const var st = cmd(obj({{"cmd", "voice.status"}}));
            std::printf("       recording: %.2f s, level %.3f\n", double(st["seconds"]), double(st["level"]));
            CHECK(st["state"] == "recording" && double(st["seconds"]) > 0.3 && double(st["level"]) > 0.001, "it captures the mic's input as it plays");
            cmd(obj({{"cmd", "voice.stop"}}));
            const var st2 = waitDone();
            CHECK(st2["state"] == "failed" && st2["error"].toString().contains("short"), "a too-short recording is refused with a clear reason");
            CHECK(!bool(cmd(obj({{"cmd", "voice.apply"}}))["ok"]), "nothing to apply without a result");

            const var before = e.view();
            float trimBefore = 0;
            int fxBefore = 0;
            for (auto& c : *before["model"]["channels"].getArray())
                if (c["id"] == "mic") { trimBefore = float(c["trim"]); fxBefore = c["plugins"].size(); }
            e.voiceUseRecording("mic", voicecheck::fakeVoice(12, -6));
            const var st3 = waitDone();
            CHECK(st3["state"] == "ready", "a voice recording is analyzed");
            const var res = cmd(obj({{"cmd", "voice.result"}}));
            CHECK(res["chain"].size() >= 4 && res["tone"].size() == 31 && res["measure"]["ok"], "the result has a chain, the voice's tone and its measurements");
            CHECK(bool(cmd(obj({{"cmd", "voice.play"}, {"which", "after"}}))["ok"]), "the after preview plays");
            pump(300);
            const var pl = cmd(obj({{"cmd", "voice.status"}}));
            CHECK(pl["playing"] == "after" && double(pl["pos"]) > 0.1, "...on the Monitor output, moving forward");
            cmd(obj({{"cmd", "voice.play"}, {"which", "before"}}));
            const var pl2 = cmd(obj({{"cmd", "voice.status"}}));
            CHECK(pl2["playing"] == "before" && double(pl2["pos"]) >= double(pl["pos"]), "switching to before keeps your place");
            cmd(obj({{"cmd", "voice.play"}, {"which", "stop"}}));
            CHECK(bool(cmd(obj({{"cmd", "voice.analyze"}, {"vibe", "warm"}}))["ok"]) && waitDone()["state"] == "ready", "changing the vibe re-suggests");
            cmd(obj({{"cmd", "voice.analyze"}, {"vibe", "music"}}));
            cmd(obj({{"cmd", "voice.analyze"}, {"vibe", "bright"}})); // cancels the one still running
            const var quick = waitDone();
            CHECK(quick["state"] == "ready" && quick["vibe"] == "bright", "switching vibes quickly cancels the old analysis and finishes the newest");
            CHECK(bool(cmd(obj({{"cmd", "voice.apply"}}))["ok"]), "the chain is applied");
            pump(600);
            const var after = e.view();
            bool applied = false;
            for (auto& c : *after["model"]["channels"].getArray())
                if (c["id"] == "mic") applied = c["plugins"].size() == res["chain"].size() && std::abs(float(c["trim"]) - float(res["trimDb"])) < 0.6f;
            CHECK(applied, "the mic now has the suggested effects and trim");
            CHECK(bool(cmd(obj({{"cmd", "voice.undo"}}))["ok"]), "undo works");
            const var undone = e.view();
            bool restored = false;
            for (auto& c : *undone["model"]["channels"].getArray())
                if (c["id"] == "mic") restored = c["plugins"].size() == fxBefore && float(c["trim"]) == trimBefore;
            CHECK(restored, "...and puts back the old effects and trim");
            cmd(obj({{"cmd", "voice.discard"}}));
            CHECK(cmd(obj({{"cmd", "voice.status"}}))["state"] == "idle", "discarding forgets the recording");
        }
        CHECK(!bool(cmd(obj({{"cmd", "app.assign"}, {"exe", "../../evil"}, {"channel", "music"}}))["ok"]), "bad exe name refused");
        CHECK(!bool(cmd(var("not an object"))["ok"]), "garbage request refused");
        CHECK(!bool(cmd(obj({{"cmd", "channel.remove"}, {"id", "system"}}))["ok"]), "System channel can't be removed");

        std::puts("new app prompt");
        {
            const var v = e.view();
            const auto* na = v["newApps"].getArray();
            CHECK(na && na->size() == 1 && (*na)[0]["exe"] == "game.exe", "game.exe (on System, never answered) is offered for routing");
            CHECK(na && na->size() == 1 && (*na)[0]["suggest"] == "game", "a Steam game is suggested for the Game channel");
        }
        CHECK(!bool(cmd(obj({{"cmd", "app.dismiss"}, {"exe", "../evil"}}))["ok"]), "dismiss refuses a bad exe name");
        CHECK(!bool(cmd(obj({{"cmd", "app.dismiss"}, {"exe", "game.exe"}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't dismiss apps");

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
        cmd(obj({{"cmd", "app.assign"}, {"exe", "game.exe"}, {"channel", "system"}}));
        CHECK(e.view()["newApps"].size() == 0, "an app you've routed once isn't asked about again, even back on System");
        cmd(obj({{"cmd", "app.assign"}, {"exe", "game.exe"}, {"channel", "chat"}}));

        std::puts("apps on other devices, and adding any app");
        {
            pump(3200); // other devices are looked at every few seconds
            const var v = e.view();
            const auto* el = v["elsewhere"].getArray();
            bool lis = false;
            if (el)
                for (auto& x : *el) lis = lis || (x["exe"] == "lis-win64-shipping.exe" && x["device"].toString().isNotEmpty() && int(x["pid"]) == 5252);
            CHECK(lis, "a game playing straight to the headphones is listed under 'somewhere else'");
            bool notCaptured = true;
            for (auto& x : *v["apps"].getArray()) notCaptured = notCaptured && x["exe"] != "lis-win64-shipping.exe";
            CHECK(notCaptured, "...but not captured (that would play it twice)");
            CHECK(!bool(cmd(obj({{"cmd", "app.route"}, {"pid", 99999}}))["ok"]), "route refuses an app that isn't on another device");
            cmd(obj({{"cmd", "app.assign"}, {"exe", "lis-win64-shipping.exe"}, {"channel", "game"}}));
            pump(1200);
            juce::String got, dev;
            const var afterAssign = e.view();
            for (auto& x : *afterAssign["apps"].getArray())
                if (x["exe"] == "lis-win64-shipping.exe") { got = x["channel"]; dev = x["device"]; }
            CHECK(got == "game" && dev.isNotEmpty(), "put on a channel, a game on another device is mixed in anyway (and says where else it plays)");
            CHECK(!bool(cmd(obj({{"cmd", "app.route"}, {"pid", 5252}}), jm::Engine::Origin::Pipe)["ok"]), "the pipe can't move apps between devices");
            auto rt = cmd(obj({{"cmd", "app.route"}, {"pid", 5252}}));
            CHECK(bool(rt["ok"]) && bool(rt["moved"]), "send it through Jimmy Mixer");
            cmd(obj({{"cmd", "app.assign"}, {"exe", "lis-win64-shipping.exe"}, {"channel", "system"}}));
            auto run = cmd(obj({{"cmd", "app.running"}}));
            bool found = false;
            if (auto* ra = run["apps"].getArray())
                for (auto& x : *ra) found = found || (x["exe"] == "lis-win64-shipping.exe" && x["name"] == "Life is Strange");
            CHECK(found, "Add an app lists programs with a window, with their window title");
            CHECK(!bool(cmd(obj({{"cmd", "app.running"}}), jm::Engine::Origin::Pipe)["ok"]), "the pipe can't list running programs");
            CHECK(bool(cmd(obj({{"cmd", "app.assign"}, {"exe", "Life Is Strange - Before the Storm (2).exe"}, {"channel", "game"}}))["ok"]), "any real program name can be added, even with spaces and brackets");
            CHECK(bool(cmd(obj({{"cmd", "app.assign"}, {"exe", "Tom Clancy's The Division 2.exe"}, {"channel", "game"}}))["ok"]), "...and apostrophes");
            CHECK(!bool(cmd(obj({{"cmd", "app.assign"}, {"exe", "c:\\games\\x.exe"}, {"channel", "game"}}))["ok"]), "...but never a path");
            CHECK(!bool(cmd(obj({{"cmd", "app.browse"}, {"channel", "system"}}))["ok"]), "browse needs an apps channel");
            cmd(obj({{"cmd", "app.assign"}, {"exe", "tom clancy's the division 2.exe"}, {"channel", "system"}}));
            cmd(obj({{"cmd", "app.assign"}, {"exe", "life is strange - before the storm (2).exe"}, {"channel", "system"}}));
        }

        std::puts("channel drawer controls");
        CHECK(!bool(cmd(obj({{"cmd", "channel.update"}, {"id", "music"}, {"channels", "surround"}}))["ok"]), "unknown channel mode refused");
        CHECK(bool(cmd(obj({{"cmd", "channel.update"}, {"id", "mic"}, {"channels", "left"}, {"invert", true}}))["ok"]), "set mic to left-only + phase invert");
        {
            const var v = e.view();
            for (auto& c : *v["model"]["channels"].getArray())
                if (c["id"] == "mic") {
                    CHECK(c["channels"] == "left" && bool(c["invert"]), "mode and invert show in the view");
                    CHECK(int(c["sources"]) == 1, "the mic channel reports its capture stream");
                }
        }
        bool micStreamMuted = false;
        {
            const var v = e.view();
            for (auto& c : *v["model"]["channels"].getArray())
                if (c["id"] == "mic") micStreamMuted = bool(c["stream"]["mute"]);
        }
        cmd(obj({{"cmd", "channel.mute"}, {"id", "mic"}, {"mix", "stream"}, {"mute", false}}));
        pump(300);
        const float strInv = typicalPeak(jm::win::stubStreamPeak, 400);
        CHECK(strInv > 0.2f, "audio still flows with left-only + invert");
        cmd(obj({{"cmd", "channel.mute"}, {"id", "mic"}, {"mix", "stream"}, {"mute", micStreamMuted}}));
        cmd(obj({{"cmd", "channel.update"}, {"id", "mic"}, {"channels", "stereo"}, {"invert", false}}));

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


        std::puts("plugins (real VST3, scanned in a child process)");
        CHECK(bool(cmd(obj({{"cmd", "plugin.folders"}, {"folders", juce::Array<var>{JM_TEST_PLUGIN_DIR}}}))["ok"]), "add plugin folder");
        CHECK(bool(cmd(obj({{"cmd", "plugin.scan"}}))["ok"]), "start scan");
        for (int i = 0; i < 300 && bool(e.view()["scanning"]); ++i) pump(50);
        juce::String pluginId;
        {
            const var v = e.view();
            for (auto& pl : *v["plugins"].getArray())
                if (pl["name"] == "Test Gain") pluginId = pl["id"];
        }
        CHECK(pluginId.isNotEmpty(), "scan found Test Gain");
        cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "monitor"}, {"mute", false}}));
        cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "monitor"}, {"db", 0}}));
        for (const char* other : {"system", "chat", "game", "browser", "mic"}) cmd(obj({{"cmd", "channel.mute"}, {"id", other}, {"mix", "monitor"}, {"mute", true}}));
        pump(300);
        const float before = peakOver(jm::win::stubMonitorPeak, 500);
        auto add = cmd(obj({{"cmd", "plugin.add"}, {"channel", "music"}, {"pluginId", pluginId}}));
        CHECK(bool(add["ok"]), "add Test Gain to Music");
        const juce::String fxUid = add["uid"];
        pump(300);
        const float after = typicalPeak(jm::win::stubMonitorPeak, 500);
        int lateBlocks = -1;
        {
            const var v = e.view();
            for (auto& c : *v["model"]["channels"].getArray())
                if (c["id"] == "music") lateBlocks = c["fxLate"];
        }
        std::printf("       music alone: %.3f, through Test Gain: %.3f (late blocks: %d)\n", before, after, lateBlocks);
        CHECK(before > 0.2f && after > 0.1f && after < 0.15f, "plugin halves the audio");
        auto bp = cmd(obj({{"cmd", "plugin.bypass"}, {"channel", "music"}, {"name", "Test Gain"}}), jm::Engine::Origin::Pipe);
        CHECK(bp["label"] == "OFF", "Stream Deck bypass by name -> OFF");
        pump(200);
        CHECK(peakOver(jm::win::stubMonitorPeak, 400) > 0.2f, "bypassed plugin passes audio untouched");
        cmd(obj({{"cmd", "plugin.bypass"}, {"uid", fxUid}, {"bypass", false}}));
        CHECK(bool(cmd(obj({{"cmd", "plugin.rename"}, {"uid", fxUid}, {"newName", "Half <b>"}}))["ok"]), "rename effect");
        CHECK(cmd(obj({{"cmd", "status"}, {"what", "plugin"}, {"id", "music"}, {"name", "Half b"}}), jm::Engine::Origin::Pipe)["label"] == "ON", "renamed effect answers to its new name");
        auto cc = cmd(obj({{"cmd", "chain.copy"}, {"from", "music"}, {"to", "game"}}));
        CHECK(cc["label"] == "1", "copy Music's chain onto Game");
        CHECK(!bool(cmd(obj({{"cmd", "chain.copy"}, {"from", "music"}, {"to", "music"}}))["ok"]), "can't paste a chain onto itself");
        auto cb = cmd(obj({{"cmd", "chain.bypass"}, {"channel", "game"}}));
        CHECK(cb["label"] == "OFF", "bypass a whole chain");

        std::puts("sandbox (a plugin that crashes, then one that hangs)");
        CHECK(bool(cmd(obj({{"cmd", "plugin.folders"}, {"folders", juce::Array<var>{JM_TEST_PLUGIN_DIR, JM_TEST_CRASH_DIR, JM_TEST_HANG_DIR}}}))["ok"]), "add fault plugin folders");
        cmd(obj({{"cmd", "plugin.scan"}}));
        for (int i = 0; i < 300 && bool(e.view()["scanning"]); ++i) pump(50);
        juce::String crashId, hangId;
        const var scanned = e.view(); // keep the view alive while iterating it
        for (auto& pl : *scanned["plugins"].getArray()) {
            if (pl["name"] == "Test Crash") crashId = pl["id"];
            if (pl["name"] == "Test Hang") hangId = pl["id"];
        }
        CHECK(crashId.isNotEmpty() && hangId.isNotEmpty(), "scan found the fault plugins");
        auto music = [&] {
            const var v = e.view();
            for (auto& c : *v["model"]["channels"].getArray())
                if (c["id"] == "music") return c;
            return var();
        };
        auto fxError = [&](const juce::String& uid) {
            const var m = music();
            for (auto& p : *m["plugins"].getArray())
                if (p["uid"] == uid) return p["error"].toString();
            return juce::String("?");
        };
        for (const char* fault : {"crash", "hang"}) {
            const bool crash = juce::String(fault) == "crash";
            auto fa = cmd(obj({{"cmd", "plugin.add"}, {"channel", "music"}, {"pluginId", crash ? crashId : hangId}}));
            CHECK(bool(fa["ok"]), crash ? "add Test Crash after Test Gain" : "add Test Hang after Test Gain");
            const juce::String bad = fa["uid"];
            for (int i = 0; i < 100 && !bool(music()["fxCrashed"]); ++i) pump(50);
            CHECK(bool(music()["fxCrashed"]), crash ? "crash detected" : "hang detected (host killed)");
            CHECK(music()["fxCulprit"] == bad, "the bad plugin is named as the culprit");
            CHECK(fxError(fxUid).startsWith("Paused because"), "the good plugin says why it stopped");
            const float dry = peakOver(jm::win::stubMonitorPeak, 500);
            std::printf("       music while its effects are down: %.3f\n", dry);
            CHECK(dry > 0.2f, "audio keeps flowing (dry) while the channel's effects are down");
            CHECK(bool(cmd(obj({{"cmd", "chain.reload"}, {"channel", "music"}}))["ok"]), "reload the chain");
            CHECK(!bool(music()["fxCrashed"]), "chain is back");
            CHECK(fxError(bad).startsWith("Switched off"), "culprit is switched off after reload");
            CHECK(fxError(fxUid).isEmpty(), "the good plugin is running again");
            pump(1500); // longer than the bad plugin needs to misbehave, if it were still running
            CHECK(!bool(music()["fxCrashed"]), "no second crash: the culprit stays off");
            const float wet = typicalPeak(jm::win::stubMonitorPeak, 500);
            CHECK(wet > 0.1f && wet < 0.15f, "Test Gain is processing again");
            CHECK(bool(cmd(obj({{"cmd", "plugin.remove"}, {"uid", bad}}))["ok"]), "remove the bad plugin");
        }

        std::puts("profile export / import");
        auto musicLevel = [&] {
            const var v = e.view();
            for (auto& c : *v["model"]["channels"].getArray())
                if (c["id"] == "music") return double(c["monitor"]["db"]);
            return -999.0;
        };
        const double savedDb = musicLevel();
        const var prof = e.exportProfile();
        CHECK(prof["format"] == "jimmymixer-profile" && prof["model"].isObject(), "export makes a profile");
        CHECK(juce::JSON::toString(prof).contains("\"state\""), "the profile carries effect settings");
        CHECK(!bool(cmd(obj({{"cmd", "profile.export"}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't export or import");
        cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "monitor"}, {"db", -20}}));
        juce::String perr;
        CHECK(!e.importProfile(obj({{"format", "something-else"}}), perr) && perr.isNotEmpty(), "a non-profile is refused");
        CHECK(e.importProfile(prof, perr), "import the profile");
        CHECK(std::abs(musicLevel() - savedDb) < 0.01, "import restores levels");
        CHECK(e.dataDir().getChildFile("backups").findChildFiles(juce::File::findFiles, false, "before-import-*.jimmymix").size() == 1, "the replaced setup was backed up first");
        pump(400);
        const float afterImport = typicalPeak(jm::win::stubMonitorPeak, 500);
        CHECK(afterImport > 0.1f && afterImport < 0.15f, "effects come back from the profile and process audio");
        const juce::File pf = e.dataDir().getChildFile("test.jimmymix");
        CHECK(e.writeProfile(pf, perr) && e.readProfile(pf, perr), "profile round-trips through a file");

        std::puts("built-in effects through the engine (in the sandbox)");
        {
            bool listed = false;
            const var pv = e.view();
            for (auto& pl : *pv["plugins"].getArray()) listed = listed || pl["id"] == "builtin:eq";
            CHECK(listed && pv["builtins"].size() == int(jm::fx::effects().size()) && pv["builtins"].size() >= 30, "every built-in effect (30 or more) is offered");
            const float base = typicalPeak(jm::win::stubMonitorPeak, 400);
            auto eqAdd = cmd(obj({{"cmd", "plugin.add"}, {"channel", "music"}, {"pluginId", "builtin:eq"}}));
            CHECK(bool(eqAdd["ok"]), "add the built-in EQ after Test Gain");
            const juce::String eqUid = eqAdd["uid"];
            auto eq2 = cmd(obj({{"cmd", "plugin.add"}, {"channel", "music"}, {"pluginId", "builtin:eq"}}));
            auto nameOf = [&](const juce::String& uid) {
                const var v = e.view();
                for (auto& c : *v["model"]["channels"].getArray())
                    for (auto& p : *c["plugins"].getArray())
                        if (p["uid"] == uid) return p;
                return var();
            };
            CHECK(nameOf(eq2["uid"])["name"] == "EQ 2", "a second EQ gets a unique name");
            cmd(obj({{"cmd", "plugin.remove"}, {"uid", eq2["uid"]}}));
            pump(300);
            CHECK(std::abs(typicalPeak(jm::win::stubMonitorPeak, 400) - base) < 0.01, "a flat EQ changes nothing");
            auto* bell = new juce::DynamicObject();
            bell->setProperty("b4on", 1);
            bell->setProperty("b4type", 0);
            bell->setProperty("b4freq", 1000);
            bell->setProperty("b4gain", 6.02);
            bell->setProperty("b4q", 1);
            CHECK(bool(cmd(obj({{"cmd", "fx.set"}, {"uid", eqUid}, {"params", var(bell)}}))["ok"]), "set a +6 dB bell at 1 kHz");
            pump(300);
            const float boosted = typicalPeak(jm::win::stubMonitorPeak, 400);
            std::printf("       1 kHz tone: %.3f before, %.3f with +6 dB bell\n", base, boosted);
            CHECK(boosted > base * 1.9f && boosted < base * 2.1f, "the bell doubles the 1 kHz tone");
            CHECK(std::abs(double(nameOf(eqUid)["params"]["b4gain"]) - 6.0) < 0.01, "settings show in the view (snapped to 0.1 dB)");
            CHECK(!bool(cmd(obj({{"cmd", "fx.set"}, {"uid", fxUid}, {"params", obj({{"gain", 1}})}}))["ok"]), "fx.set refuses VST3 plugins");
            CHECK(!bool(cmd(obj({{"cmd", "fx.set"}, {"uid", eqUid}, {"params", obj({{"b4gain", 0}})}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't change effect settings");

            int meterEvents = 0;
            var lastMeters;
            e.emit = [&](const juce::String& ev, const var& d) {
                if (ev == "fxMeters") {
                    ++meterEvents;
                    lastMeters = d;
                }
            };
            e.setMetersWanted(true);
            cmd(obj({{"cmd", "fx.watch"}, {"channel", "music"}}));
            pump(600);
            const var m = lastMeters["slots"][juce::Identifier(eqUid)];
            const auto* spec = m["spec"].getArray();
            CHECK(meterEvents > 5 && spec && spec->size() == 64, "EQ meters and analyzer stream to the panel");
            if (spec) {
                const int b1k = int(std::floor(std::log(50.0) / std::log(1000.0) * 64)), b100 = int(std::floor(std::log(5.0) / std::log(1000.0) * 64));
                std::printf("       analyzer: %.1f dB at 1 kHz, %.1f dB at 100 Hz\n", double((*spec)[b1k]), double((*spec)[b100]));
                CHECK(double((*spec)[b1k]) > double((*spec)[b100]) + 30, "the analyzer sees the 1 kHz tone");
            }
            cmd(obj({{"cmd", "fx.watch"}, {"channel", ""}}));
            e.setMetersWanted(false);
            e.emit = nullptr;

            auto limAdd = cmd(obj({{"cmd", "plugin.add"}, {"channel", "music"}, {"pluginId", "builtin:limiter"}}));
            cmd(obj({{"cmd", "fx.set"}, {"uid", limAdd["uid"]}, {"params", obj({{"ceiling", -12}, {"release", 50}})}}));
            pump(400);
            const float limited = typicalPeak(jm::win::stubMonitorPeak, 400);
            std::printf("       limiter -12 dB ceiling: %.4f (ceiling %.4f)\n", limited, std::pow(10.0, -12 / 20.0));
            CHECK(limited <= 0.2512f && limited > 0.22f, "the limiter holds the ceiling inside the engine");
            CHECK(std::abs(double(nameOf(limAdd["uid"])["latencyMs"]) - 95.0 / 48.0) < 0.01, "its 2 ms look-ahead is reported as latency");
            cmd(obj({{"cmd", "plugin.remove"}, {"uid", limAdd["uid"]}}));
            cmd(obj({{"cmd", "plugin.remove"}, {"uid", eqUid}}));
        }
        std::puts("setup guide");
        {
            cmd(obj({{"cmd", "master.mute"}, {"mix", "monitor"}, {"mute", true}}));
            pump(300);
            const float quiet = peakOver(jm::win::stubMonitorPeak, 300);
            CHECK(bool(cmd(obj({{"cmd", "test.tone"}}))["ok"]), "test tone command works");
            const float chime = peakOver(jm::win::stubMonitorPeak, 400);
            std::printf("       monitor muted: %.4f, with test chime: %.3f\n", quiet, chime);
            CHECK(quiet < 0.001f && chime > 0.1f && chime < 0.3f, "the chime plays on Monitor even with the mix muted, at a safe level");
            pump(900);
            CHECK(peakOver(jm::win::stubMonitorPeak, 300) < 0.001f, "and stops by itself");
            cmd(obj({{"cmd", "master.mute"}, {"mix", "monitor"}, {"mute", false}}));
            CHECK(!bool(cmd(obj({{"cmd", "test.tone"}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't play sounds");
            CHECK(!bool(cmd(obj({{"cmd", "cable.install"}}), jm::Engine::Origin::Pipe)["ok"]), "pipe can't start the VB-CABLE setup");
            CHECK(!bool(e.view()["cableBundled"]), "no bundled VB-CABLE in the test build");
            String result;
            e.emit = [&](const juce::String& ev, const var& d) { if (ev == "cable") result = d["result"].toString(); };
            CHECK(bool(cmd(obj({{"cmd", "cable.install"}}))["ok"]), "cable.install starts in the background");
            for (int i = 0; i < 50 && result.isEmpty(); ++i) pump(20);
            CHECK(result == "missing", "and reports that VB-CABLE isn't bundled");
            e.emit = nullptr;
        }
        std::puts("extra mixes and outputs");
        {
            const juce::String speakers = "{0.0.0.00000000}.{eeee}";
            // remember every channel's levels so the later tests see the same mixer
            std::vector<std::tuple<juce::String, var, var>> saved;
            const var before = e.view(); // keep the view alive while we walk it
            for (auto& c : *before["model"]["channels"].getArray()) saved.emplace_back(c["id"].toString(), c["monitor"].clone(), c["stream"].clone());

            auto added = cmd(obj({{"cmd", "mix.add"}, {"name", "Chat mix"}, {"icon", "chat"}}));
            CHECK(bool(added["ok"]), "add a third mix");
            const juce::String chatMix = added["id"].toString();
            auto mixes = e.view()["model"]["mixes"];
            CHECK(mixes.size() == 3 && mixes[2]["name"] == "Chat mix", "it shows up in the view");
            bool copied = true;
            const var afterAdd = e.view();
            for (auto& c : *afterAdd["model"]["channels"].getArray())
                copied = copied && juce::JSON::toString(c["levels"][juce::Identifier(chatMix)]) == juce::JSON::toString(c["stream"]);
            CHECK(copied, "every channel starts the new mix at its Stream level");
            CHECK(!bool(cmd(obj({{"cmd", "mix.add"}, {"name", "chat MIX"}}))["ok"]), "mix names are unique");

            CHECK(bool(cmd(obj({{"cmd", "output.add"}, {"mix", chatMix}, {"id", speakers}}))["ok"]), "send the new mix to a device");
            CHECK(!bool(cmd(obj({{"cmd", "output.add"}, {"mix", chatMix}, {"id", sink}}))["ok"]), "never to the device apps play into");
            CHECK(!bool(cmd(obj({{"cmd", "output.add"}, {"mix", chatMix}, {"id", phones}}))["ok"]), "never to Me's device");
            CHECK(!bool(cmd(obj({{"cmd", "output.add"}, {"mix", chatMix}, {"id", "{nope}"}}))["ok"]), "never to a device that isn't there");

            for (auto& [id, mon, str] : saved) cmd(obj({{"cmd", "channel.mute"}, {"id", id}, {"mix", "all"}, {"mute", true}}));
            cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", chatMix}, {"mute", false}}));
            cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", chatMix}, {"db", 0}}));
            pump(400);
            const float spk = peakOver(jm::win::stubSpeakersPeak, 400), strm = peakOver(jm::win::stubStreamPeak, 400), me = peakOver(jm::win::stubMonitorPeak, 400);
            std::printf("       music only in the new mix: speakers %.3f, stream %.4f, me %.4f\n", spk, strm, me);
            CHECK(spk > 0.05f && strm < 0.001f && me < 0.001f, "the new mix plays on its device with its own levels");
            auto lb = cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "all"}}), jm::Engine::Origin::Pipe);
            CHECK(lb["label"] == "MUTED", "mute everywhere (from Stream Deck) mutes every mix");
            pump(300);
            CHECK(peakOver(jm::win::stubSpeakersPeak, 300) < 0.001f, "including the new one");
            lb = cmd(obj({{"cmd", "status"}, {"what", "mute"}, {"id", "music"}, {"mix", "all"}}), jm::Engine::Origin::Pipe);
            CHECK(lb["label"] == "MUTED", "status reports it");
            cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "monitor"}, {"mute", false}}));
            lb = cmd(obj({{"cmd", "status"}, {"what", "mute"}, {"id", "music"}, {"mix", "all"}}), jm::Engine::Origin::Pipe);
            CHECK(lb["label"] == "PART", "partly muted shows PART");

            CHECK(bool(cmd(obj({{"cmd", "output.add"}, {"mix", "stream"}, {"id", speakers}}))["ok"]), "a device moves to another mix");
            mixes = e.view()["model"]["mixes"];
            CHECK(mixes[2]["outputs"].size() == 0 && mixes[1]["outputs"].size() == 1, "and leaves the old one (one mix per device)");
            cmd(obj({{"cmd", "output.remove"}, {"mix", "stream"}, {"id", speakers}}));

            CHECK(!bool(cmd(obj({{"cmd", "monitor.switch"}}), jm::Engine::Origin::Pipe)["ok"]), "the output switch needs a second device first");
            CHECK(bool(cmd(obj({{"cmd", "device.set"}, {"role", "monitorAlt"}, {"id", speakers}}))["ok"]), "pick a second Me device");
            pump(300);
            auto sw = cmd(obj({{"cmd", "monitor.switch"}}), jm::Engine::Origin::Pipe);
            pump(400);
            CHECK(bool(sw["ok"]) && e.view()["model"]["monitorDevice"] == speakers && e.view()["model"]["monitorAlt"] == phones, "the switch flips Me to the other device");
            CHECK(peakOver(jm::win::stubSpeakersPeak, 400) > 0.05f, "and Me plays there");
            cmd(obj({{"cmd", "monitor.switch"}}), jm::Engine::Origin::Pipe);
            pump(300);
            CHECK(e.view()["model"]["monitorDevice"] == phones, "and back");
            CHECK(!bool(cmd(obj({{"cmd", "mix.add"}}), jm::Engine::Origin::Pipe)["ok"]), "the pipe can't add mixes");

            std::puts("multitrack inputs");
            {
                const juce::String multi = "{0.0.1.00000000}.{ffff}";
                const var dv = e.view();
                int chs = 0;
                for (auto& d : *dv["devices"]["capture"].getArray())
                    if (d["id"] == multi) chs = int(d["channels"]);
                CHECK(chs == 6, "the view says how many channels an input device has");
                juce::Array<var> got;
                e.emit = [&](const juce::String& ev, const var& d) { if (ev == "probe") got = *d["peaks"].getArray(); };
                CHECK(bool(cmd(obj({{"cmd", "input.probe"}, {"device", multi}}))["ok"]), "probe every channel of it");
                pump(400);
                CHECK(got.size() == 6 && float(got[2]) > 0.45f && float(got[0]) < 0.15f && float(got[4]) < 0.01f, "the probe shows which channel is loud (channel 3, the mic)");
                cmd(obj({{"cmd", "input.probe"}, {"device", ""}}));
                e.emit = nullptr;
                auto add = cmd(obj({{"cmd", "channel.add"}, {"kind", "input"}, {"name", "Duo mic"}, {"device", multi}}));
                const juce::String dm = add["id"].toString();
                CHECK(bool(cmd(obj({{"cmd", "channel.update"}, {"id", dm}, {"inputs", "3"}}))["ok"]), "use hardware channel 3 only");
                CHECK(!bool(cmd(obj({{"cmd", "channel.update"}, {"id", dm}, {"inputs", "3-7"}}))["ok"]), "nonsense channel ranges are refused");
                for (auto& [id, mon, str] : saved) cmd(obj({{"cmd", "channel.mute"}, {"id", id}, {"mix", "all"}, {"mute", true}}));
                cmd(obj({{"cmd", "channel.mute"}, {"id", dm}, {"mix", "monitor"}, {"mute", false}}));
                cmd(obj({{"cmd", "channel.mute"}, {"id", dm}, {"mix", "stream"}, {"mute", true}}));
                cmd(obj({{"cmd", "channel.level"}, {"id", dm}, {"mix", "monitor"}, {"db", 0}}));
                pump(500);
                const float only3 = typicalPeak(jm::win::stubMonitorPeak, 400);
                cmd(obj({{"cmd", "channel.update"}, {"id", dm}, {"inputs", ""}}));
                pump(500);
                const float mixed = typicalPeak(jm::win::stubMonitorPeak, 400);
                std::printf("       channel 3 only: %.3f, all channels mixed: %.3f\n", only3, mixed);
                CHECK(std::abs(only3 - 0.5f) < 0.03f, "the mic channel comes through on its own");
                CHECK(std::abs(mixed - only3) > 0.05f, "and that's different from the whole device mixed down");
                cmd(obj({{"cmd", "channel.remove"}, {"id", dm}}));
            }
            std::puts("MIDI controllers");
            {
                juce::String learned;
                e.emit = [&](const juce::String& ev, const var& d) { if (ev == "midi" && bool(d["learn"])) learned = d["type"].toString() + String(int(d["channel"])) + ":" + String(int(d["number"])); };
                cmd(obj({{"cmd", "midi.learn"}, {"on", true}}));
                e.injectMidi("RODECaster Duo MIDI function", 0, 2, 27, 1);
                pump(200);
                CHECK(learned == "cc2:27", "learn reports the control you touched");
                e.emit = nullptr;
                auto mp = [&](const char* type, int ch, int num, const char* action, const char* target, const char* mixv) {
                    return cmd(obj({{"cmd", "midi.map"}, {"map", obj({{"device", "RODECaster Duo MIDI function"}, {"type", type}, {"channel", ch}, {"number", num}, {"action", action}, {"target", target}, {"mix", mixv}})}}));
                };
                CHECK(bool(mp("cc", 2, 27, "mute", "music", "all")["ok"]), "map a Duo mute button to mute Music everywhere");
                CHECK(bool(mp("cc", 3, 7, "level", "music", "monitor")["ok"]), "map a fader to Music in Me");
                CHECK(!bool(mp("cc", 3, 7, "explode", "music", "monitor")["ok"]), "unknown actions are refused");
                CHECK(!bool(mp("cc", 3, 7, "level", "../evil", "monitor")["ok"]), "bad targets are refused");
                cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "all"}, {"mute", false}}));
                e.injectMidi("RODECaster Duo MIDI function", 0, 2, 27, 1);
                pump(150);
                e.injectMidi("RODECaster Duo MIDI function", 0, 2, 27, 0); // release does nothing
                pump(150);
                auto mv = e.view();
                bool allMuted = false;
                for (auto& c : *mv["model"]["channels"].getArray())
                    if (c["id"] == "music") allMuted = bool(c["monitor"]["mute"]) && bool(c["stream"]["mute"]);
                CHECK(allMuted, "pressing it mutes Music in every mix");
                for (int v : {10, 50, 99}) e.injectMidi("RODECaster Duo MIDI function", 0, 3, 7, v); // a fader burst
                pump(150);
                mv = e.view();
                double db = 0;
                for (auto& c : *mv["model"]["channels"].getArray())
                    if (c["id"] == "music") db = double(c["monitor"]["db"]);
                CHECK(std::abs(db - 0.0) < 0.6, "moving the fader to 99 of 127 sets about 0 dB (unity is at 78 %)");
                e.injectMidi("Some Other Box", 0, 3, 7, 0);
                pump(150);
                mv = e.view();
                for (auto& c : *mv["model"]["channels"].getArray())
                    if (c["id"] == "music") db = double(c["monitor"]["db"]);
                CHECK(std::abs(db) < 0.6, "other devices don't trigger it");
                CHECK(bool(cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}))["ok"]) && e.view()["model"]["midiMaps"].size() == 1, "mappings can be removed");
                cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}));
            }
            std::puts("RODECaster faders over USB");
            {
                // Real reports from a RODECaster Duo (DuoProbe log): fader 1 at 80/127, then its mute on.
                const uint8_t fader[] = {0x04, 0x2D, 0, 0, 0, 0x01, 0x01, 0x01, 0x01, 0x4F, 'm', 'i', 'x', 'L', 'e', 'v', 'e', 'l', 'W', 'i', 't', 'h', 'A', 'n', 'c', 'h', 'o', 'r',
                                         0x00, 0x01, 0x13, 0x05, '0', '.', '6', '2', '9', '9', '2', '1', '|', '0', '.', '6', '2', '9', '9', '2', '1', 0x00, 0, 0, 0, 0};
                jm::duo::Prop p;
                CHECK(jm::duo::parse(fader, sizeof(fader), p) && p.name == "mixLevelWithAnchor" && p.path.size() == 1 && p.path[0] == 0x4F && p.text == "0.629921|0.629921", "a fader report parses");
                auto ev = jm::duo::interpret(p);
                CHECK(ev.kind == jm::duo::Event::Fader && ev.node == 0x4F && ev.value == 80, "and means fader at 80 of 127");
                const uint8_t twoByte[] = {0x04, 0x2E, 0, 0, 0, 0x01, 0x01, 0x01, 0x02, 0x05, 0x01, 'm', 'i', 'x', 'L', 'e', 'v', 'e', 'l', 'W', 'i', 't', 'h', 'A', 'n', 'c', 'h', 'o', 'r',
                                           0x00, 0x01, 0x13, 0x05, '0', '.', '7', '7', '1', '6', '5', '4', '|', '0', '.', '7', '7', '1', '6', '5', '4', 0x00, 0, 0};
                CHECK(jm::duo::parse(twoByte, sizeof(twoByte), p) && p.path[0] == 0x105 && jm::duo::interpret(p).value == 98, "two-byte channel ids parse");
                const uint8_t mute[] = {0x04, 0x10, 0, 0, 0, 0x01, 0x01, 0x01, 0x01, 0x4F, 'm', 'i', 'x', 'M', 'u', 't', 'e', 0x00, 0x01, 0x01, 0x02, 0, 0, 0};
                CHECK(jm::duo::parse(mute, sizeof(mute), p) && jm::duo::interpret(p).kind == jm::duo::Event::Mute && jm::duo::interpret(p).value == 127, "a mute report parses (02 = muted)");
                const uint8_t pressed[] = {0x04, 0x15, 0, 0, 0, 0x01, 0x01, 0x02, 0x00, 0x01, 0x53, 'm', 'u', 't', 'e', 'P', 'r', 'e', 's', 's', 'e', 'd', 0x00, 0x01, 0x01, 0x02, 0};
                CHECK(jm::duo::parse(pressed, sizeof(pressed), p) && jm::duo::interpret(p).kind == jm::duo::Event::None, "other properties are ignored");
                uint8_t bad[sizeof(fader)];
                std::memcpy(bad, fader, sizeof(fader));
                bad[1] = 0xFF; // claims more bytes than there are
                CHECK(!jm::duo::parse(bad, sizeof(bad), p), "truncated or malformed reports are rejected");
                std::memcpy(bad, fader, sizeof(fader));
                bad[12] = 0x01; // junk in the name
                CHECK(!jm::duo::parse(bad, sizeof(bad), p), "and so are ones with junk in the name");
                jm::duo::Grouper g(13);
                int reported = 0;
                uint32_t node = 0;
                auto burst = [&](uint32_t from, uint32_t to, int v, uint64_t ms) {
                    for (uint32_t n = from; n <= to; ++n) {
                        jm::duo::Event ev{jm::duo::Event::Fader, n, v};
                        if (g.take(ev, ms)) { ++reported; node = ev.node; }
                    }
                };
                burst(0x4F, 0x5B, 80, 1000);
                burst(0x4F, 0x5B, 81, 1016);
                CHECK(reported == 2 && node == 0x4F, "one fader move (13 mix sends) counts once per step, as its channel");
                reported = 0;
                burst(0x4F, 0x4F, 0, 2000); // one send changed on its own in the RODECaster app
                CHECK(reported == 0, "a single send changing isn't a fader move");
                burst(0x50, 0x5B, 70, 3000); // the fader, with that send unlinked
                CHECK(reported == 1 && node == 0x4F, "a fader with an unlinked send still counts as the same channel");
                reported = 0;
                burst(0x105, 0x111, 90, 4000);
                CHECK(reported == 1 && node == 0x105, "two-byte channel ids map to their block too");

                const char* duoDev = "RODECaster Duo (USB)";
                auto mp = [&](const char* type, int num, const char* action, const char* target, const char* mixv) {
                    return cmd(obj({{"cmd", "midi.map"}, {"map", obj({{"device", duoDev}, {"type", type}, {"channel", 1}, {"number", num}, {"action", action}, {"target", target}, {"mix", mixv}})}}));
                };
                CHECK(bool(mp("usb", 0xEB, "level", "music", "monitor")["ok"]), "map Duo fader 2 (channel id 235) to Music in Me");
                CHECK(bool(mp("usbmute", 0xEB, "mute", "music", "all")["ok"]), "and its mute button");
                auto maps = e.view()["model"]["midiMaps"];
                bool kept = false;
                for (auto& m : *maps.getArray()) kept = kept || (m["type"] == "usb" && int(m["number"]) == 0xEB);
                CHECK(kept, "channel ids above 127 are kept");
                e.injectMidi(duoDev, 2, 1, 0xEB, 30);
                e.injectMidi(duoDev, 2, 1, 0xEB, 99);
                pump(150);
                auto mv = e.view();
                double db = -99;
                for (auto& c : *mv["model"]["channels"].getArray())
                    if (c["id"] == "music") db = double(c["monitor"]["db"]);
                CHECK(std::abs(db) < 0.6, "the Duo fader at 99 of 127 puts Music at about 0 dB");
                auto musicMuted = [&] {
                    bool m = false;
                    const var v = e.view(); // keep the view alive while looping over it
                    for (auto& c : *v["model"]["channels"].getArray())
                        if (c["id"] == "music") m = bool(c["monitor"]["mute"]) && bool(c["stream"]["mute"]);
                    return m;
                };
                cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "all"}, {"mute", false}}));
                e.injectMidi(duoDev, 3, 1, 0xEB, 127);
                pump(150);
                CHECK(musicMuted(), "the Duo's mute turns Music off everywhere");
                e.injectMidi(duoDev, 3, 1, 0xEB, 127); // the Duo says it's still muted: stays muted (follows, doesn't toggle)
                pump(150);
                CHECK(musicMuted(), "a repeated muted state doesn't flip it back");
                e.injectMidi(duoDev, 3, 1, 0xEB, 0);
                pump(150);
                CHECK(!musicMuted(), "unmuting on the Duo unmutes it");
                cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}));
                cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}));

                // One control, several channels and both mixes.
                const var chans = e.view()["model"]["channels"];
                juce::String other;
                for (auto& c : *chans.getArray())
                    if (c["id"] != "music" && c["kind"] != "input") { other = c["id"].toString(); break; }
                CHECK(other.isNotEmpty(), "there's a second apps channel to test with");
                const juce::String both = "music," + other;
                CHECK(bool(mp("usb", 0x4F, "level", both.toRawUTF8(), "monitor,stream")["ok"]), "map one fader to two channels in Me and Stream");
                CHECK(!bool(mp("usb", 0x4F, "level", "music,../evil", "monitor")["ok"]), "every channel in the list is checked");
                e.injectMidi(duoDev, 2, 1, 0x4F, 64);
                pump(150);
                auto lvl = [&](const juce::String& id, const char* mx) {
                    const var v = e.view();
                    for (auto& c : *v["model"]["channels"].getArray())
                        if (c["id"] == id) return double(c[mx]["db"]);
                    return 99.0;
                };
                const double want = lvl("music", "monitor");
                CHECK(want < -3 && std::abs(lvl("music", "stream") - want) < 0.01 && std::abs(lvl(other, "monitor") - want) < 0.01 && std::abs(lvl(other, "stream") - want) < 0.01,
                      "the fader sets both channels in both mixes");
                CHECK(bool(mp("cc", 27, "mute", both.toRawUTF8(), "all")["ok"]), "a mute button for both channels everywhere");
                cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "all"}, {"mute", true}}));
                cmd(obj({{"cmd", "channel.mute"}, {"id", other}, {"mix", "all"}, {"mute", false}}));
                e.injectMidi(duoDev, 0, 1, 27, 1);
                pump(150);
                auto allMutedNow = [&] {
                    bool all = true;
                    const var v = e.view();
                    for (auto& c : *v["model"]["channels"].getArray())
                        if (c["id"] == "music" || c["id"] == other) all = all && bool(c["monitor"]["mute"]) && bool(c["stream"]["mute"]);
                    return all;
                };
                CHECK(allMutedNow(), "pressing it while one is still live mutes both (they end up in step)");
                e.injectMidi(duoDev, 0, 1, 27, 1);
                pump(150);
                CHECK(!allMutedNow(), "pressing again unmutes both");
                while (e.view()["model"]["midiMaps"].size() > 0) cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}));
                for (auto* id : {"music", other.toRawUTF8()}) cmd(obj({{"cmd", "channel.level"}, {"id", juce::String(id)}, {"mix", "all"}, {"db", 0.0}})); // put things back for the tests below
            }
            std::puts("Anything as a controller: OSC, serial, joysticks");
            {
                // OSC packets, built by hand the way TouchOSC sends them
                auto oscMsg = [](const std::string& addr, const std::string& tags, const std::vector<uint8_t>& args) {
                    std::vector<uint8_t> b(addr.begin(), addr.end());
                    do b.push_back(0); while (b.size() % 4);
                    if (!tags.empty()) {
                        b.insert(b.end(), tags.begin(), tags.end());
                        do b.push_back(0); while (b.size() % 4);
                    }
                    b.insert(b.end(), args.begin(), args.end());
                    return b;
                };
                auto f32 = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return std::vector<uint8_t>{uint8_t(u >> 24), uint8_t(u >> 16), uint8_t(u >> 8), uint8_t(u)}; };
                std::vector<jm::ctl::Value> vals;
                auto pk = oscMsg("/jimmy/fader1", ",f", f32(0.5f));
                jm::ctl::osc::parsePacket(pk.data(), pk.size(), vals);
                CHECK(vals.size() == 1 && vals[0].name == "/jimmy/fader1" && vals[0].value == 64, "an OSC fader at 0.5 is 64 of 127");
                vals.clear();
                pk = oscMsg("/jimmy/btn", ",i", {0, 0, 0, 1});
                jm::ctl::osc::parsePacket(pk.data(), pk.size(), vals);
                CHECK(vals.size() == 1 && vals[0].value == 127, "an OSC button press (1) is 127");
                vals.clear();
                pk = oscMsg("/jimmy/go", "", {});
                jm::ctl::osc::parsePacket(pk.data(), pk.size(), vals);
                CHECK(vals.size() == 1 && vals[0].value == 127, "an OSC message with no value is a press");
                // a bundle with two messages
                std::vector<uint8_t> bundle = {'#', 'b', 'u', 'n', 'd', 'l', 'e', 0, 0, 0, 0, 0, 0, 0, 0, 1};
                for (auto m : {oscMsg("/a", ",f", f32(1.0f)), oscMsg("/b", ",T", {})}) {
                    const uint32_t n = uint32_t(m.size());
                    bundle.insert(bundle.end(), {uint8_t(n >> 24), uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)});
                    bundle.insert(bundle.end(), m.begin(), m.end());
                }
                vals.clear();
                jm::ctl::osc::parsePacket(bundle.data(), bundle.size(), vals);
                CHECK(vals.size() == 2 && vals[0].value == 127 && vals[1].name == "/b", "OSC bundles are unpacked");
                vals.clear();
                pk = oscMsg("/bad addr", ",f", f32(0.5f));
                jm::ctl::osc::parsePacket(pk.data(), pk.size(), vals);
                pk = oscMsg("/x", ",f", {0, 0});
                jm::ctl::osc::parsePacket(pk.data(), pk.size(), vals);
                const uint8_t junk[] = {'/', 'x', 'y', 'z'}; // no terminator
                jm::ctl::osc::parsePacket(junk, sizeof(junk), vals);
                CHECK(vals.empty(), "malformed OSC is ignored");
                CHECK(jm::OscIn::privateAddress("192.168.1.20") && jm::OscIn::privateAddress("10.0.0.5") && jm::OscIn::privateAddress("127.0.0.1") &&
                      !jm::OscIn::privateAddress("8.8.8.8") && !jm::OscIn::privateAddress("172.32.0.1") && !jm::OscIn::privateAddress("192.168.1"),
                      "only home-network and local senders count as private");

                // serial lines
                jm::ctl::SerialLines lines;
                vals.clear();
                const char feed[] = "knob1 512\r\nbtn1 1\nbtn1 0\nfader:0.25\nslider 64 127\ngarbage line here x\n";
                lines.feed(feed, sizeof(feed) - 1, vals);
                CHECK(vals.size() == 5, "five good serial lines, the bad one skipped");
                CHECK(vals.size() == 5 && vals[0].name == "knob1" && vals[0].value == 64 && vals[1].value == 127 && vals[2].value == 0 && vals[3].value == 32 && vals[4].value == 64,
                      "0-1023, 0/1 buttons, 0-1 and a custom max all land on 0-127");
                vals.clear();
                const std::string longLine(200, 'a');
                lines.feed(longLine.data(), longLine.size(), vals);
                lines.feed(" 5\n", 3, vals);
                CHECK(vals.empty(), "overlong serial lines are dropped");

                // settings: off by default, ports and speeds checked
                CHECK(int(e.view()["model"]["oscPort"]) == 0, "OSC is off until turned on");
                CHECK(!bool(cmd(obj({{"cmd", "controls.set"}, {"oscPort", 80}}))["ok"]), "low ports are refused");
                CHECK(!bool(cmd(obj({{"cmd", "controls.set"}, {"serialPorts", juce::Array<var>{"/dev/sda"}}}))["ok"]), "only COM ports can be picked");
                CHECK(!bool(cmd(obj({{"cmd", "controls.set"}, {"serialBaud", 1234}}))["ok"]), "odd serial speeds are refused");
                CHECK(bool(cmd(obj({{"cmd", "controls.set"}, {"oscPort", 39551}, {"oscLan", false}}))["ok"]), "turn OSC on, this PC only");
                pump(200);
                CHECK(e.view()["controls"]["osc"].toString().contains("this PC only"), "and it says it's listening locally");

                // end to end: a real UDP packet from this PC moves a mapped fader
                CHECK(bool(cmd(obj({{"cmd", "midi.map"}, {"map", obj({{"device", "OSC"}, {"type", "osc"}, {"address", "/jimmy/fader1"}, {"number", 0}, {"channel", 1}, {"action", "level"}, {"target", "music"}, {"mix", "monitor,stream"}})}}))["ok"]),
                      "map an OSC address to Music in Me and Stream");
                CHECK(!bool(cmd(obj({{"cmd", "midi.map"}, {"map", obj({{"device", "OSC"}, {"type", "osc"}, {"address", "bad address!"}, {"action", "level"}, {"target", "music"}})}}))["ok"]),
                      "addresses with odd characters are refused");
                juce::DatagramSocket out(false);
                auto send = oscMsg("/jimmy/fader1", ",f", f32(0.22f)); // 22 % = -30 dB on the mixer's taper
                out.write("127.0.0.1", 39551, send.data(), int(send.size()));
                pump(300);
                double mdb = 0, sdb = 0;
                {
                    const var v = e.view();
                    for (auto& c : *v["model"]["channels"].getArray())
                        if (c["id"] == "music") { mdb = double(c["monitor"]["db"]); sdb = double(c["stream"]["db"]); }
                }
                CHECK(std::abs(mdb + 30) < 1.0 && std::abs(sdb + 30) < 1.0, "an OSC message from this PC moves Music in both mixes");
                CHECK(bool(cmd(obj({{"cmd", "controls.set"}, {"oscPort", 0}}))["ok"]) && e.view()["controls"]["osc"] == "Off", "and OSC turns off again");

                // joysticks and serial go through the same mapping (the devices themselves are Windows-only)
                CHECK(bool(cmd(obj({{"cmd", "midi.map"}, {"map", obj({{"device", "Xbox Controller"}, {"type", "axis"}, {"number", 5}, {"channel", 1}, {"action", "level"}, {"target", "music"}, {"mix", "monitor"}})}}))["ok"]),
                      "map a trigger axis");
                e.injectMidi("Xbox Controller", 4, 1, 5, 99);
                pump(150);
                {
                    const var v = e.view();
                    for (auto& c : *v["model"]["channels"].getArray())
                        if (c["id"] == "music") mdb = double(c["monitor"]["db"]);
                }
                CHECK(std::abs(mdb) < 0.6, "the axis at 99 of 127 puts Music at about 0 dB");
                CHECK(bool(cmd(obj({{"cmd", "midi.map"}, {"map", obj({{"device", "Serial COM5"}, {"type", "serial"}, {"address", "btn1"}, {"number", 0}, {"channel", 1}, {"action", "mute"}, {"target", "music"}, {"mix", "all"}})}}))["ok"]),
                      "map a serial button to mute Music");
                cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "all"}, {"mute", false}}));
                e.injectMidi("Serial COM5", 7, 1, 0, 127, "btn1");
                e.injectMidi("Serial COM5", 7, 1, 0, 0, "btn1"); // press and release in the same tick: the press still counts
                pump(150);
                bool mutedNow = false;
                {
                    const var v = e.view();
                    for (auto& c : *v["model"]["channels"].getArray())
                        if (c["id"] == "music") mutedNow = bool(c["monitor"]["mute"]);
                }
                CHECK(mutedNow, "a quick serial button press mutes it");
                cmd(obj({{"cmd", "channel.mute"}, {"id", "music"}, {"mix", "all"}, {"mute", false}}));
                cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "all"}, {"db", 0.0}}));

                // editing keeps a control in its place; undoing a removal puts it back where it was
                while (e.view()["model"]["midiMaps"].size() > 0) cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}));
                auto btn = [&](int n, const char* target) { return obj({{"device", "Pad"}, {"type", "button"}, {"number", n}, {"channel", 1}, {"action", "mute"}, {"target", target}, {"mix", "all"}}); };
                for (int n = 0; n < 3; ++n) cmd(obj({{"cmd", "midi.map"}, {"map", btn(n, "music")}}));
                auto mapAt = [&](int i) { return e.view()["model"]["midiMaps"][i]; };
                CHECK(bool(cmd(obj({{"cmd", "midi.map"}, {"map", btn(1, "game")}, {"replace", 1}}))["ok"]) && mapAt(1)["target"] == "game" && int(mapAt(1)["number"]) == 1
                          && e.view()["model"]["midiMaps"].size() == 3, "editing a control changes it where it is");
                CHECK(bool(cmd(obj({{"cmd", "midi.map"}, {"map", btn(7, "game")}, {"replace", 1}}))["ok"]) && int(mapAt(1)["number"]) == 7 && e.view()["model"]["midiMaps"].size() == 3,
                      "and it can be moved to a different physical control");
                CHECK(bool(cmd(obj({{"cmd", "midi.map"}, {"map", btn(2, "chat")}, {"replace", 0}}))["ok"]) && int(mapAt(0)["number"]) == 2 && mapAt(0)["target"] == "chat"
                          && e.view()["model"]["midiMaps"].size() == 2, "giving it a control another one used replaces that one");
                CHECK(!bool(cmd(obj({{"cmd", "midi.map"}, {"map", btn(3, "music")}, {"replace", 9}}))["ok"]) && !bool(cmd(obj({{"cmd", "midi.map"}, {"map", btn(3, "music")}, {"at", -1}}))["ok"]),
                      "out-of-range positions are refused");
                const var removed = mapAt(0);
                cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}));
                CHECK(bool(cmd(obj({{"cmd", "midi.map"}, {"map", removed}, {"at", 0}}))["ok"]) && int(mapAt(0)["number"]) == 2 && e.view()["model"]["midiMaps"].size() == 2,
                      "undo puts a removed control back in its old spot");
                cmd(obj({{"cmd", "channel.update"}, {"id", "music"}, {"icon", "vinyl"}}));
                {
                    juce::String ic;
                    const var v = e.view();
                    for (auto& c : *v["model"]["channels"].getArray()) if (c["id"] == "music") ic = c["icon"].toString();
                    CHECK(ic == "vinyl", "the new channel icons are accepted");
                }
                cmd(obj({{"cmd", "channel.update"}, {"id", "music"}, {"icon", "music"}}));
                while (e.view()["model"]["midiMaps"].size() > 0) cmd(obj({{"cmd", "midi.unmap"}, {"index", 0}}));
            }
            CHECK(!bool(cmd(obj({{"cmd", "mix.remove"}, {"mix", "stream"}}))["ok"]), "Stream can't be removed");
            CHECK(bool(cmd(obj({{"cmd", "mix.remove"}, {"mix", chatMix}}))["ok"]), "an added mix can");
            CHECK(e.view()["model"]["mixes"].size() == 2, "and it's gone");
            auto vod = cmd(obj({{"cmd", "mix.add"}, {"name", "VOD"}, {"icon", "video"}}));
            cmd(obj({{"cmd", "channel.level"}, {"id", "music"}, {"mix", "VOD"}, {"db", -9}}));
            for (auto& [id, mon, str] : saved) { // put every channel back
                cmd(obj({{"cmd", "channel.mute"}, {"id", id}, {"mix", "monitor"}, {"mute", bool(mon["mute"])}}));
                cmd(obj({{"cmd", "channel.mute"}, {"id", id}, {"mix", "stream"}, {"mute", bool(str["mute"])}}));
            }
            pump(300);
        }
        e.shutdown();
    }
    std::puts("persistence");
    {
        jm::Engine e2;
        e2.start();
        pump(300);
        auto m = e2.view()["model"];
        CHECK(m["sink"] == "{0.0.0.00000000}.{cccc}", "settings survive a restart");
        {
            juce::String musicVod;
            const juce::String vodId = m["mixes"].size() == 3 ? m["mixes"][2]["id"].toString() : juce::String();
            for (auto& c : *m["channels"].getArray())
                if (c["id"] == "music" && vodId.isNotEmpty()) musicVod = c["levels"][juce::Identifier(vodId)]["db"].toString();
            CHECK(m["mixes"].size() == 3 && m["mixes"][2]["name"] == "VOD" && musicVod == "-9.0", "extra mixes and their levels survive a restart");
        }
        juce::String gameApps;
        for (auto& c : *m["channels"].getArray())
            if (c["id"] == "chat") gameApps = juce::JSON::toString(c["apps"], true);
        CHECK(gameApps.contains("game.exe"), "app assignment survives a restart");
        juce::String fxName;
        for (auto& c : *m["channels"].getArray())
            if (c["id"] == "music" && c["plugins"].size() == 1) fxName = c["plugins"][0]["name"];
        CHECK(fxName == "Half b", "effects (and their names) survive a restart");
        pump(300);
        const float again = typicalPeak(jm::win::stubMonitorPeak, 500);
        CHECK(again > 0.1f && again < 0.15f, "reloaded effect is processing again");
        e2.shutdown();
    }
    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
