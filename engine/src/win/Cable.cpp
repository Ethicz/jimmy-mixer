#include "Cable.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#endif

namespace jm::win {

juce::File bundledCableSetup() {
    const juce::File dir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory().getChildFile("VB-CABLE");
    if (!dir.isDirectory()) return {};
    // The pack is flat today; also look one folder down in case VB-Audio nests it later.
    auto found = dir.findChildFiles(juce::File::findFiles, true, "VBCABLE_Setup_x64.exe");
    for (auto& f : found)
        if (f.getParentDirectory() == dir || f.getParentDirectory().getParentDirectory() == dir) return f;
    return {};
}

#ifdef _WIN32
namespace {

/** Signer's display name if `file` (opened as `h`) has a valid Authenticode signature, else empty. */
juce::String trustedSigner(const std::wstring& file, HANDLE h) {
    WINTRUST_FILE_INFO fi{};
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = file.c_str();
    fi.hFile = h;
    WINTRUST_DATA wd{};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE; // revocation needs the network; chain and expiry are still checked
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);

    juce::String name;
    if (status == ERROR_SUCCESS) {
        if (CRYPT_PROVIDER_DATA* pd = WTHelperProvDataFromStateData(wd.hWVTStateData))
            if (CRYPT_PROVIDER_SGNR* sg = WTHelperGetProvSignerFromChain(pd, 0, FALSE, 0))
                if (CRYPT_PROVIDER_CERT* c = WTHelperGetProvCertFromChain(sg, 0)) {
                    wchar_t buf[256] = {};
                    if (CertGetNameStringW(c->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, buf, 256) > 1) name = juce::String(buf);
                }
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    return name;
}

bool isVbAudio(const juce::String& signer) {
    // VB-Audio's code-signing certificates: "BUREL VINCENT Entrepreneur individuel" and the older "Vincent Burel".
    const juce::String s = signer.toLowerCase();
    return s.contains("burel vincent") || s.contains("vincent burel");
}

} // namespace

CableResult installCable(juce::String& detail) {
    const juce::File setup = bundledCableSetup();
    if (!setup.existsAsFile()) {
        detail = "VB-CABLE isn't included with this copy of Jimmy Mixer.";
        return CableResult::Missing;
    }
    const std::wstring path = setup.getFullPathName().toWideCharPointer();
    const std::wstring dir = setup.getParentDirectory().getFullPathName().toWideCharPointer();

    // Read-only share mode: nobody can modify, replace or delete the file while we hold it.
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        detail = "Couldn't open the VB-CABLE setup.";
        return CableResult::Failed;
    }
    const juce::String signer = trustedSigner(path, h);
    if (!isVbAudio(signer)) {
        CloseHandle(h);
        detail = signer.isEmpty() ? "The VB-CABLE setup isn't validly signed, so it wasn't run." : "The VB-CABLE setup is signed by \"" + signer + "\", not VB-Audio, so it wasn't run.";
        return CableResult::Untrusted;
    }

    SHELLEXECUTEINFOW se{};
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    se.lpVerb = L"runas"; // Windows' admin prompt; drivers need it
    se.lpFile = path.c_str();
    se.lpParameters = L"-i -h"; // install, no setup window (Windows still shows its driver trust prompt)
    se.lpDirectory = dir.c_str();
    se.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&se)) {
        const DWORD e = GetLastError();
        CloseHandle(h);
        if (e == ERROR_CANCELLED) {
            detail = "The admin prompt was declined.";
            return CableResult::Cancelled;
        }
        detail = "Windows couldn't start the VB-CABLE setup (error " + juce::String(int(e)) + ").";
        return CableResult::Failed;
    }
    CableResult r = CableResult::Installed;
    if (se.hProcess) {
        if (WaitForSingleObject(se.hProcess, 10 * 60 * 1000) != WAIT_OBJECT_0) {
            detail = "The VB-CABLE setup is taking too long.";
            r = CableResult::Failed;
        }
        CloseHandle(se.hProcess);
    }
    CloseHandle(h);
    return r;
}

#else

CableResult installCable(juce::String& detail) {
    detail = "VB-CABLE is Windows only.";
    return CableResult::Missing;
}

#endif

} // namespace jm::win
