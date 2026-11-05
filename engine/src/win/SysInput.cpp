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
};
bool isModifier(int vk) { return vk == 0x10 || vk == 0x11 || vk == 0x12 || vk == 0x5B; }

int keyCode(const juce::String& raw) {
    const juce::String k = raw.trim();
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
    const juce::String target = t.trim();
    if (isWebAddress(target))
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", target.toWideCharPointer(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    if (!juce::File::isAbsolutePath(target)) return false;
    const juce::File f(target);
    if (!f.exists()) return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", f.getFullPathName().toWideCharPointer(), nullptr,
                                                   f.getParentDirectory().getFullPathName().toWideCharPointer(), SW_SHOWNORMAL)) > 32;
}
#endif

} // namespace jm::win
