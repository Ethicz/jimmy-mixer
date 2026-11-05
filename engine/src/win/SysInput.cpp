#include "SysInput.h"

#include <algorithm>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <psapi.h>
#endif

namespace jm::win {

namespace {
struct Named {
    const char* name;
    int vk;
};
// Windows virtual-key codes (winuser.h), spelled out so the parser also builds and tests on Linux.
const Named kNames[] = {
    {"Ctrl", 0x11}, {"Control", 0x11}, {"Shift", 0x10}, {"Alt", 0x12}, {"Win", 0x5B}, {"Windows", 0x5B},
    {"Enter", 0x0D}, {"Return", 0x0D}, {"Tab", 0x09}, {"Esc", 0x1B}, {"Escape", 0x1B}, {"Space", 0x20}, {"Backspace", 0x08},
    {"Delete", 0x2E}, {"Del", 0x2E}, {"Insert", 0x2D}, {"Ins", 0x2D}, {"Home", 0x24}, {"End", 0x23}, {"PageUp", 0x21},
    {"PgUp", 0x21}, {"PageDown", 0x22}, {"PgDn", 0x22}, {"Up", 0x26}, {"Down", 0x28}, {"Left", 0x25}, {"Right", 0x27},
    {"PrintScreen", 0x2C}, {"PrtSc", 0x2C}, {"Pause", 0x13}, {"ScrollLock", 0x91}, {"NumLock", 0x90}, {"CapsLock", 0x14},
    {"Menu", 0x5D}, {"NumpadAdd", 0x6B}, {"NumpadSubtract", 0x6D}, {"NumpadMultiply", 0x6A}, {"NumpadDivide", 0x6F},
    {"NumpadDecimal", 0x6E}, {"Plus", 0xBB}, {"Minus", 0xBD}, {"Comma", 0xBC}, {"Period", 0xBE},
    {";", 0xBA}, {"=", 0xBB}, {",", 0xBC}, {"-", 0xBD}, {".", 0xBE}, {"/", 0xBF}, {"`", 0xC0}, {"[", 0xDB}, {"\\", 0xDC},
    {"]", 0xDD}, {"'", 0xDE},
    // Super Macro and other spellings
    {"LCtrl", 0xA2}, {"RCtrl", 0xA3}, {"LShift", 0xA0}, {"RShift", 0xA1}, {"LAlt", 0xA4}, {"RAlt", 0xA5}, {"LMenu", 0xA4},
    {"RMenu", 0xA5}, {"LWin", 0x5B}, {"RWin", 0x5C}, {"Back", 0x08}, {"Prior", 0x21}, {"Next", 0x22}, {"Snapshot", 0x2C},
    {"Capital", 0x14}, {"Scroll", 0x91}, {"Apps", 0x5D}, {"Add", 0x6B}, {"Subtract", 0x6D}, {"Multiply", 0x6A}, {"Divide", 0x6F},
    {"Decimal", 0x6E}, {"OEM_Plus", 0xBB}, {"OEM_Minus", 0xBD}, {"OEM_Comma", 0xBC}, {"OEM_Period", 0xBE}, {"OEM_1", 0xBA},
    {"OEM_2", 0xBF}, {"OEM_3", 0xC0}, {"OEM_4", 0xDB}, {"OEM_5", 0xDC}, {"OEM_6", 0xDD}, {"OEM_7", 0xDE}, {"OEM_8", 0xDF},
    {"OEM_102", 0xE2}, {"Media_Play_Pause", 0xB3}, {"Media_Next_Track", 0xB0}, {"Media_Prev_Track", 0xB1}, {"Media_Stop", 0xB2},
    {"Volume_Mute", 0xAD}, {"Volume_Down", 0xAE}, {"Volume_Up", 0xAF}, {"Browser_Back", 0xA6}, {"Browser_Forward", 0xA7},
    {"Browser_Refresh", 0xA8}, {"Browser_Home", 0xAC}, {"Launch_Mail", 0xB4}, {"Sleep", 0x5F},
};
bool isModifier(int vk) { return vk == 0x10 || vk == 0x11 || vk == 0x12 || vk == 0x5B || vk == 0x5C || (vk >= 0xA0 && vk <= 0xA5); }

int keyCode(const juce::String& raw) {
    juce::String k = raw.trim();
    if (k.startsWithIgnoreCase("VK_")) k = k.substring(3);
    if (k.isEmpty()) return 0;
    for (auto& n : kNames)
        if (k.equalsIgnoreCase(n.name)) return n.vk;
    if (k.length() == 1) {
        const auto c = juce::CharacterFunctions::toUpperCase(k[0]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return int(c);
    }
    if ((k[0] == 'F' || k[0] == 'f') && k.length() <= 3) {
        const int n = k.substring(1).getIntValue();
        if (n >= 1 && n <= 24 && k.substring(1).containsOnly("0123456789")) return 0x70 + n - 1;
    }
    if (k.startsWithIgnoreCase("Numpad") && k.length() == 7 && juce::CharacterFunctions::isDigit(k[6])) return 0x60 + (k[6] - '0');
    return 0;
}
juce::String keyName(int vk) {
    if (vk >= 'A' && vk <= 'Z') return juce::String::charToString(juce::juce_wchar(vk));
    if (vk >= '0' && vk <= '9') return juce::String::charToString(juce::juce_wchar(vk));
    if (vk >= 0x70 && vk <= 0x87) return "F" + juce::String(vk - 0x70 + 1);
    if (vk >= 0x60 && vk <= 0x69) return "Numpad" + juce::String(vk - 0x60);
    for (auto& n : kNames)
        if (n.vk == vk) return n.name;
    return {};
}
} // namespace

int keyCodeOf(const juce::String& name) { return keyCode(name); }
juce::String keyNameOf(int vk) {
    switch (vk) { // the left/right variants read as the plain key in a combo
        case 0xA0: case 0xA1: return "Shift";
        case 0xA2: case 0xA3: return "Ctrl";
        case 0xA4: case 0xA5: return "Alt";
        case 0x5C: return "Win";
        default: return keyName(vk);
    }
}

std::vector<int> parseCombo(const juce::String& combo) {
    std::vector<int> out;
    juce::StringArray parts;
    // "+" is a separator, except a trailing "Ctrl++" which means the plus key.
    juce::String s = combo.trim();
    if (s.isEmpty() || s.length() > 80) return {};
    if (s.endsWith("++")) s = s.dropLastCharacters(1) + "Plus";
    parts.addTokens(s, "+", "");
    int keys = 0;
    for (auto& p : parts) {
        const int vk = keyCode(p);
        if (!vk) return {};
        if (std::find(out.begin(), out.end(), vk) != out.end()) continue;
        out.push_back(vk);
        keys += isModifier(vk) ? 0 : 1;
    }
    if (out.size() > 6) return {};
    // Modifiers first, in a fixed order, so "M+Ctrl" behaves like "Ctrl+M".
    std::stable_sort(out.begin(), out.end(), [](int a, int b) { return isModifier(a) && !isModifier(b); });
    return out;
}

juce::String comboText(const juce::String& combo) {
    const auto v = parseCombo(combo);
    juce::StringArray names;
    for (int vk : v) names.add(keyName(vk));
    return names.joinIntoString("+");
}

bool isAppLink(const juce::String& t) {
    static const juce::StringArray schemes{"spotify:", "steam:", "discord:", "ms-settings:", "microsoft-edge:", "mailto:", "obsidian:", "slack:",
                                           "zoommtg:", "msteams:", "ms-windows-store:", "calculator:"};
    const juce::String s = t.trim();
    if (s.length() > 1000 || s.containsAnyOf("\r\n\t\"<>") || s.containsChar(' ')) return false;
    for (auto& sc : schemes)
        if (s.startsWithIgnoreCase(sc)) return true;
    return false;
}

bool isProgramName(const juce::String& t) {
    const juce::String s = t.trim();
    return s.isNotEmpty() && s.length() <= 64 && s.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.")
           && !s.startsWith(".") && !s.contains("..");
}

bool isWebAddress(const juce::String& t) {
    const juce::URL u(t.trim());
    return (t.trim().startsWithIgnoreCase("https://") || t.trim().startsWithIgnoreCase("http://")) && u.getDomain().isNotEmpty()
           && !t.containsAnyOf("\r\n\t\"<>");
}

#ifndef _WIN32
void sendKeys(const std::vector<int>&, bool, bool) {}
void typeText(const juce::String&) {}
bool mediaKey(const juce::String&) { return false; }
bool openTarget(const juce::String&) { return false; }
void mouse(const juce::String&, int, int) {}
bool closeApp(const juce::String&) { return false; }
void lockPc() {}
void screensOff() {}
juce::String foregroundExe() { return {}; }
float cpuPercent() { return 0; }
float ramPercent() { return 0; }
#else
namespace {
bool extended(int vk) {
    switch (vk) {
        case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28:
        case 0x2C: case 0x2D: case 0x2E: case 0x5B: case 0x5D: case 0x6F: case 0x90: return true;
        default: return false;
    }
}
INPUT key(int vk, bool up) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = WORD(vk);
    in.ki.wScan = WORD(MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC));
    in.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (extended(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    return in;
}
} // namespace

void sendKeys(const std::vector<int>& vks, bool down, bool up) {
    std::vector<INPUT> ins;
    if (down)
        for (int vk : vks) ins.push_back(key(vk, false));
    if (up)
        for (auto it = vks.rbegin(); it != vks.rend(); ++it) ins.push_back(key(*it, true));
    if (!ins.empty()) SendInput(UINT(ins.size()), ins.data(), sizeof(INPUT));
}

void typeText(const juce::String& text) {
    std::vector<INPUT> ins;
    for (const wchar_t* p = text.toWideCharPointer(); *p; ++p) {
        if (*p == L'\r') continue;
        if (*p == L'\n') {
            ins.push_back(key(VK_RETURN, false));
            ins.push_back(key(VK_RETURN, true));
            continue;
        }
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wScan = *p;
        in.ki.dwFlags = KEYEVENTF_UNICODE;
        ins.push_back(in);
        in.ki.dwFlags |= KEYEVENTF_KEYUP;
        ins.push_back(in);
    }
    if (!ins.empty()) SendInput(UINT(ins.size()), ins.data(), sizeof(INPUT));
}

bool mediaKey(const juce::String& w) {
    int vk = 0;
    if (w == "playpause") vk = VK_MEDIA_PLAY_PAUSE;
    else if (w == "next") vk = VK_MEDIA_NEXT_TRACK;
    else if (w == "previous") vk = VK_MEDIA_PREV_TRACK;
    else if (w == "stop") vk = VK_MEDIA_STOP;
    else if (w == "volup") vk = VK_VOLUME_UP;
    else if (w == "voldown") vk = VK_VOLUME_DOWN;
    else if (w == "mute") vk = VK_VOLUME_MUTE;
    if (!vk) return false;
    sendKeys({vk}, true, true);
    return true;
}

bool openTarget(const juce::String& t) {
    juce::String target = t.trim();
    if (target.length() > 2 && target.startsWithChar('"') && target.endsWithChar('"')) target = target.substring(1, target.length() - 1);
    if (isWebAddress(target) || isAppLink(target) || isProgramName(target))
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", target.toWideCharPointer(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    if (!juce::File::isAbsolutePath(target)) return false;
    const juce::File f(target);
    if (!f.exists()) return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", f.getFullPathName().toWideCharPointer(), nullptr,
                                                   f.getParentDirectory().getFullPathName().toWideCharPointer(), SW_SHOWNORMAL)) > 32;
}

void mouse(const juce::String& w, int x, int y) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    auto send = [&](DWORD flags, DWORD data = 0) {
        in.mi.dwFlags = flags;
        in.mi.mouseData = data;
        SendInput(1, &in, sizeof(INPUT));
    };
    if (w == "left") { send(MOUSEEVENTF_LEFTDOWN); send(MOUSEEVENTF_LEFTUP); }
    else if (w == "right") { send(MOUSEEVENTF_RIGHTDOWN); send(MOUSEEVENTF_RIGHTUP); }
    else if (w == "middle") { send(MOUSEEVENTF_MIDDLEDOWN); send(MOUSEEVENTF_MIDDLEUP); }
    else if (w == "x1") { send(MOUSEEVENTF_XDOWN, XBUTTON1); send(MOUSEEVENTF_XUP, XBUTTON1); }
    else if (w == "x2") { send(MOUSEEVENTF_XDOWN, XBUTTON2); send(MOUSEEVENTF_XUP, XBUTTON2); }
    else if (w == "leftdouble") { for (int i = 0; i < 2; ++i) { send(MOUSEEVENTF_LEFTDOWN); send(MOUSEEVENTF_LEFTUP); } }
    else if (w == "rightdouble") { for (int i = 0; i < 2; ++i) { send(MOUSEEVENTF_RIGHTDOWN); send(MOUSEEVENTF_RIGHTUP); } }
    else if (w == "leftdown") send(MOUSEEVENTF_LEFTDOWN);
    else if (w == "leftup") send(MOUSEEVENTF_LEFTUP);
    else if (w == "rightdown") send(MOUSEEVENTF_RIGHTDOWN);
    else if (w == "rightup") send(MOUSEEVENTF_RIGHTUP);
    else if (w == "middledown") send(MOUSEEVENTF_MIDDLEDOWN);
    else if (w == "middleup") send(MOUSEEVENTF_MIDDLEUP);
    else if (w == "scroll") send(MOUSEEVENTF_WHEEL, DWORD(WHEEL_DELTA * juce::jlimit(-50, 50, x)));
    else if (w == "hscroll") send(MOUSEEVENTF_HWHEEL, DWORD(WHEEL_DELTA * juce::jlimit(-50, 50, x)));
    else if (w == "move") {
        in.mi.dx = x;
        in.mi.dy = y;
        send(MOUSEEVENTF_MOVE);
    } else if (w == "moveto") SetCursorPos(x, y);
}

namespace {
juce::String exeOf(DWORD pid) {
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return {};
    wchar_t buf[MAX_PATH] = {};
    DWORD n = MAX_PATH;
    juce::String out;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) out = juce::File(juce::String(buf)).getFileName().toLowerCase();
    CloseHandle(p);
    return out;
}
struct CloseCtx {
    juce::String exe;
    int closed = 0;
};
BOOL CALLBACK closeEach(HWND h, LPARAM lp) {
    auto* ctx = reinterpret_cast<CloseCtx*>(lp);
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) != nullptr) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid && pid != GetCurrentProcessId() && exeOf(pid) == ctx->exe) {
        PostMessageW(h, WM_CLOSE, 0, 0);
        ++ctx->closed;
    }
    return TRUE;
}
} // namespace

bool closeApp(const juce::String& exe) {
    CloseCtx ctx{exe.trim().toLowerCase()};
    if (ctx.exe.isEmpty() || ctx.exe == "jimmymixer.exe") return false;
    EnumWindows(closeEach, reinterpret_cast<LPARAM>(&ctx));
    return ctx.closed > 0;
}

void lockPc() { LockWorkStation(); }
void screensOff() { PostMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2); }

juce::String foregroundExe() {
    HWND h = GetForegroundWindow();
    if (!h) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid ? exeOf(pid) : juce::String();
}

float cpuPercent() {
    static ULONGLONG lastIdle = 0, lastTotal = 0;
    FILETIME idle, kernel, user;
    if (!GetSystemTimes(&idle, &kernel, &user)) return 0;
    auto u64 = [](FILETIME f) { return (ULONGLONG(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    const ULONGLONG i = u64(idle), total = u64(kernel) + u64(user); // kernel time includes idle time
    const ULONGLONG di = i - lastIdle, dt = total - lastTotal;
    lastIdle = i;
    lastTotal = total;
    return dt ? float(100.0 * double(dt - di) / double(dt)) : 0.0f;
}

float ramPercent() {
    MEMORYSTATUSEX m{sizeof(MEMORYSTATUSEX)};
    return GlobalMemoryStatusEx(&m) ? float(m.dwMemoryLoad) : 0.0f;
}
#endif

} // namespace jm::win
