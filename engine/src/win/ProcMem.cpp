#include "ProcMem.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>

#include <map>

namespace jm::win {

namespace {
// PROCESS_MEMORY_COUNTERS_EX2's layout (Windows 10 21H2 and later), spelled out so older SDKs build too.
struct Counters2 {
    DWORD cb;
    DWORD PageFaultCount;
    SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage, QuotaPeakNonPagedPoolUsage,
        QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage, PrivateWorkingSetSize;
    ULONG64 SharedCommitUsage;
};

double privateMB(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    double mb = 0;
    Counters2 c2{};
    c2.cb = sizeof(c2);
    if (K32GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c2), sizeof(c2)) && c2.PrivateWorkingSetSize)
        mb = double(c2.PrivateWorkingSetSize) / (1024.0 * 1024.0); // what Task Manager shows
    else {
        PROCESS_MEMORY_COUNTERS_EX c{};
        c.cb = sizeof(c);
        if (K32GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof(c)))
            mb = double(c.PrivateUsage) / (1024.0 * 1024.0); // older Windows: committed private memory
    }
    CloseHandle(h);
    return mb;
}
} // namespace

std::vector<ProcMem> processTree() {
    std::vector<ProcMem> out;
    const DWORD self = GetCurrentProcessId();
    std::map<DWORD, std::pair<DWORD, juce::String>> all; // pid -> parent, exe
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{};
        e.dwSize = sizeof(e);
        for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
            all[e.th32ProcessID] = {e.th32ParentProcessID, juce::String(e.szExeFile).toLowerCase()};
        CloseHandle(snap);
    }
    out.push_back({uint32_t(self), all.count(self) ? uint32_t(all[self].first) : 0u, all.count(self) ? all[self].second : juce::String("jimmymixer.exe"), privateMB(self)});
    // Everything below us, breadth first (WebView2's own helpers hang off its browser process).
    for (size_t i = 0; i < out.size() && out.size() < 64; ++i)
        for (auto& [pid, info] : all)
            if (info.first == out[i].pid && pid != out[i].pid && pid != self)
                out.push_back({uint32_t(pid), uint32_t(info.first), info.second, privateMB(pid)});
    return out;
}

} // namespace jm::win

#else // Linux (tests): this process only, resident memory

#include <unistd.h>

namespace jm::win {
std::vector<ProcMem> processTree() {
    long pages = 0, res = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) { if (std::fscanf(f, "%ld %ld", &pages, &res) != 2) res = 0; std::fclose(f); }
    return {{uint32_t(getpid()), uint32_t(getppid()), "jimmymixer", double(res) * double(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0)}};
}
} // namespace jm::win

#endif
