// jmctl: control Jimmy Mixer from Stream Deck / Companion / scripts. Prints a short label for the key.
//
//   jmctl mute   <channel> [monitor|stream|both] [on|off]   toggle (or set) a mute     -> MUTED / LIVE
//   jmctl level  <channel> <+2|-2|=0> [monitor|stream|both] nudge or set a level      -> +0.0 dB
//   jmctl master-mute  <monitor|stream> [on|off]                                      -> MUTED / LIVE
//   jmctl master-level <monitor|stream> <+2|-2|=0>                                    -> +0.0 dB
//   jmctl app    <app.exe> [channel]      move an app (no channel = next channel)      -> CHANNEL NAME
//   jmctl fx     <channel> <effect name> [on|off]   toggle an effect                  -> ON / OFF
//   jmctl preset <preset name>            apply a preset                              -> PRESET NAME
//   jmctl show                            open the mixer window
//   jmctl status mute <channel> [mix] | level <channel> [mix] | fx <channel> <name> | app <exe> | preset | master <mix>
//
// Talks to the mixer over a private pipe that only your Windows account can open, and checks that the
// program on the other end is running as you before sending anything.

#include "win/PipeCommon.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

std::string esc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += char(c);
    }
    return o;
}

struct Json {
    std::string s = "{";
    Json& add(const char* k, const std::string& v) { sep(); s += "\"" + std::string(k) + "\":\"" + esc(v) + "\""; return *this; }
    Json& num(const char* k, double v) { sep(); char b[64]; snprintf(b, sizeof b, "%.3f", v); s += "\"" + std::string(k) + "\":" + b; return *this; }
    Json& flag(const char* k, bool v) { sep(); s += "\"" + std::string(k) + "\":" + (v ? "true" : "false"); return *this; }
    std::string done() { return s + "}"; }
    void sep() { if (s.size() > 1) s += ","; }
};

std::string utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? size_t(n - 1) : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

bool isMix(const std::string& m) { return m == "monitor" || m == "stream" || m == "both"; }
bool isOnOff(const std::string& m) { return m == "on" || m == "off"; }

int usage() {
    std::fputs("usage: jmctl mute|level|master-mute|master-level|app|fx|preset|show|status ...  (see the top of jmctl.cpp)\n", stderr);
    std::fputs("ERR\n", stdout);
    return 2;
}

/** Returns false if the mixer isn't running. */
bool send(const std::string& request, std::string& reply) {
    const std::wstring name = jm::pipe::pipeName();
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 3; ++attempt) {
        // SECURITY_IDENTIFICATION: the server may learn who we are, but can't act as us.
        h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (h != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_PIPE_BUSY) return false;
        WaitNamedPipeW(name.c_str(), 2000);
    }
    if (h == INVALID_HANDLE_VALUE) return false;
    ULONG serverPid = 0;
    if (!GetNamedPipeServerProcessId(h, &serverPid) || !jm::pipe::sameUser(serverPid)) {
        CloseHandle(h);
        reply = "ERR the pipe isn't owned by your account";
        return true;
    }
    const std::string line = request + "\n";
    DWORD wrote = 0;
    if (!WriteFile(h, line.data(), DWORD(line.size()), &wrote, nullptr)) {
        CloseHandle(h);
        return false;
    }
    char buf[4096];
    DWORD got = 0;
    while (reply.size() < 65536 && reply.find('\n') == std::string::npos && ReadFile(h, buf, sizeof buf, &got, nullptr) && got) reply.append(buf, got);
    CloseHandle(h);
    if (const size_t nl = reply.find('\n'); nl != std::string::npos) reply.resize(nl);
    return true;
}

/** Start the mixer in the tray (it sits next to jmctl.exe). */
bool launchMixer() {
    wchar_t self[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    std::wstring dir(self, n);
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1);
    const std::wstring exe = dir + L"JimmyMixer.exe";
    std::wstring cmd = L"\"" + exe + L"\" --hidden";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, dir.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace

int wmain(int argc, wchar_t** wargv) {
    std::vector<std::string> a;
    for (int i = 1; i < argc; ++i) a.push_back(utf8(wargv[i]));
    if (a.empty()) return usage();
    for (auto& s : a)
        if (s.size() > 200) return usage();
    const std::string cmd = a[0];
    auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string(); };
    Json j;

    if (cmd == "mute") {
        if (arg(1).empty()) return usage();
        j.add("cmd", "channel.mute").add("id", arg(1));
        const std::string mix = isMix(arg(2)) ? arg(2) : "both";
        j.add("mix", mix);
        const std::string set = isOnOff(arg(2)) ? arg(2) : arg(3);
        if (isOnOff(set)) j.flag("mute", set == "on");
    } else if (cmd == "level" || cmd == "master-level") {
        const bool master = cmd == "master-level";
        const std::string target = arg(1), v = arg(2);
        if (target.empty() || v.empty()) return usage();
        char* end = nullptr;
        const double d = std::strtod(v.c_str() + (v[0] == '=' ? 1 : 0), &end);
        if (!end || *end) return usage();
        if (master) j.add("cmd", "master.level").add("mix", target);
        else j.add("cmd", "channel.level").add("id", target).add("mix", isMix(arg(3)) ? arg(3) : "both");
        if (v[0] == '=') j.num("db", d);
        else j.num("delta", d);
    } else if (cmd == "master-mute") {
        if (arg(1).empty()) return usage();
        j.add("cmd", "master.mute").add("mix", arg(1));
        if (isOnOff(arg(2))) j.flag("mute", arg(2) == "on");
    } else if (cmd == "app") {
        if (arg(1).empty()) return usage();
        if (arg(2).empty()) j.add("cmd", "app.cycle").add("exe", arg(1));
        else j.add("cmd", "app.assign").add("exe", arg(1)).add("channel", arg(2));
    } else if (cmd == "fx") {
        if (arg(1).empty() || arg(2).empty()) return usage();
        j.add("cmd", "plugin.bypass").add("channel", arg(1)).add("name", arg(2));
        if (isOnOff(arg(3))) j.flag("bypass", arg(3) == "off");
    } else if (cmd == "preset") {
        std::string name;
        for (size_t i = 1; i < a.size(); ++i) name += (i > 1 ? " " : "") + a[i];
        if (name.empty()) return usage();
        j.add("cmd", "preset.apply").add("name", name);
    } else if (cmd == "show") {
        j.add("cmd", "window.show");
    } else if (cmd == "status") {
        const std::string what = arg(1);
        j.add("cmd", "status").add("what", what == "fx" ? "plugin" : what);
        if (what == "app") j.add("exe", arg(2));
        else if (what == "master") j.add("mix", arg(2));
        else if (what == "fx") j.add("id", arg(2)).add("name", arg(3)).add("mix", "both");
        else if (what != "preset") j.add("id", arg(2)).add("mix", isMix(arg(3)) ? arg(3) : "both");
    } else {
        return usage();
    }

    std::string reply;
    bool up = send(j.done(), reply);
    if (!up && cmd != "status" && launchMixer()) {
        for (int i = 0; i < 25 && !up; ++i) {
            Sleep(200);
            reply.clear();
            up = send(j.done(), reply);
        }
    }
    if (!up) {
        std::fputs("OFFLINE\n", stdout);
        return 3;
    }
    if (reply.rfind("OK", 0) == 0) {
        const std::string label = reply.size() > 3 ? reply.substr(3) : "OK";
        std::fputs((label + "\n").c_str(), stdout);
        return 0;
    }
    std::fputs(("jmctl: " + reply + "\n").c_str(), stderr);
    std::fputs("ERR\n", stdout);
    return 1;
}
