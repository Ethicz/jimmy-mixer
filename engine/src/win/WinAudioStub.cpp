// Non-Windows stand-in for WinAudio.cpp, used only by the Linux test build.
// Fake devices: a mic that plays a 440 Hz tone, apps that play 1 kHz, outputs that tick every 10 ms.
#ifndef _WIN32
#include "WinAudio.h"
#include "PipeServer.h"

#include <chrono>
#include <cmath>

namespace jm::win {

static const std::wstring kMic = L"{0.0.1.00000000}.{aaaa}";
static const std::wstring kPhones = L"{0.0.0.00000000}.{bbbb}";
static const std::wstring kSink = L"{0.0.0.00000000}.{cccc}";
static const std::wstring kCable = L"{0.0.0.00000000}.{dddd}";
static const std::wstring kSpeakers = L"{0.0.0.00000000}.{eeee}";
static const std::wstring kMulti = L"{0.0.1.00000000}.{ffff}"; // a 6-channel "multitrack" input

std::atomic<float> stubMonitorPeak{0}, stubStreamPeak{0}, stubSpeakersPeak{0};
std::atomic<bool> stubCableBroken{false}; // tests: the cable output fails like a removed device
std::atomic<int> stubPhonesOpens{0}, stubCableOpens{0};

ComScope::ComScope() { ok = true; }
ComScope::~ComScope() {}
std::string narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

std::vector<DeviceInfo> listDevices(bool capture) {
    if (capture) return {{kMic, L"Test Mic", true, 2}, {kMulti, L"Test Multitrack", false, 6}};
    return {{kPhones, L"Test Headphones", true}, {kSink, L"Test Sink", false}, {kCable, L"Test Cable", false}, {kSpeakers, L"Test Speakers", false}};
}
std::wstring defaultDevice(bool capture) { return capture ? kMic : kPhones; }
std::wstring deviceName(const std::wstring& id) {
    for (bool c : {true, false})
        for (auto& d : listDevices(c))
            if (d.id == id) return d.name;
    return {};
}
bool setDefaultDevice(const std::wstring&) { return true; }
std::vector<AudioSession> listSessions(const std::wstring& id) {
    if (id == kPhones) return {{5252, L"lis-win64-shipping.exe", L"", true, L"c:\\games\\life is strange\\lis-win64-shipping.exe"}}; // plays straight to headphones
    if (id != kSink) return {};
    return {{4242, L"spotify.exe", L"Spotify", true, L"c:\\users\\test\\appdata\\roaming\\spotify\\spotify.exe"},
            {4343, L"game.exe", L"", true, L"c:\\program files (x86)\\steam\\steamapps\\common\\game\\game.exe"},
            {4344, L"helper.exe", L"", true, L"c:\\program files (x86)\\steam\\steamapps\\common\\game\\helper.exe"}};
}
std::vector<std::pair<uint32_t, uint32_t>> processParents() { return {{4242, 1}, {4343, 1}, {4344, 4343}}; }
uint32_t parentPid(uint32_t) { return 0; }
std::vector<ProcessRow> processTable() { return {{4242, 1, L"spotify.exe"}, {4343, 1, L"game.exe"}, {4344, 4343, L"helper.exe"}, {5151, 1, L"steam.exe"}, {5252, 5151, L"lis-win64-shipping.exe"}}; }
std::vector<RunningApp> listWindowApps() {
    return {{4242, L"spotify.exe", L"c:\\users\\test\\appdata\\roaming\\spotify\\spotify.exe", L"Spotify"},
            {5252, L"lis-win64-shipping.exe", L"c:\\games\\life is strange\\lis-win64-shipping.exe", L"Life is Strange"},
            {6161, L"obs64.exe", L"c:\\program files\\obs-studio\\bin\\64bit\\obs64.exe", L"OBS 30.2"}};
}
std::vector<std::pair<uint32_t, uint32_t>> stubRouted; // tests: apps sent to a device
bool sendAppToDevice(uint32_t pid, const std::wstring&) { stubRouted.push_back({pid, 0}); return true; }
std::wstring exeForPid(uint32_t) { return {}; }
std::wstring exePathForPid(uint32_t) { return {}; }

CaptureStream::CaptureStream(Kind k, std::wstring i, uint32_t p, Sink s, int f, int n, Peaks pk)
    : kind(k), id(std::move(i)), pid(p), sink(std::move(s)), first(f), count(n), peaks(std::move(pk)) {
    thread = std::thread([this] { run(); });
}
std::unique_ptr<CaptureStream> CaptureStream::device(const std::wstring& id, Sink s, int first, int count) { return std::unique_ptr<CaptureStream>(new CaptureStream(Kind::Device, id, 0, std::move(s), first, count)); }
std::unique_ptr<CaptureStream> CaptureStream::probe(const std::wstring& id, Peaks p) { return std::unique_ptr<CaptureStream>(new CaptureStream(Kind::Device, id, 0, [](const float*, uint32_t, bool) {}, -2, 2, std::move(p))); }
std::unique_ptr<CaptureStream> CaptureStream::loopback(const std::wstring& id, Sink s) { return std::unique_ptr<CaptureStream>(new CaptureStream(Kind::Loopback, id, 0, std::move(s))); }
std::unique_ptr<CaptureStream> CaptureStream::process(uint32_t pid, Sink s) { return std::unique_ptr<CaptureStream>(new CaptureStream(Kind::Process, {}, pid, std::move(s))); }
CaptureStream::~CaptureStream() {
    quit = true;
    if (thread.joinable()) thread.join();
}
void CaptureStream::run() {
    if (kind == Kind::Device && id == kMulti) { // channels 1-2: a "main mix" at 0.1, channel 3: the mic at 0.5, the rest silent
        state = 1;
        double ph = 0;
        float buf[480 * 2];
        auto next = std::chrono::steady_clock::now();
        while (!quit) {
            float ch[6] = {};
            std::vector<float> pk(6, 0.0f);
            for (int i = 0; i < 480; ++i) {
                const float s = float(std::sin(ph));
                ph += 2 * M_PI * 220.0 / kRate;
                ch[0] = ch[1] = 0.1f * s;
                ch[2] = 0.5f * s;
                for (int c = 0; c < 6; ++c) pk[size_t(c)] = std::max(pk[size_t(c)], std::abs(ch[c]));
                const int a = first < 0 ? 0 : first, b = count == 2 ? a + 1 : a;
                buf[i * 2] = first < 0 ? 0.1f * s + 0.5f * s * 0.5f : ch[a]; // "Windows downmix" when nothing is picked
                buf[i * 2 + 1] = first < 0 ? buf[i * 2] : ch[b];
            }
            if (first == -2) { if (peaks) peaks(pk); }
            else sink(buf, 480, false);
            next += std::chrono::milliseconds(10);
            std::this_thread::sleep_until(next);
        }
        state = 2;
        return;
    }
    if (kind == Kind::Device && id != kMic) {
        err = "Device not found";
        state = 2;
        return;
    }
    state = 1;
    const double f = kind == Kind::Device ? 440.0 : 1000.0;
    double ph = 0;
    float buf[480 * 2];
    auto next = std::chrono::steady_clock::now();
    while (!quit) {
        for (int i = 0; i < 480; ++i) {
            const float v = kind == Kind::Loopback ? 0.0f : 0.25f * float(std::sin(ph));
            ph += 2 * M_PI * f / kRate;
            buf[i * 2] = buf[i * 2 + 1] = v;
        }
        sink(buf, 480, false);
        next += std::chrono::milliseconds(10);
        std::this_thread::sleep_until(next);
    }
    state = 2;
}

RenderStream::RenderStream(std::wstring i, Source s, uint32_t ms) : id(std::move(i)), source(std::move(s)), bufferMs(ms) {
    if (id == kPhones) ++stubPhonesOpens;
    if (id == kCable) ++stubCableOpens;
    thread = std::thread([this] { run(); });
}
std::unique_ptr<RenderStream> RenderStream::open(const std::wstring& id, Source s, uint32_t ms) { return std::unique_ptr<RenderStream>(new RenderStream(id, std::move(s), ms)); }
RenderStream::~RenderStream() {
    quit = true;
    if (thread.joinable()) thread.join();
}
void RenderStream::run() {
    state = 1;
    float buf[480 * 2];
    auto next = std::chrono::steady_clock::now();
    while (!quit) {
        if (id == kCable && stubCableBroken) {
            err = "Device not found";
            state = 2;
            return;
        }
        source(buf, 480);
        float pk = 0;
        for (float v : buf) pk = std::max(pk, std::abs(v));
        (id == kPhones ? stubMonitorPeak : id == kSpeakers ? stubSpeakersPeak : stubStreamPeak).store(pk);
        next += std::chrono::milliseconds(10);
        std::this_thread::sleep_until(next);
    }
    state = 2;
}

DeviceWatcher::DeviceWatcher(std::function<void()>) {}
DeviceWatcher::~DeviceWatcher() {}

void preciseTimers() {}

} // namespace jm::win
#endif
