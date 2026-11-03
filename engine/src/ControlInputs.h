#pragma once
// "Anything can be a controller": game controllers / joysticks / button boxes (SDL3), OSC over the network,
// and serial boards. Each turns its input into the same event as MIDI does (device, control, value 0-127),
// so everything is mapped the same way in Hardware controls.
//
// Safety: OSC is off until turned on, listens on this PC only unless "other devices on my network" is on,
// and then still only accepts senders with a private (home network) address. Serial ports are only opened
// when picked by name, so a 3D printer or anything else on a COM port is never touched.
#include <JuceHeader.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace jm {

/** device, type (4 axis, 5 button, 6 OSC, 7 serial), number, address (OSC / serial name), value 0-127 */
using ControlSink = std::function<void(const juce::String& device, int type, int number, const juce::String& address, int value)>;

// ---- OSC ----------------------------------------------------------------------------------------
class OscIn final : private juce::Thread {
public:
    explicit OscIn(ControlSink sink);
    ~OscIn() override;
    /** port 1024-65535. lan: also accept other devices on the home network. port 0 stops it. */
    void configure(int port, bool lan);
    juce::String status() const;
    /** True for addresses a home network uses (and this PC). */
    static bool privateAddress(const juce::String& ip);

private:
    void run() override;
    ControlSink sink;
    std::unique_ptr<juce::DatagramSocket> socket;
    int port = 0;
    bool lan = false;
    mutable std::mutex lock;
    juce::String state;
};

// ---- serial ---------------------------------------------------------------------------------------
struct SerialPortInfo {
    juce::String port; // "COM5"
    juce::String name; // "Arduino Uno (COM5)"
};
std::vector<SerialPortInfo> listSerialPorts();

class SerialIn {
public:
    explicit SerialIn(ControlSink sink);
    ~SerialIn();
    /** Opens exactly these ports (and closes any others). */
    void configure(const juce::StringArray& ports, int baud);
    /** port -> "open" or why it isn't */
    std::vector<std::pair<juce::String, juce::String>> status() const;

private:
    struct Port;
    ControlSink sink;
    std::vector<std::unique_ptr<Port>> ports;
    int baud = 115200;
};

// ---- game controllers, joysticks, button boxes ---------------------------------------------------
class Gamepads {
public:
    explicit Gamepads(ControlSink sink);
    ~Gamepads();
    /** Call often (the mixer's 30 Hz timer): reads what moved since last time. */
    void poll();
    juce::StringArray names() const;
    bool available() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace jm
