#pragma once
// Shared by the mixer and jmctl: the private pipe's name and the current user's identity.
// The pipe name includes your Windows account SID, and the pipe only accepts your account.
#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <sddl.h>
 #if defined(_MSC_VER)
  #pragma comment(lib, "advapi32.lib")
 #endif
#endif
#include <string>
#include <vector>

namespace jm::pipe {

#ifdef _WIN32
/** "S-1-5-21-..." for the user running this process, empty on failure. */
inline std::wstring currentUserSid() {
    std::wstring out;
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return out;
    DWORD len = 0;
    GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
    std::vector<BYTE> buf(len ? len : 1);
    if (len && GetTokenInformation(tok, TokenUser, buf.data(), len, &len)) {
        LPWSTR s = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &s)) {
            out = s;
            LocalFree(s);
        }
    }
    CloseHandle(tok);
    return out;
}

/** Is the given process running as the same user as us? */
inline bool sameUser(DWORD pid) {
    bool same = false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    HANDLE tok = nullptr;
    if (OpenProcessToken(proc, TOKEN_QUERY, &tok)) {
        DWORD len = 0;
        GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
        std::vector<BYTE> buf(len ? len : 1);
        if (len && GetTokenInformation(tok, TokenUser, buf.data(), len, &len)) {
            LPWSTR s = nullptr;
            if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &s)) {
                same = currentUserSid() == s;
                LocalFree(s);
            }
        }
        CloseHandle(tok);
    }
    CloseHandle(proc);
    return same;
}

inline std::wstring pipeName() { return L"\\\\.\\pipe\\JimmyMixer-" + currentUserSid(); }
#endif

} // namespace jm::pipe
