#include "MixShare.h"

#include <cstdlib>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX // keep windows.h from defining min/max macros
#endif
#include <windows.h>
#include <sddl.h>
#endif

namespace jm::obs {

namespace {
void copyText(char* dst, size_t cap, const juce::String& s) {
    // UTF-8, cut at a character boundary so OBS never sees half a character.
    std::memset(dst, 0, cap);
    size_t used = 0;
    for (auto c : s) {
        const juce::String one = juce::String::charToString(c);
        const size_t n = one.getNumBytesAsUTF8();
        if (used + n >= cap) break;
        std::memcpy(dst + used, one.toRawUTF8(), n);
        used += n;
    }
}
} // namespace

MixShare::~MixShare() { close(); }

bool MixShare::open(int slot, const juce::String& id, const juce::String& name, uint32_t rate) {
    close();
    if (slot < 0 || slot >= JM_MIX_SLOTS) return false;
#ifdef _WIN32
    // Only this Windows account may open it: a DACL with one entry, for our own user.
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    DWORD len = 0;
    GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
    std::vector<BYTE> buf(len ? len : 1);
    const bool gotUser = len && GetTokenInformation(tok, TokenUser, buf.data(), len, &len);
    CloseHandle(tok);
    if (!gotUser) return false;
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid)) return false;
    const std::wstring sddl = std::wstring(L"D:P(A;;GA;;;") + sid + L")";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
    SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
    const std::wstring mapName = L"Local\\JimmyMixer.Mix." + std::to_wstring(slot);
    HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, DWORD(sizeof(jm_mix_shm)), mapName.c_str());
    const DWORD err = GetLastError();
    LocalFree(sd);
    if (!h) return false;
    if (err == ERROR_ALREADY_EXISTS) { // someone else made it first: don't write into something we didn't create
        CloseHandle(h);
        return false;
    }
    void* p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(jm_mix_shm));
    if (!p) {
        CloseHandle(h);
        return false;
    }
    handle = h;
    shm = static_cast<jm_mix_shm*>(p);
#else
    shm = static_cast<jm_mix_shm*>(std::calloc(1, sizeof(jm_mix_shm)));
    if (!shm) return false;
#endif
    slotNo = slot;
    shm->rate = rate;
    shm->channels = 2;
    shm->capacity = JM_MIX_CAPACITY;
    shm->written = 0;
    copyText(shm->id, sizeof(shm->id), id);
    copyText(shm->name, sizeof(shm->name), name);
    shm->live = 1;
    std::atomic_thread_fence(std::memory_order_release);
    shm->version = JM_MIX_VERSION;
    shm->magic = JM_MIX_MAGIC; // last: a reader that sees the magic sees everything above
    return true;
}

void MixShare::setName(const juce::String& id, const juce::String& name) {
    if (!shm) return;
    copyText(shm->id, sizeof(shm->id), id);
    copyText(shm->name, sizeof(shm->name), name);
}

void MixShare::close() {
    if (!shm) return;
    shm->live = 0;
#ifdef _WIN32
    UnmapViewOfFile(shm);
    CloseHandle(static_cast<HANDLE>(handle));
#else
    std::free(shm);
#endif
    shm = nullptr;
    handle = nullptr;
    slotNo = -1;
}

} // namespace jm::obs
