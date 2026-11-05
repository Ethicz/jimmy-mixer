// OBS control (engine/src/obs): the WebSocket pieces against RFC 6455's own examples, then the whole client
// against a pretend OBS (a real WebSocket server on 127.0.0.1 speaking obs-websocket 5).
// Included by engine_test.cpp (uses its CHECK macro).
#pragma once

#include "obs/Obs.h"

namespace obscheck {
using namespace jm::obs;
using juce::String;
using juce::var;

inline var jobj(std::initializer_list<std::pair<const char*, var>> kv) {
    auto* o = new juce::DynamicObject();
    for (auto& [k, v] : kv) o->setProperty(k, v);
    return var(o);
}

/** A small stand-in for OBS's WebSocket server. One client at a time. */
struct FakeObs {
    String password = "hunter2", salt = "lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI=", challenge = "+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY=";
    int port = 0;
    std::atomic<bool> quit{false};
    std::mutex m;
    juce::StringArray requests; // requestType of everything asked
    juce::StringArray scenes{"Game", "Just Chatting"};
    String scene = "Game";
    bool micMuted = false, webcamShown = true, recording = false;
    std::atomic<int> logins{0}, badLogins{0};
    juce::StreamingSocket listener;
    std::thread th;

    FakeObs() {
        for (int p = 47455; p < 47555 && !port; ++p)
            if (listener.createListener(p, "127.0.0.1")) port = p;
        th = std::thread([this] { run(); });
    }
    ~FakeObs() {
        quit = true;
        listener.close();
        if (th.joinable()) th.join();
    }
    static bool sendText(juce::StreamingSocket& s, const var& msg) {
        const auto f = frame(1, juce::JSON::toString(msg, true), false); // servers don't mask
        return s.write(f.getData(), int(f.getSize())) == int(f.getSize());
    }
    void event(juce::StreamingSocket& s, const String& type, const var& data) {
        sendText(s, jobj({{"op", 5}, {"d", jobj({{"eventType", type}, {"eventIntent", 1}, {"eventData", data}})}}));
    }
    void run() {
        while (!quit) {
            std::unique_ptr<juce::StreamingSocket> c(listener.waitForNextConnection());
            if (!c) continue;
            serve(*c);
        }
    }
    void serve(juce::StreamingSocket& s) {
        // Handshake.
        juce::MemoryBlock buf;
        String head;
        for (int i = 0; i < 100 && head.isEmpty(); ++i) {
            if (s.waitUntilReady(true, 50) != 1) continue;
            char tmp[4096];
            const int n = s.read(tmp, sizeof(tmp), false);
            if (n <= 0) return;
            buf.append(tmp, size_t(n));
            const String so = String::fromUTF8(static_cast<const char*>(buf.getData()), int(buf.getSize()));
            if (so.contains("\r\n\r\n")) { head = so.upToFirstOccurrenceOf("\r\n\r\n", false, false); buf.reset(); }
        }
        juce::StringArray lines;
        lines.addLines(head);
        String key;
        for (auto& l : lines)
            if (l.startsWithIgnoreCase("Sec-WebSocket-Key:")) key = l.fromFirstOccurrenceOf(":", false, false).trim();
        const String resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + acceptFor(key)
                            + "\r\nSec-WebSocket-Protocol: obswebsocket.json\r\n\r\n";
        s.write(resp.toRawUTF8(), int(resp.getNumBytesAsUTF8()));
        sendText(s, jobj({{"op", 0}, {"d", jobj({{"obsWebSocketVersion", "5.5.0"}, {"rpcVersion", 1},
                                                  {"authentication", jobj({{"challenge", challenge}, {"salt", salt}})}})}}));
        bool loggedIn = false;
        while (!quit) {
            if (s.waitUntilReady(true, 50) == 1) {
                char tmp[8192];
                const int n = s.read(tmp, sizeof(tmp), false);
                if (n <= 0) return;
                buf.append(tmp, size_t(n));
            }
            int op = 0;
            bool fin = false, bad = false;
            juce::MemoryBlock payload;
            while (takeFrame(buf, op, fin, payload, bad, true)) { // clients must mask
                if (op == 8) return;
                if (op != 1) continue;
                const var msg = juce::JSON::parse(String::fromUTF8(static_cast<const char*>(payload.getData()), int(payload.getSize())));
                const var d = msg["d"];
                if (int(msg["op"]) == 1) {
                    if (d["authentication"].toString() != authFor(password, salt, challenge)) {
                        ++badLogins;
                        juce::MemoryOutputStream close;
                        close.writeByte(char(0x0F));
                        close.writeByte(char(0xA9)); // 4009: authentication failed
                        const auto f = frame(8, close.getData(), close.getDataSize(), false);
                        s.write(f.getData(), int(f.getSize()));
                        return;
                    }
                    ++logins;
                    loggedIn = true;
                    sendText(s, jobj({{"op", 2}, {"d", jobj({{"negotiatedRpcVersion", 1}})}}));
                } else if (int(msg["op"]) == 6 && loggedIn) {
                    answer(s, d);
                }
            }
            if (bad) return;
        }
    }
    void answer(juce::StreamingSocket& s, const var& d) {
        const String type = d["requestType"].toString();
        const var rd = d["requestData"];
        {
            std::lock_guard<std::mutex> l(m);
            requests.add(type);
        }
        bool ok = true;
        var out = jobj({});
        auto* o = out.getDynamicObject();
        if (type == "GetVersion") o->setProperty("obsVersion", "31.1.2");
        else if (type == "GetSceneList") {
            juce::Array<var> a;
            for (int i = 0; i < scenes.size(); ++i) a.add(jobj({{"sceneName", scenes[i]}, {"sceneIndex", scenes.size() - 1 - i}}));
            o->setProperty("scenes", a);
            o->setProperty("currentProgramSceneName", scene);
        } else if (type == "GetSceneItemList") {
            juce::Array<var> a;
            if (rd["sceneName"] == "Game") a.add(jobj({{"sceneItemId", 5}, {"sourceName", "Webcam"}, {"sceneItemEnabled", webcamShown}}));
            o->setProperty("sceneItems", a);
        } else if (type == "GetInputList") {
            o->setProperty("inputs", juce::Array<var>{jobj({{"inputName", "Mic/Aux"}, {"inputKind", "wasapi_input_capture"}}), jobj({{"inputName", "Webcam"}, {"inputKind", "dshow_input"}})});
        } else if (type == "GetInputMute") {
            if (rd["inputName"] == "Mic/Aux") o->setProperty("inputMuted", micMuted);
            else ok = false;
        } else if (type == "GetRecordStatus") { o->setProperty("outputActive", recording); o->setProperty("outputPaused", false); }
        else if (type.startsWith("Get")) o->setProperty("outputActive", false);
        else if (type == "SetCurrentProgramScene") {
            scene = rd["sceneName"].toString();
            event(s, "CurrentProgramSceneChanged", jobj({{"sceneName", scene}}));
        } else if (type == "ToggleInputMute") {
            micMuted = !micMuted;
            event(s, "InputMuteStateChanged", jobj({{"inputName", "Mic/Aux"}, {"inputMuted", micMuted}}));
        } else if (type == "SetSceneItemEnabled") {
            webcamShown = bool(rd["sceneItemEnabled"]);
            event(s, "SceneItemEnableStateChanged", jobj({{"sceneName", rd["sceneName"]}, {"sceneItemId", rd["sceneItemId"]}, {"sceneItemEnabled", webcamShown}}));
        } else if (type == "ToggleRecord") {
            recording = !recording;
            event(s, "RecordStateChanged", jobj({{"outputActive", recording}, {"outputState", recording ? "OBS_WEBSOCKET_OUTPUT_STARTED" : "OBS_WEBSOCKET_OUTPUT_STOPPED"}}));
        }
        sendText(s, jobj({{"op", 7}, {"d", jobj({{"requestType", type}, {"requestId", d["requestId"]},
                                                  {"requestStatus", jobj({{"result", ok}, {"code", ok ? 100 : 600}})}, {"responseData", out}})}}));
    }
    bool asked(const String& type) {
        std::lock_guard<std::mutex> l(m);
        return requests.contains(type);
    }
};

template <typename F>
bool until(F cond, int ms = 3000) {
    for (int i = 0; i < ms / 20; ++i) {
        if (cond()) return true;
        juce::Thread::sleep(20);
    }
    return cond();
}

inline void run() {
    std::printf("\n== OBS\n");
    // RFC 6455 section 1.3's worked example, and the SHA-1 test vector from RFC 3174.
    CHECK(acceptFor("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", "WebSocket handshake answer matches RFC 6455's example");
    const auto h = sha1("abc", 3);
    CHECK(juce::String::toHexString(h.getData(), int(h.getSize()), 0) == "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA-1 matches RFC 3174's test vector");
    {
        juce::MemoryBlock buf = frame(1, "hello", true);
        int op = 0;
        bool fin = false, bad = false;
        juce::MemoryBlock p;
        CHECK(takeFrame(buf, op, fin, p, bad, true) && op == 1 && fin && p.toString() == "hello" && buf.getSize() == 0, "a masked frame reads back");
        String big;
        for (int i = 0; i < 70000; ++i) big << "x";
        buf = frame(1, big, false);
        juce::MemoryBlock half(buf.getData(), 1000);
        CHECK(!takeFrame(half, op, fin, p, bad, false) && !bad, "half a frame waits for the rest");
        CHECK(takeFrame(buf, op, fin, p, bad, false) && p.getSize() == 70000, "a 64-bit length frame reads back");
        juce::MemoryBlock wrong = frame(1, "hi", false);
        CHECK(!takeFrame(wrong, op, fin, p, bad, true) && bad, "an unmasked frame from a client is refused");
    }
    CHECK(unprotect(protect("hunter2")) == "hunter2" && !protect("hunter2").contains("hunter2"), "the password is never stored as typed");

    const juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("jm-obs-test");
    tmp.deleteRecursively();
    FakeObs fake;
    CHECK(fake.port > 0, "pretend OBS is listening");
    {
        ObsManager om(tmp, nullptr);
        CHECK(!bool(om.view()["enabled"]) && om.view()["status"] == "Off", "OBS control starts switched off");
        CHECK(!bool(om.command("obs.do", jobj({{"what", "record"}}))["ok"]), "...and does nothing while off");
        juce::Thread::sleep(300);
        CHECK(fake.logins == 0 && fake.badLogins == 0, "...and never connects while off");

        om.command("obs.settings", jobj({{"enabled", true}, {"port", fake.port}, {"password", "wrong"}}));
        CHECK(until([&] { return om.view()["status"] == "Wrong OBS password"; }), "a wrong password is reported");
        const int bad = fake.badLogins;
        juce::Thread::sleep(1500);
        CHECK(fake.badLogins == bad, "...and isn't retried over and over");
        CHECK(!juce::File(tmp.getChildFile("obs.json")).loadFileAsString().contains("wrong"), "the password isn't in the settings file as typed");

        om.command("obs.settings", jobj({{"password", "hunter2"}}));
        CHECK(om.waitConnected(5000), "the right password connects");
        CHECK(until([&] { const var v = om.view(); return v["scenes"].size() == 2 && v["inputs"].size() == 2 && v["sources"]["Game"].size() == 1; }),
              "scenes, audio sources and each scene's sources are read");
        const var v = om.view();
        CHECK(v["scenes"][0] == "Game" && v["scene"] == "Game" && v["version"] == "31.1.2", "scenes are in OBS's order, with the current one");
        CHECK(bool(v["inputs"][0]["audio"]) && !bool(v["inputs"][1]["audio"]), "sources without sound aren't offered for muting");
        CHECK(!bool(om.view().hasProperty("password")) && bool(om.view()["hasPassword"]), "the password is never shown again");

        CHECK(bool(om.command("obs.do", jobj({{"what", "scene"}, {"scene", "Just Chatting"}}))["ok"]), "switching scenes is sent");
        CHECK(until([&] { return om.state()["scene"] == "Just Chatting"; }), "...and the new scene shows on keys");
        CHECK(!bool(om.command("obs.do", jobj({{"what", "scene"}, {"scene", "Nope"}}))["ok"]), "a scene OBS doesn't have is refused");
        om.command("obs.do", jobj({{"what", "mute"}, {"input", "Mic/Aux"}}));
        CHECK(until([&] { return bool(om.state()["muted"]["Mic/Aux"]); }), "muting an OBS source shows as muted");
        CHECK(!bool(om.command("obs.do", jobj({{"what", "mute"}, {"input", "Webcam"}}))["ok"]), "a source without sound can't be muted");
        om.command("obs.do", jobj({{"what", "source"}, {"scene", "Game"}, {"source", "Webcam"}}));
        CHECK(until([&] { return !bool(om.state()["sources"]["Game"]["Webcam"]); }), "hiding a source in a scene");
        om.command("obs.do", jobj({{"what", "record"}}));
        CHECK(until([&] { return bool(om.state()["rec"]); }), "recording starts and shows as recording");
        CHECK(!bool(om.command("obs.do", jobj({{"what", "shutdown"}}))["ok"]), "anything outside the OBS action list is refused");

        om.command("obs.settings", jobj({{"enabled", false}}));
        CHECK(until([&] { return !bool(om.state()["connected"]); }), "switching off disconnects");
    }
    {
        // Adding the OBS source: only a file that matches the installer's checksum, only into our own folder.
        ObsManager om(tmp, nullptr, false);
        const juce::File from = tmp.getChildFile("app").getChildFile("OBS"), to = tmp.getChildFile("ProgramData").getChildFile("obs-studio").getChildFile("plugins").getChildFile("jimmy-mixer");
        from.createDirectory();
        from.getChildFile("jimmy-mixer.dll").replaceWithText("pretend plugin");
        juce::FileInputStream in(from.getChildFile("jimmy-mixer.dll"));
        from.getChildFile("jimmy-mixer.sha256").replaceWithText(juce::SHA256(in).toHexString().toUpperCase());
        om.pluginFrom = from;
        om.pluginTo = to;
        CHECK(om.command("obs.view", {})["plugin"] == "notInstalled", "the OBS source isn't added to OBS by itself");
        CHECK(bool(om.command("obs.plugin", {})["ok"]) && om.command("obs.view", {})["plugin"] == "installed", "adding it puts it in OBS's plugin folder");
        CHECK(to.getChildFile("jimmy-mixer.dll").existsAsFile() && to.getChildFile("bin").getChildFile("64bit").getChildFile("jimmy-mixer.dll").existsAsFile()
                  && to.getChildFile("data").getChildFile("locale").getChildFile("en-US.ini").existsAsFile(),
              "...in both of OBS's folder layouts, with its data folder");
        from.getChildFile("jimmy-mixer.dll").replaceWithText("tampered");
        CHECK(!bool(om.command("obs.plugin", {})["ok"]) && om.command("obs.view", {})["plugin"] == "missing", "a file that doesn't match its checksum is never copied");
        CHECK(bool(om.command("obs.plugin", jobj({{"remove", true}}))["ok"]) && !to.exists(), "removing takes it out of OBS again");
    }
    {
        ObsManager again(tmp, nullptr, false);
        CHECK(again.view()["port"] == var(fake.port) && bool(again.view()["hasPassword"]), "port and password are remembered");
    }
    tmp.deleteRecursively();
}
} // namespace obscheck
