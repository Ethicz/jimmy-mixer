#include "Hid.h"

#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <tlhelp32.h>
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}
#include <algorithm>
#endif

namespace jm::win {

#ifndef _WIN32
struct HidDevice::Impl {};
HidDevice::~HidDevice() = default;
std::vector<HidInfo> hidList(const std::function<bool(uint16_t)>&) { return {}; }
std::unique_ptr<HidDevice> HidDevice::open(const HidInfo&) { return nullptr; }
bool HidDevice::write(const std::vector<uint8_t>&, int) { return false; }
bool HidDevice::setFeature(const std::vector<uint8_t>&) { return false; }
int HidDevice::read(uint8_t*, int, int) { return -1; }
bool processRunning(const wchar_t*) { return false; }
#else

namespace {
juce::String hidString(HANDLE h, BOOLEAN(__stdcall* fn)(HANDLE, PVOID, ULONG)) {
    wchar_t buf[128] = {};
    if (!fn(h, buf, sizeof(buf) - sizeof(wchar_t))) return {};
    buf[127] = 0;
    return juce::String(buf).trim();
}
} // namespace

std::vector<HidInfo> hidList(const std::function<bool(uint16_t)>& wanted) {
    std::vector<HidInfo> out;
    GUID g;
    HidD_GetHidGuid(&g);
    HDEVINFO set = SetupDiGetClassDevsW(&g, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVICE_INTERFACE_DATA ifd{sizeof(SP_DEVICE_INTERFACE_DATA)};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &g, i, &ifd) && i < 1024; ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (!need || need > 4096) continue;
        std::vector<BYTE> buf(need);
        auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
        // No access rights: enough to read the descriptors, and works even for collections Windows keeps for itself.
        HANDLE q = CreateFileW(det->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (q == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES at{sizeof(HIDD_ATTRIBUTES)};
        if (HidD_GetAttributes(q, &at) && wanted(at.VendorID)) {
            HidInfo info;
            info.path = juce::String(det->DevicePath);
            info.vid = at.VendorID;
            info.pid = at.ProductID;
            PHIDP_PREPARSED_DATA pp = nullptr;
            if (HidD_GetPreparsedData(q, &pp)) {
                HIDP_CAPS caps{};
                if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
                    info.usagePage = caps.UsagePage;
                    info.usage = caps.Usage;
                    info.inLen = caps.InputReportByteLength;
                    info.outLen = caps.OutputReportByteLength;
                    info.featLen = caps.FeatureReportByteLength;
                }
                HidD_FreePreparsedData(pp);
            }
            info.serial = hidString(q, HidD_GetSerialNumberString);
            info.product = hidString(q, HidD_GetProductString);
            out.push_back(info);
        }
        CloseHandle(q);
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}

struct HidDevice::Impl {
    HANDLE h = INVALID_HANDLE_VALUE;
    HidInfo info;
    OVERLAPPED rd{}, wr{};
    std::vector<uint8_t> rbuf;
    bool pending = false;
};

HidDevice::~HidDevice() {
    if (!impl) return;
    if (impl->h != INVALID_HANDLE_VALUE) {
        CancelIoEx(impl->h, nullptr);
        DWORD n = 0;
        if (impl->pending) GetOverlappedResult(impl->h, &impl->rd, &n, TRUE);
        CloseHandle(impl->h);
    }
    if (impl->rd.hEvent) CloseHandle(impl->rd.hEvent);
    if (impl->wr.hEvent) CloseHandle(impl->wr.hEvent);
}

std::unique_ptr<HidDevice> HidDevice::open(const HidInfo& info) {
    HANDLE h = CreateFileW(info.path.toWideCharPointer(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    std::unique_ptr<HidDevice> d(new HidDevice());
    d->impl = std::make_unique<Impl>();
    d->impl->h = h;
    d->impl->info = info;
    d->impl->rd.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    d->impl->wr.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    d->impl->rbuf.resize(size_t(std::max(info.inLen, 64)));
    HidD_SetNumInputBuffers(h, 64);
    return d;
}

bool HidDevice::write(const std::vector<uint8_t>& bytes, int timeoutMs) {
    auto& m = *impl;
    std::vector<uint8_t> b(bytes);
    if (m.info.outLen > 0) b.resize(size_t(m.info.outLen), 0);
    ResetEvent(m.wr.hEvent);
    DWORD n = 0;
    if (!WriteFile(m.h, b.data(), DWORD(b.size()), nullptr, &m.wr)) {
        if (GetLastError() != ERROR_IO_PENDING) return false;
        if (WaitForSingleObject(m.wr.hEvent, DWORD(timeoutMs)) != WAIT_OBJECT_0) {
            CancelIoEx(m.h, &m.wr);
            GetOverlappedResult(m.h, &m.wr, &n, TRUE);
            return false;
        }
    }
    return GetOverlappedResult(m.h, &m.wr, &n, FALSE) && n == b.size();
}

bool HidDevice::setFeature(const std::vector<uint8_t>& bytes) {
    std::vector<uint8_t> b(bytes);
    if (impl->info.featLen > 0) b.resize(size_t(impl->info.featLen), 0);
    return HidD_SetFeature(impl->h, b.data(), ULONG(b.size())) != FALSE;
}

int HidDevice::read(uint8_t* buf, int cap, int timeoutMs) {
    auto& m = *impl;
    if (!m.pending) {
        ResetEvent(m.rd.hEvent);
        if (!ReadFile(m.h, m.rbuf.data(), DWORD(m.rbuf.size()), nullptr, &m.rd) && GetLastError() != ERROR_IO_PENDING) return -1;
        m.pending = true;
    }
    if (WaitForSingleObject(m.rd.hEvent, DWORD(timeoutMs)) != WAIT_OBJECT_0) return 0; // stays pending for the next call
    m.pending = false;
    DWORD n = 0;
    if (!GetOverlappedResult(m.h, &m.rd, &n, FALSE)) return -1; // unplugged
    const int got = std::min(int(n), cap);
    std::memcpy(buf, m.rbuf.data(), size_t(got));
    return got;
}

bool processRunning(const wchar_t* exe) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof(PROCESSENTRY32W)};
    bool found = false;
    for (BOOL more = Process32FirstW(snap, &pe); more && !found; more = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, exe) == 0;
    CloseHandle(snap);
    return found;
}
#endif

} // namespace jm::win
