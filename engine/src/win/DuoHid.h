#pragma once
// Follows a RODECaster Duo / Pro II's faders and mute buttons over its USB control (HID) interface.
// Read-only: the interface is opened for reading, shared, so the RODECaster app keeps working, and nothing is
// ever sent to the device. See DuoProtocol.h for what the reports mean.
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace jm::win {

class DuoHid {
public:
    /** kind: 2 fader (value 0-127), 3 mute (127 muted, 0 live). node: the channel's id on the device. */
    using Sink = std::function<void(const std::string& device, int kind, int node, int value)>;
    explicit DuoHid(Sink sink);
    ~DuoHid();
    /** Call every few seconds: connects when a RODECaster is plugged in, reconnects after it comes back. */
    void poll();
    bool connected() const { return running.load(); }
    std::string name() const;

private:
    void run(void* handle);
    Sink sink;
    std::atomic<bool> running{false}, quit{false};
    std::thread thread;
    mutable std::mutex nameLock;
    std::string deviceName;
    std::atomic<int> pid{0};
};

} // namespace jm::win
