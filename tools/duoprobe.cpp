// DuoProbe: a read-only look at what a RODECaster sends the PC, so Jimmy Mixer can follow its faders.
//
// It lists RODE USB devices (vendor id 19F7) and their HID interfaces, checks every MIDI input, then records
// HID input reports and MIDI messages for about a minute while on-screen prompts ask you to move each fader.
// Everything goes to DuoProbe-log.txt next to this program. It never sends anything to any device: HID handles
// are opened for reading only (shared, so the RODECaster app keeps working) and MIDI inputs are input-only.
#ifndef _WIN32
int main() { return 0; }
#else
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
extern "C" { // some SDKs leave these as C declarations
#include <hidsdi.h>
#include <hidpi.h>
}
#include <mmsystem.h>

#include <atomic>
#include <cstdarg>
#include <cstdlib>
#include <cstdio>
#include <cwchar>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr USHORT kRodeVid = 0x19F7;
std::mutex logLock;
FILE* logFile = nullptr;
ULONGLONG t0 = 0;
std::atomic<int> phase{0};
const char* const kPhases[] = {
    "hands off",
    "FADER 1: move it slowly all the way down, then all the way up, then back to where it was",
    "FADER 2: move it slowly all the way down, then all the way up, then back to where it was",
    "FADER 3: move it slowly all the way down, then all the way up, then back to where it was",
    "FADER 4: move it slowly all the way down, then all the way up, then back to where it was",
    "MUTE: press the mute button above fader 1 twice (mute, then unmute)",
    "hands off",
};
constexpr int kPhaseCount = int(sizeof(kPhases) / sizeof(kPhases[0]));
constexpr int kPhaseSeconds[kPhaseCount] = {5, 12, 12, 12, 12, 8, 5};

void say(const char* fmt, ...) {
    std::lock_guard<std::mutex> g(logLock);
    if (!logFile) return;
    va_list a;
    va_start(a, fmt);
    vfprintf(logFile, fmt, a);
    va_end(a);
    fflush(logFile);
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring regProp(HDEVINFO set, SP_DEVINFO_DATA& d, DWORD prop) {
    wchar_t buf[2048] = {};
    DWORD type = 0;
    if (!SetupDiGetDeviceRegistryPropertyW(set, &d, prop, &type, reinterpret_cast<BYTE*>(buf), sizeof(buf) - sizeof(wchar_t), nullptr)) return {};
    if (type == REG_MULTI_SZ) { // join the list with " | "
        std::wstring out;
        for (const wchar_t* p = buf; *p; p += wcslen(p) + 1) {
            if (!out.empty()) out += L" | ";
            out += p;
        }
        return out;
    }
    return buf;
}

void listRodeDevices() {
    say("\n== RODE devices (any kind) ==\n");
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) { say("  couldn't list devices (%lu)\n", GetLastError()); return; }
    SP_DEVINFO_DATA d{sizeof(SP_DEVINFO_DATA)};
    int found = 0;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); ++i) {
        const std::wstring hw = regProp(set, d, SPDRP_HARDWAREID);
        if (hw.find(L"VID_19F7") == std::wstring::npos && hw.find(L"vid_19f7") == std::wstring::npos) continue;
        ++found;
        wchar_t inst[512] = {};
        SetupDiGetDeviceInstanceIdW(set, &d, inst, 511, nullptr);
        say("  [%d] %s\n      name: %s\n      class: %s   service: %s\n      ids: %s\n", found, narrow(inst).c_str(),
             narrow(regProp(set, d, SPDRP_FRIENDLYNAME).empty() ? regProp(set, d, SPDRP_DEVICEDESC) : regProp(set, d, SPDRP_FRIENDLYNAME)).c_str(),
             narrow(regProp(set, d, SPDRP_CLASS)).c_str(), narrow(regProp(set, d, SPDRP_SERVICE)).c_str(), narrow(hw).c_str());
    }
    if (!found) say("  none found\n");
    SetupDiDestroyDeviceInfoList(set);
}

struct HidDev {
    std::wstring path;
    std::string label;
    USHORT inLen = 0;
    HANDLE h = INVALID_HANDLE_VALUE;
    std::thread reader;
};

std::vector<HidDev*> findRodeHid() {
    std::vector<HidDev*> out;
    say("\n== RODE HID interfaces ==\n");
    GUID g;
    HidD_GetHidGuid(&g);
    HDEVINFO set = SetupDiGetClassDevsW(&g, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) { say("  couldn't list HID interfaces (%lu)\n", GetLastError()); return out; }
    SP_DEVICE_INTERFACE_DATA ifd{sizeof(SP_DEVICE_INTERFACE_DATA)};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &g, i, &ifd); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<BYTE> buf(need);
        auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
        const std::wstring path = det->DevicePath;
        // Access 0 is enough to read attributes and capabilities, and works even when another app has it open.
        HANDLE q = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (q == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES at{sizeof(HIDD_ATTRIBUTES)};
        if (!HidD_GetAttributes(q, &at) || at.VendorID != kRodeVid) { CloseHandle(q); continue; }
        wchar_t prod[256] = {};
        HidD_GetProductString(q, prod, sizeof(prod));
        HIDP_CAPS caps{};
        PHIDP_PREPARSED_DATA pp = nullptr;
        if (HidD_GetPreparsedData(q, &pp)) { HidP_GetCaps(pp, &caps); HidD_FreePreparsedData(pp); }
        CloseHandle(q);
        auto* dev = new HidDev();
        dev->path = path;
        dev->inLen = caps.InputReportByteLength;
        char lbl[512];
        snprintf(lbl, sizeof(lbl), "HID%zu", out.size() + 1);
        dev->label = lbl;
        say("  %s: \"%s\" pid %04X ver %04X usage page %04X usage %04X  in %u / out %u / feature %u bytes\n      %s\n", lbl,
             narrow(prod).c_str(), at.ProductID, at.VersionNumber, caps.UsagePage, caps.Usage, caps.InputReportByteLength,
             caps.OutputReportByteLength, caps.FeatureReportByteLength, narrow(path).c_str());
        out.push_back(dev);
    }
    if (out.empty()) say("  none found\n");
    SetupDiDestroyDeviceInfoList(set);
    return out;
}

std::atomic<bool> quit{false};

void readHid(HidDev* dev) {
    if (!dev->inLen) { say("  %s: no input reports, skipped\n", dev->label.c_str()); return; }
    dev->h = CreateFileW(dev->path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (dev->h == INVALID_HANDLE_VALUE) { say("  %s: couldn't open for reading (error %lu)\n", dev->label.c_str(), GetLastError()); return; }
    say("  %s: listening\n", dev->label.c_str());
    std::vector<BYTE> buf(dev->inLen), last;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    int repeats = 0, lines = 0;
    auto flushRepeats = [&] {
        if (!repeats) return;
        say("    %s  (same as above x%d)\n", dev->label.c_str(), repeats);
        repeats = 0;
    };
    while (!quit) {
        ResetEvent(ov.hEvent);
        DWORD got = 0;
        if (!ReadFile(dev->h, buf.data(), DWORD(buf.size()), nullptr, &ov) && GetLastError() != ERROR_IO_PENDING) {
            say("  %s: read stopped (error %lu)\n", dev->label.c_str(), GetLastError());
            break;
        }
        while (!quit && WaitForSingleObject(ov.hEvent, 200) == WAIT_TIMEOUT) {}
        if (quit) { CancelIo(dev->h); break; }
        if (!GetOverlappedResult(dev->h, &ov, &got, FALSE)) { say("  %s: read failed (error %lu)\n", dev->label.c_str(), GetLastError()); break; }
        std::vector<BYTE> cur(buf.begin(), buf.begin() + got);
        if (cur == last) { ++repeats; continue; }
        flushRepeats();
        last = cur;
        if (++lines > 40000) continue; // keep the file a sensible size
        std::string hex;
        char b[4];
        for (DWORD i = 0; i < got; ++i) { snprintf(b, sizeof(b), "%02X ", cur[i]); hex += b; }
        say("%8llu ms  p%d  %s  %s\n", GetTickCount64() - t0, phase.load(), dev->label.c_str(), hex.c_str());
    }
    flushRepeats();
    CloseHandle(ov.hEvent);
    CloseHandle(dev->h);
}

void CALLBACK midiProc(HMIDIIN, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR) {
    if (msg != MIM_DATA) return;
    const DWORD m = DWORD(p1);
    say("%8llu ms  p%d  MIDI%u  %02X %02X %02X\n", GetTickCount64() - t0, phase.load(), unsigned(inst), m & 0xFF, (m >> 8) & 0xFF, (m >> 16) & 0xFF);
}

std::vector<HMIDIIN> openMidi() {
    std::vector<HMIDIIN> out;
    say("\n== MIDI inputs ==\n");
    const UINT n = midiInGetNumDevs();
    if (!n) say("  none found\n");
    for (UINT i = 0; i < n; ++i) {
        MIDIINCAPSW caps{};
        midiInGetDevCapsW(i, &caps, sizeof(caps));
        HMIDIIN h = nullptr;
        const MMRESULT r = midiInOpen(&h, i, DWORD_PTR(&midiProc), DWORD_PTR(i), CALLBACK_FUNCTION);
        if (r == MMSYSERR_NOERROR) {
            midiInStart(h);
            out.push_back(h);
            say("  MIDI%u: \"%s\" opened, listening\n", i, narrow(caps.szPname).c_str());
        } else {
            say("  MIDI%u: \"%s\" couldn't open (%s)\n", i, narrow(caps.szPname).c_str(),
                 r == MMSYSERR_ALLOCATED ? "another app is using it" : "error");
        }
    }
    return out;
}

} // namespace

int wmain() {
    SetConsoleOutputCP(CP_UTF8);
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring logPath = exe;
    logPath = logPath.substr(0, logPath.find_last_of(L"\\/") + 1) + L"DuoProbe-log.txt";
    if (_wfopen_s(&logFile, logPath.c_str(), L"w") != 0) logFile = nullptr;
    if (!logFile) { wprintf(L"Couldn't write %ls\n", logPath.c_str()); system("pause"); return 1; }
    t0 = GetTickCount64();

    printf("DuoProbe: records what your RODECaster sends the PC. Read-only, sends nothing.\n");
    printf("Keep the RODECaster app open. Follow the prompts below. It takes about a minute.\n\n");
    say("DuoProbe log\n");
    listRodeDevices();
    auto hids = findRodeHid();
    auto midis = openMidi();
    say("\n== Recording (p = prompt number) ==\n");
    for (int i = 0; i < kPhaseCount; ++i) say("  p%d = %s\n", i, kPhases[i]);
    for (auto* d : hids) d->reader = std::thread(readHid, d);

    for (int p = 0; p < kPhaseCount; ++p) {
        phase = p;
        say("%8llu ms  ---- p%d: %s\n", GetTickCount64() - t0, p, kPhases[p]);
        for (int s = kPhaseSeconds[p]; s > 0; --s) {
            printf("\r  %-110s %2ds ", kPhases[p], s);
            fflush(stdout);
            Sleep(1000);
        }
        printf("\r  %-110s done\n", kPhases[p]);
    }

    quit = true;
    for (auto* d : hids) if (d->reader.joinable()) d->reader.join();
    for (auto h : midis) { midiInStop(h); midiInClose(h); }
    say("\nDone.\n");
    fclose(logFile);
    logFile = nullptr;
    printf("\nAll done. Saved %ls\nTell Claude \"done\" and close this window.\n", logPath.c_str());
    system("pause");
    return 0;
}
#endif
