#pragma once
// Windows audio layer (WASAPI). Plain Win32/COM, no JUCE, so it can be checked with any Windows compiler.
// Every stream runs at 48 kHz, 32-bit float, stereo. Windows converts formats and channel counts for us
// (AUTOCONVERTPCM), so any mic, interface, headset or virtual cable works without special cases.

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace jm::win {

constexpr uint32_t kRate = 48000;

struct DeviceInfo {
    std::wstring id;   // stable endpoint id, what we store in settings
    std::wstring name; // "Headphones (RODECaster Duo)"
    bool isDefault = false;
    int channels = 2;  // capture devices: how many channels the device delivers (multitrack interfaces have more)
};

/** Active endpoints. capture = microphones/inputs, otherwise playback devices. */
std::vector<DeviceInfo> listDevices(bool capture);
std::wstring defaultDevice(bool capture);
std::wstring deviceName(const std::wstring& id);
/** Makes a playback/recording device the Windows default for every role (like the Sound panel does). */
bool setDefaultDevice(const std::wstring& id);

/** An app that has an audio session on a given playback device. */
struct AudioSession {
    uint32_t pid = 0;
    std::wstring exe;      // lower-case file name, e.g. "discord.exe"
    std::wstring display;  // name Windows shows, may be empty
    bool active = false;   // currently making sound
    std::wstring path;     // lower-case full path of the .exe (used to recognise games)
};
std::vector<AudioSession> listSessions(const std::wstring& renderDeviceId);
/** Parent process id (0 if unknown). Used to avoid capturing one app twice. */
uint32_t parentPid(uint32_t pid);
/** pid -> parent pid for every running process (one snapshot). */
std::vector<std::pair<uint32_t, uint32_t>> processParents();
std::wstring exeForPid(uint32_t pid);
/** Every running process: pid, parent and lower-case .exe file name (one snapshot). Names come from the snapshot,
    so they're there even for processes we aren't allowed to open (elevated games, anti-cheat). */
struct ProcessRow {
    uint32_t pid = 0, parent = 0;
    std::wstring exe;
};
std::vector<ProcessRow> processTable();
/** Programs with a window on screen, one per .exe, for "Add an app". Windows' own programs are left out. */
struct RunningApp {
    uint32_t pid = 0;
    std::wstring exe, path, title;
};
std::vector<RunningApp> listWindowApps();
/** Send one app's sound to a playback device, the same per-app choice as Windows' Volume mixer
    ("Output device" next to an app). Windows remembers it for that program. False if Windows refused. */
bool sendAppToDevice(uint32_t pid, const std::wstring& renderDeviceId);
/** Lower-case full path of a process's .exe, empty if it can't be read. */
std::wstring exePathForPid(uint32_t pid);

/**
 * A capture stream on its own real-time thread. Sources:
 *  - a recording device (mic / line in / virtual cable output)
 *  - "loopback" of a playback device (everything playing on it)
 *  - one process and its children (Windows 10 build 20348+ / Windows 11): per-app capture without any driver
 * The callback receives interleaved stereo float frames on the capture thread.
 */
class CaptureStream {
public:
    using Sink = std::function<void(const float* frames, uint32_t count, bool silent)>;
    enum class Kind { Device, Loopback, Process };

    /** first < 0: the device's channels mixed down to stereo (Windows does it). Otherwise take `count` (1 or 2)
     *  channels starting at `first` (0-based), e.g. one mic on a multitrack interface. */
    static std::unique_ptr<CaptureStream> device(const std::wstring& id, Sink sink, int first = -1, int count = 2);
    /** Every channel of a device, as peaks about 10 times a second (for "which channel is my mic?"). */
    using Peaks = std::function<void(const std::vector<float>& peaks)>;
    static std::unique_ptr<CaptureStream> probe(const std::wstring& id, Peaks peaks);
    static std::unique_ptr<CaptureStream> loopback(const std::wstring& renderId, Sink sink);
    static std::unique_ptr<CaptureStream> process(uint32_t pid, Sink sink);
    ~CaptureStream();

    bool failed() const { return state.load() == 2; }
    bool running() const { return state.load() == 1; }
    const std::string& error() const { return err; }

private:
    CaptureStream(Kind k, std::wstring id, uint32_t pid, Sink s, int first = -1, int count = 2, Peaks peaks = {});
    std::vector<float> probePk;
    uint32_t probeFrames = 0;
    void run();

    Kind kind;
    std::wstring id;
    uint32_t pid;
    Sink sink;
    int first = -1, count = 2;
    Peaks peaks;
    std::atomic<int> state{0}; // 0 starting, 1 running, 2 failed/stopped
    std::atomic<bool> quit{false};
    std::string err;
    void* wake = nullptr; // HANDLE
    std::thread thread;
};

/**
 * A playback stream on its own real-time thread. The callback must fill `count` interleaved stereo frames.
 * The monitor output's stream is the engine's master clock.
 */
/** Process-wide, call once at start: 1 ms timer precision, and opt out of Windows 11 power throttling
 *  (which coarsens timers and moves work to slow cores when the window is minimized or hidden). */
void preciseTimers();

class RenderStream {
public:
    using Source = std::function<void(float* frames, uint32_t count)>;
    static std::unique_ptr<RenderStream> open(const std::wstring& id, Source source, uint32_t bufferMs);
    ~RenderStream();

    bool failed() const { return state.load() == 2; }
    bool running() const { return state.load() == 1; }
    const std::string& error() const { return err; }
    uint32_t periodFrames() const { return period.load(); }
    /** Times the device found its buffer empty (an audible dropout). Any thread. */
    uint32_t underruns() const { return dry.load(std::memory_order_relaxed); }

private:
    RenderStream(std::wstring id, Source s, uint32_t bufferMs);
    void run();

    std::wstring id;
    Source source;
    uint32_t bufferMs;
    std::atomic<int> state{0};
    std::atomic<bool> quit{false};
    std::atomic<uint32_t> period{480};
    std::atomic<uint32_t> dry{0};
    std::string err;
    void* wake = nullptr;
    std::thread thread;
};

/** Calls `onChange` (from a Windows thread) whenever devices are added, removed, or defaults change. */
class DeviceWatcher {
public:
    explicit DeviceWatcher(std::function<void()> onChange);
    ~DeviceWatcher();

private:
    struct Impl;
    Impl* impl = nullptr;
};

/** Per-thread COM setup (multithreaded apartment). */
struct ComScope {
    ComScope();
    ~ComScope();
    bool ok = false;
};

std::string narrow(const std::wstring& w);
std::wstring widen(const std::string& s);

} // namespace jm::win
