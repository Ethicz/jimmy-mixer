// Serial boards (Arduino and friends) as controllers. Windows only; other systems get the stubs in
// ControlInputs.cpp. A port is opened only when picked by name in Settings, never by scanning.
#ifdef _WIN32
#include "../ControlInputs.h"
#include "../ControlProtocols.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <initguid.h> // so GUID_DEVCLASS_PORTS is defined here, not just declared
#include <devguid.h>

#include <algorithm>
#include <thread>

namespace jm {

std::vector<SerialPortInfo> listSerialPorts() {
    std::vector<SerialPortInfo> out;
    HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVINFO_DATA d{sizeof(SP_DEVINFO_DATA)};
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d) && out.size() < 64; ++i) {
        HKEY key = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (key == INVALID_HANDLE_VALUE) continue;
        wchar_t port[64] = {};
        DWORD size = sizeof(port) - sizeof(wchar_t), type = 0;
        const bool got = RegQueryValueExW(key, L"PortName", nullptr, &type, reinterpret_cast<BYTE*>(port), &size) == ERROR_SUCCESS && type == REG_SZ;
        RegCloseKey(key);
        if (!got) continue;
        const juce::String p(port);
        if (!p.startsWithIgnoreCase("COM") || !p.substring(3).containsOnly("0123456789")) continue; // LPT and friends aren't ours
        wchar_t name[256] = {};
        if (!SetupDiGetDeviceRegistryPropertyW(set, &d, SPDRP_FRIENDLYNAME, nullptr, reinterpret_cast<BYTE*>(name), sizeof(name) - sizeof(wchar_t), nullptr)) name[0] = 0;
        out.push_back({p.toUpperCase(), name[0] ? juce::String(name) : p});
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}

struct SerialIn::Port {
    juce::String name;
    HANDLE h = INVALID_HANDLE_VALUE;
    std::atomic<bool> quit{false};
    std::thread thread;
    std::mutex lock;
    juce::String state;

    void setState(const juce::String& s) {
        std::lock_guard<std::mutex> l(lock);
        state = s;
    }
    ~Port() {
        quit = true;
        if (h != INVALID_HANDLE_VALUE) CancelIoEx(h, nullptr);
        if (thread.joinable()) thread.join();
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};

SerialIn::SerialIn(ControlSink s) : sink(std::move(s)) {}
SerialIn::~SerialIn() { ports.clear(); }

void SerialIn::configure(const juce::StringArray& wanted, int newBaud) {
    if (newBaud != baud) ports.clear(); // reopen everything at the new speed
    baud = newBaud;
    // Drop ports no longer wanted, and ones that failed or were unplugged, so they're tried again.
    ports.erase(std::remove_if(ports.begin(), ports.end(), [&](const std::unique_ptr<Port>& p) {
                    std::lock_guard<std::mutex> l(p->lock);
                    return !wanted.contains(p->name) || p->state != "Open";
                }),
                ports.end());
    for (auto& name : wanted) {
        if (ports.size() >= 8) break;
        if (!name.startsWith("COM") || !name.substring(3).containsOnly("0123456789") || name.length() > 6) continue;
        bool have = false;
        for (auto& p : ports) have = have || p->name == name;
        if (have) continue;
        auto p = std::make_unique<Port>();
        p->name = name;
        const juce::String path = "\\\\.\\" + name;
        p->h = CreateFileW(path.toWideCharPointer(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (p->h == INVALID_HANDLE_VALUE) {
            p->setState(GetLastError() == ERROR_ACCESS_DENIED ? "In use by another app" : "Couldn't open it");
            ports.push_back(std::move(p));
            continue;
        }
        DCB dcb{};
        dcb.DCBlength = sizeof(dcb);
        GetCommState(p->h, &dcb);
        dcb.BaudRate = DWORD(baud);
        dcb.ByteSize = 8;
        dcb.Parity = NOPARITY;
        dcb.StopBits = ONESTOPBIT;
        dcb.fBinary = TRUE;
        dcb.fDtrControl = DTR_CONTROL_ENABLE; // most boards (Leonardo, Pro Micro) only send with DTR up
        dcb.fRtsControl = RTS_CONTROL_ENABLE;
        dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = dcb.fOutX = dcb.fInX = FALSE;
        COMMTIMEOUTS to{};
        to.ReadIntervalTimeout = 20;
        to.ReadTotalTimeoutConstant = 200; // wake up regularly to check for quit
        if (!SetCommState(p->h, &dcb) || !SetCommTimeouts(p->h, &to)) {
            CloseHandle(p->h);
            p->h = INVALID_HANDLE_VALUE;
            p->setState("Couldn't set it up at " + juce::String(baud) + " baud");
            ports.push_back(std::move(p));
            continue;
        }
        p->setState("Open");
        Port* raw = p.get();
        ControlSink s = sink;
        p->thread = std::thread([raw, s] {
            ctl::SerialLines lines;
            std::vector<ctl::Value> vals;
            char buf[256];
            while (!raw->quit) {
                DWORD got = 0;
                if (!ReadFile(raw->h, buf, sizeof(buf), &got, nullptr)) {
                    if (!raw->quit) raw->setState("Unplugged");
                    break;
                }
                if (!got) continue;
                vals.clear();
                lines.feed(buf, got, vals);
                for (auto& v : vals)
                    if (s) s("Serial " + raw->name, 7, 0, juce::String(v.name), v.value);
            }
        });
        ports.push_back(std::move(p));
    }
}

std::vector<std::pair<juce::String, juce::String>> SerialIn::status() const {
    std::vector<std::pair<juce::String, juce::String>> out;
    for (auto& p : ports) {
        std::lock_guard<std::mutex> l(p->lock);
        out.push_back({p->name, p->state});
    }
    return out;
}

} // namespace jm
#endif
