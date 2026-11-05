#pragma once
// Minimal Windows HID access for stream controllers: list devices, open one shared, read, write, feature reports.
// Off Windows everything reports "nothing found" (the tests drive decks through a fake transport instead).

#include <JuceHeader.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace jm::win {

struct HidInfo {
    juce::String path, serial, product;
    uint16_t vid = 0, pid = 0, usagePage = 0, usage = 0;
    int inLen = 0, outLen = 0, featLen = 0;
};

/** HID collections whose vendor id passes `wanted`. Opens each one only to read its descriptors. */
std::vector<HidInfo> hidList(const std::function<bool(uint16_t vid)>& wanted);

class HidDevice {
public:
    ~HidDevice();
    /** Opened read/write but shared, so other apps aren't locked out. nullptr if it can't be opened. */
    static std::unique_ptr<HidDevice> open(const HidInfo& info);

    /** Output report; bytes[0] is the report id. Padded to the device's report length. */
    bool write(const std::vector<uint8_t>& bytes, int timeoutMs = 2000);
    bool setFeature(const std::vector<uint8_t>& bytes);
    /** One input report into buf (report id first). >0 bytes, 0 on timeout, -1 when the device is gone. */
    int read(uint8_t* buf, int cap, int timeoutMs);

private:
    HidDevice() = default;
    struct Impl;
    std::unique_ptr<Impl> impl;
};

/** True while a process with this executable name is running (e.g. "StreamDeck.exe"). */
bool processRunning(const wchar_t* exe);

} // namespace jm::win
