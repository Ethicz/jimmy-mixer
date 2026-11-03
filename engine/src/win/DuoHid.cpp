#include "DuoHid.h"
#include "../DuoProtocol.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
extern "C" { // some SDKs leave these as C declarations
#include <hidsdi.h>
#include <hidpi.h>
}
#include <vector>
#endif

namespace jm::win {

DuoHid::DuoHid(Sink s) : sink(std::move(s)) {}

DuoHid::~DuoHid() {
    quit = true;
    if (thread.joinable()) thread.join();
}

std::string DuoHid::name() const {
    std::lock_guard<std::mutex> l(nameLock);
    return deviceName;
}

#ifndef _WIN32
void DuoHid::poll() {}
void DuoHid::run(void*) {}
#else
namespace {
constexpr USHORT kRodeVid = 0x19F7;

/** The first RODE vendor-defined HID interface, opened read-only and shared. */
HANDLE openRode(USHORT& pid) {
    GUID g;
    HidD_GetHidGuid(&g);
    HDEVINFO set = SetupDiGetClassDevsW(&g, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;
    HANDLE found = INVALID_HANDLE_VALUE;
    SP_DEVICE_INTERFACE_DATA ifd{sizeof(SP_DEVICE_INTERFACE_DATA)};
    for (DWORD i = 0; found == INVALID_HANDLE_VALUE && SetupDiEnumDeviceInterfaces(set, nullptr, &g, i, &ifd); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (!need || need > 4096) continue;
        std::vector<BYTE> buf(need);
        auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
        HANDLE q = CreateFileW(det->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (q == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES at{sizeof(HIDD_ATTRIBUTES)};
        HIDP_CAPS caps{};
        bool ok = HidD_GetAttributes(q, &at) && at.VendorID == kRodeVid;
        if (ok) {
            PHIDP_PREPARSED_DATA pp = nullptr;
            ok = HidD_GetPreparsedData(q, &pp) != FALSE;
            if (ok) { HidP_GetCaps(pp, &caps); HidD_FreePreparsedData(pp); }
            ok = ok && caps.UsagePage == 0xFF00 && caps.InputReportByteLength >= 16;
        }
        CloseHandle(q);
        if (!ok) continue;
        found = CreateFileW(det->DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        pid = at.ProductID;
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}
} // namespace

void DuoHid::poll() {
    if (running || quit) return;
    if (thread.joinable()) thread.join(); // the last connection ended (unplugged)
    USHORT pid = 0;
    HANDLE h = openRode(pid);
    if (h == INVALID_HANDLE_VALUE) return;
    {
        std::lock_guard<std::mutex> l(nameLock);
        deviceName = pid == 0x0095 ? "RODECaster Duo (USB)" : "RODECaster (USB)";
    }
    this->pid = pid;
    running = true;
    thread = std::thread([this, h] { run(h); });
}

void DuoHid::run(void* hv) {
    HANDLE h = static_cast<HANDLE>(hv);
    std::vector<uint8_t> buf(512);
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    duo::Grouper group(pid == 0x0095 ? 13 : 0); // the Duo's sends sit in blocks of 13 (see DuoProtocol.h)
    const std::string dev = name();
    while (!quit && ov.hEvent) {
        ResetEvent(ov.hEvent);
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), DWORD(buf.size()), nullptr, &ov) && GetLastError() != ERROR_IO_PENDING) break;
        while (!quit && WaitForSingleObject(ov.hEvent, 200) == WAIT_TIMEOUT) {}
        if (quit) { CancelIo(h); WaitForSingleObject(ov.hEvent, 500); break; }
        if (!GetOverlappedResult(h, &ov, &got, FALSE)) break; // unplugged
        duo::Prop p;
        if (!duo::parse(buf.data(), got, p)) continue;
        const duo::Event e = duo::interpret(p);
        if (e.kind == duo::Event::None) continue;
        duo::Event ev = e;
        if (!group.take(ev, GetTickCount64())) continue;
        if (sink) sink(dev, ev.kind == duo::Event::Fader ? 2 : 3, int(ev.node), ev.value);
    }
    if (ov.hEvent) CloseHandle(ov.hEvent);
    CloseHandle(h);
    running = false;
}
#endif

} // namespace jm::win
