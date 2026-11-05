// Key Lights (engine/src/lights): a pretend light on a pretend home network.
// Included by engine_test.cpp (uses its CHECK macro).
#pragma once

#include "lights/Lights.h"

namespace lightcheck {
using namespace jm::lights;
using juce::String;
using juce::var;

/** One fake Key Light Air. */
struct FakeLight {
    String host, serial, name;
    int on = 0, bri = 20, temp = 213;
    bool alive = true;
    int puts = 0, identifies = 0;
};

inline void run() {
    std::printf("\n== Key Lights\n");
    CHECK(isHomeAddress("192.168.1.20") && isHomeAddress("10.0.0.5") && isHomeAddress("172.20.3.4") && isHomeAddress("169.254.10.2"), "home network addresses are accepted");
    CHECK(!isHomeAddress("8.8.8.8") && !isHomeAddress("127.0.0.1") && !isHomeAddress("192.168.1.255") && !isHomeAddress("172.32.0.1")
              && !isHomeAddress("light.example.com") && !isHomeAddress("192.168.1.20:80") && !isHomeAddress("192.168.1.020x"),
          "anything else is refused (internet, this PC, broadcast, names, ports)");
    CHECK(toMired(7000) == 143 && toMired(2900) == 344 && toKelvin(toMired(4500)) == 4500 && toKelvin(213) == 4700, "Kelvin and the lights' own units convert both ways");

    const juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("jm-lights-test");
    tmp.deleteRecursively();
    std::vector<FakeLight> net{{"192.168.1.20", "CW12A1", "Left", 0, 20, 213}, {"192.168.1.21", "CW12B2", "Right", 1, 60, 300}};
    std::vector<String> asked; // every address contacted
    String lastBody;
    auto http = [&](const String& method, const String& url, const String& body) -> Reply {
        asked.push_back(url);
        const String host = url.fromFirstOccurrenceOf("http://", false, false).upToFirstOccurrenceOf(":", false, false);
        const String path = url.fromFirstOccurrenceOf(":9123", false, false);
        for (auto& l : net) {
            if (l.host != host || !l.alive) continue;
            if (method == "GET" && path == "/elgato/accessory-info")
                return {200, R"({"productName":"Elgato Key Light Air","serialNumber":")" + l.serial + R"(","displayName":")" + l.name + R"("})"};
            if (method == "GET" && path == "/elgato/lights")
                return {200, R"({"numberOfLights":1,"lights":[{"on":)" + String(l.on) + R"(,"brightness":)" + String(l.bri) + R"(,"temperature":)" + String(l.temp) + "}]}"};
            if (method == "PUT" && path == "/elgato/lights") {
                const var j = juce::JSON::parse(body)["lights"][0];
                l.on = int(j["on"]);
                l.bri = int(j["brightness"]);
                l.temp = int(j["temperature"]);
                ++l.puts;
                lastBody = body;
                return {200, body};
            }
            if (method == "POST" && path == "/elgato/identify") { ++l.identifies; return {200, {}}; }
        }
        return {};
    };
    auto obj = [](std::initializer_list<std::pair<const char*, var>> kv) {
        auto* o = new juce::DynamicObject();
        for (auto& [k, v] : kv) o->setProperty(k, v);
        return var(o);
    };
    juce::Array<var> emitted;
    {
        LightManager lm(tmp, [&](const String& ev, const var&) { emitted.add(ev); }, false);
        lm.http = http;
        lm.scanner = [] { return std::vector<Found>{{"192.168.1.20", 9123}, {"192.168.1.21", 9123}, {"8.8.8.8", 9123}, {"192.168.1.20", 80}}; };
        CHECK(!bool(lm.view()["enabled"]), "light control starts switched off");
        lm.workOnce();
        CHECK(asked.empty(), "...and while it's off, no light is contacted");
        CHECK(!bool(lm.command("lights.set", obj({{"id", "all"}, {"power", true}}))["ok"]), "...or changed");

        lm.command("lights.enable", obj({{"on", true}}));
        lm.workOnce();
        const var v = lm.view();
        CHECK(v["lights"].size() == 2 && v["lights"][0]["name"] == "Left" && v["lights"][0]["product"] == "Elgato Key Light Air", "switching on finds both lights by name");
        bool outside = false;
        for (auto& a : asked) outside = outside || a.contains("8.8.8.8");
        CHECK(!outside, "an address outside the home network is never contacted, even if announced");
        CHECK(!bool(v["lights"][0]["ticked"]) && net[0].puts == 0, "found lights aren't controlled until ticked");
        CHECK(!bool(lm.command("lights.set", obj({{"id", "CW12A1"}, {"power", true}}))["ok"]), "an unticked light can't be changed");

        lm.command("lights.light", obj({{"id", "CW12A1"}, {"on", true}}));
        lm.command("lights.light", obj({{"id", "CW12B2"}, {"on", true}, {"name", "Right <b>side</b>"}}));
        CHECK(lm.view()["lights"][1]["name"].toString() == "Right bside/b", "names are cleaned");
        lm.command("lights.set", obj({{"id", "CW12A1"}, {"power", "toggle"}}));
        lm.workOnce();
        CHECK(net[0].on == 1 && net[0].bri == 20 && net[0].temp == 213, "toggle turns the light on and keeps its look");
        lm.command("lights.set", obj({{"id", "CW12A1"}, {"briStep", 15}, {"kelvin", 3000}}));
        lm.workOnce();
        CHECK(net[0].bri == 35 && net[0].temp == 333, "brightness steps and warmth (3000 K) are sent");
        for (int i = 0; i < 20; ++i) lm.command("lights.set", obj({{"id", "CW12A1"}, {"briStep", 1}}));
        const int before = net[0].puts;
        lm.workOnce();
        CHECK(net[0].puts == before + 1 && net[0].bri == 55, "twenty quick dial clicks become one update with the final value");
        lm.command("lights.set", obj({{"id", "CW12A1"}, {"bri", 500}, {"kStep", -9000}}));
        lm.workOnce();
        CHECK(net[0].bri == 100 && net[0].temp == 344, "values stay in the lights' range");
        lm.command("lights.set", obj({{"id", "all"}, {"power", "toggle"}}));
        lm.workOnce();
        CHECK(net[0].on == 0 && net[1].on == 0, "toggling all: if any is on, all go off");
        lm.command("lights.set", obj({{"id", "all"}, {"power", "toggle"}}));
        lm.workOnce();
        CHECK(net[0].on == 1 && net[1].on == 1, "...and next time all come on");

        net[1].bri = 80; // changed with the light's own button or the phone
        lm.workOnce(); // too soon to poll again
        juce::Thread::sleep(3100);
        lm.workOnce();
        CHECK(int(lm.state()[1]["bri"]) == 80, "a change made elsewhere shows up within a few seconds");
        net[1].alive = false;
        juce::Thread::sleep(3100);
        lm.workOnce();
        CHECK(!bool(lm.state()[1]["present"]), "a light that stops answering is shown as missing");
        net[1].alive = true;

        lm.command("lights.identify", obj({{"id", "CW12A1"}}));
        lm.workOnce();
        CHECK(net[0].identifies == 1, "identify flashes the light");
        CHECK(!bool(lm.command("lights.add", obj({{"host", "8.8.8.8"}}))["ok"]) && !bool(lm.command("lights.add", obj({{"host", "http://192.168.1.20"}}))["ok"]),
              "adding by hand only takes a home network address");
        lm.command("lights.add", obj({{"host", "192.168.1.99"}}));
        lm.workOnce();
        CHECK(lm.view()["addError"].toString().contains("192.168.1.99"), "adding an address where nothing answers says so");
        lm.tick();
        CHECK(emitted.contains("lights.view"), "the window hears about changes");
    }
    {
        LightManager again(tmp, nullptr, false);
        const var v = again.view();
        CHECK(bool(v["enabled"]) && v["lights"].size() == 2 && bool(v["lights"][0]["ticked"]) && v["lights"][1]["host"] == "192.168.1.21",
              "lights, ticks and addresses are remembered");
        CHECK(!juce::JSON::parse(tmp.getChildFile("lights.json")).toString().contains("brightness"), "only settings are saved, not the lights' state");
    }
    tmp.deleteRecursively();
}
} // namespace lightcheck
