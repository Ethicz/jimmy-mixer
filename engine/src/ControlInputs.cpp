#include "ControlInputs.h"
#include "ControlProtocols.h"

#if JM_HAVE_SDL
#include <SDL3/SDL.h>
#endif

#include <map>

namespace jm {

// ---- OSC ----------------------------------------------------------------------------------------
OscIn::OscIn(ControlSink s) : juce::Thread("Jimmy Mixer OSC"), sink(std::move(s)) {}

OscIn::~OscIn() { configure(0, false); }

bool OscIn::privateAddress(const juce::String& ip) {
    juce::StringArray p;
    p.addTokens(ip, ".", "");
    if (p.size() != 4) return false;
    int o[4];
    for (int i = 0; i < 4; ++i) {
        if (!p[i].containsOnly("0123456789") || p[i].isEmpty() || p[i].length() > 3) return false;
        o[i] = p[i].getIntValue();
        if (o[i] > 255) return false;
    }
    return o[0] == 127 || o[0] == 10 || (o[0] == 172 && o[1] >= 16 && o[1] <= 31) || (o[0] == 192 && o[1] == 168) || (o[0] == 169 && o[1] == 254);
}

void OscIn::configure(int newPort, bool newLan) {
    if (newPort == port && newLan == lan && (port == 0 || isThreadRunning())) return;
    signalThreadShouldExit();
    if (socket) socket->shutdown(); // wakes the blocking read
    stopThread(2000);
    socket.reset();
    port = newPort;
    lan = newLan;
    std::lock_guard<std::mutex> l(lock);
    if (port <= 0) {
        state = "Off";
        return;
    }
    if (port < 1024 || port > 65535) {
        port = 0;
        state = "Pick a port from 1024 to 65535";
        return;
    }
    socket = std::make_unique<juce::DatagramSocket>(false);
    // This PC only, unless asked: then any interface, with senders checked one by one in run().
    if (!socket->bindToPort(port, lan ? juce::String() : juce::String("127.0.0.1"))) {
        socket.reset();
        state = "Port " + juce::String(port) + " is in use by another app";
        return;
    }
    // Show the address a phone should send to, so nobody has to look it up.
    state = lan ? "Listening at " + juce::IPAddress::getLocalAddress().toString() + " port " + juce::String(port) + " (this PC and your home network)"
                : "Listening on port " + juce::String(port) + " (this PC only)";
    startThread();
}

juce::String OscIn::status() const {
    std::lock_guard<std::mutex> l(lock);
    return state;
}

void OscIn::run() {
    std::vector<uint8_t> buf(65536);
    std::vector<ctl::Value> vals;
    while (!threadShouldExit() && socket) {
        if (socket->waitUntilReady(true, 200) <= 0) continue;
        juce::String from;
        int fromPort = 0;
        const int n = socket->read(buf.data(), int(buf.size()), false, from, fromPort);
        if (n <= 0) continue;
        if (!privateAddress(from)) continue; // never the internet, even if a router forwards the port
        if (!lan && !from.startsWith("127.")) continue;
        vals.clear();
        ctl::osc::parsePacket(buf.data(), size_t(n), vals);
        for (auto& v : vals)
            if (sink) sink("OSC", 6, 0, juce::String(v.name), v.value);
    }
}

// ---- serial (the Windows part is in win/Serial.cpp) --------------------------------------------------
#if !JUCE_WINDOWS
std::vector<SerialPortInfo> listSerialPorts() { return {}; }
struct SerialIn::Port {};
SerialIn::SerialIn(ControlSink s) : sink(std::move(s)) {}
SerialIn::~SerialIn() = default;
void SerialIn::configure(const juce::StringArray&, int b) { baud = b; }
std::vector<std::pair<juce::String, juce::String>> SerialIn::status() const { return {}; }
#endif

// ---- game controllers ----------------------------------------------------------------------------
#if JM_HAVE_SDL
struct Gamepads::Impl {
    ControlSink sink;
    bool ok = false;
    std::map<SDL_JoystickID, SDL_Joystick*> open;
    std::map<SDL_JoystickID, juce::String> name;
    std::map<std::pair<SDL_JoystickID, int>, int> lastAxis;

    juce::String uniqueName(SDL_Joystick* j) {
        juce::String n = juce::String::fromUTF8(SDL_GetJoystickName(j) ? SDL_GetJoystickName(j) : "Controller").substring(0, 48);
        n = n.removeCharacters("\r\n\t,").trim();
        if (n.isEmpty()) n = "Controller";
        juce::String u = n;
        for (int k = 2; k < 16; ++k) { // two of the same pad get "#2"
            bool taken = false;
            for (auto& [id, x] : name) taken = taken || x == u;
            if (!taken) break;
            u = n + " #" + juce::String(k);
        }
        return u;
    }
};

Gamepads::Gamepads(ControlSink s) : impl(std::make_unique<Impl>()) {
    impl->sink = std::move(s);
    // Keep reading while a game (or anything else) has focus: that's the whole point of a mixer controller.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    impl->ok = SDL_InitSubSystem(SDL_INIT_JOYSTICK);
}

Gamepads::~Gamepads() {
    if (!impl->ok) return;
    for (auto& [id, j] : impl->open) SDL_CloseJoystick(j);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
}

bool Gamepads::available() const { return impl->ok; }

juce::StringArray Gamepads::names() const {
    juce::StringArray out;
    for (auto& [id, n] : impl->name) out.add(n);
    return out;
}

void Gamepads::poll() {
    if (!impl->ok) return;
    SDL_Event e;
    int budget = 512;
    while (budget-- > 0 && SDL_PollEvent(&e)) {
        auto& I = *impl;
        switch (e.type) {
        case SDL_EVENT_JOYSTICK_ADDED:
            if (SDL_Joystick* j = SDL_OpenJoystick(e.jdevice.which)) {
                I.open[e.jdevice.which] = j;
                I.name[e.jdevice.which] = I.uniqueName(j);
            }
            break;
        case SDL_EVENT_JOYSTICK_REMOVED:
            if (auto it = I.open.find(e.jdevice.which); it != I.open.end()) {
                SDL_CloseJoystick(it->second);
                I.open.erase(it);
            }
            I.name.erase(e.jdevice.which);
            break;
        case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
            const int v = int(std::lround((double(e.jaxis.value) + 32768.0) / 65535.0 * 127.0));
            int& last = I.lastAxis[{e.jaxis.which, e.jaxis.axis}];
            if (v == last) break; // only real changes: sticks jitter
            last = v;
            if (auto it = I.name.find(e.jaxis.which); it != I.name.end() && I.sink) I.sink(it->second, 4, e.jaxis.axis, {}, v);
            break;
        }
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        case SDL_EVENT_JOYSTICK_BUTTON_UP:
            if (auto it = I.name.find(e.jbutton.which); it != I.name.end() && I.sink) I.sink(it->second, 5, e.jbutton.button, {}, e.jbutton.down ? 127 : 0);
            break;
        case SDL_EVENT_JOYSTICK_HAT_MOTION: { // a d-pad on a joystick: four buttons, 1000 + hat*4 + direction
            static const Uint8 dirs[4] = {SDL_HAT_UP, SDL_HAT_RIGHT, SDL_HAT_DOWN, SDL_HAT_LEFT};
            if (auto it = I.name.find(e.jhat.which); it != I.name.end() && I.sink)
                for (int d = 0; d < 4; ++d) I.sink(it->second, 5, 1000 + e.jhat.hat * 4 + d, {}, (e.jhat.value & dirs[d]) ? 127 : 0);
            break;
        }
        default:
            break;
        }
    }
}
#else
struct Gamepads::Impl {};
Gamepads::Gamepads(ControlSink) : impl(std::make_unique<Impl>()) {}
Gamepads::~Gamepads() = default;
bool Gamepads::available() const { return false; }
juce::StringArray Gamepads::names() const { return {}; }
void Gamepads::poll() {}
#endif

} // namespace jm
