#include "PipeServer.h"
#include "PipeCommon.h"

namespace jm::win {

#ifdef _WIN32
namespace {
constexpr DWORD kMax = 64 * 1024;

/** Overlapped read/write that gives up after `ms` or when quit is signalled. */
bool io(HANDLE p, bool write, void* buf, DWORD len, DWORD& done, HANDLE quitEv, DWORD ms) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    BOOL ok = write ? WriteFile(p, buf, len, nullptr, &ov) : ReadFile(p, buf, len, nullptr, &ov);
    bool res = false;
    if (ok || GetLastError() == ERROR_IO_PENDING) {
        HANDLE hs[2] = {ov.hEvent, quitEv};
        const DWORD w = WaitForMultipleObjects(2, hs, FALSE, ms);
        if (w != WAIT_OBJECT_0) CancelIoEx(p, &ov);
        res = GetOverlappedResult(p, &ov, &done, TRUE) != 0 && w == WAIT_OBJECT_0;
    }
    CloseHandle(ov.hEvent);
    return res;
}
} // namespace
#endif

PipeServer::PipeServer(Handler h) : handler(std::move(h)) {
#ifdef _WIN32
    quitEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread = std::thread([this] { run(); });
#endif
}

PipeServer::~PipeServer() {
    quit = true;
#ifdef _WIN32
    if (quitEvent) SetEvent(static_cast<HANDLE>(quitEvent));
    if (thread.joinable()) thread.join();
    if (quitEvent) CloseHandle(static_cast<HANDLE>(quitEvent));
#endif
}

std::string PipeServer::error() const { return err; }

void PipeServer::run() {
#ifdef _WIN32
    const std::wstring sid = pipe::currentUserSid();
    if (sid.empty()) {
        err = "Couldn't read your Windows account";
        return;
    }
    // Protected DACL: full access for this user only. Nobody else (not even other admins' processes
    // running as other accounts) can connect.
    const std::wstring sddl = L"D:P(A;;GA;;;" + sid + L")";
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        err = "Couldn't build pipe permissions";
        return;
    }
    SECURITY_ATTRIBUTES sa{sizeof sa, sd, FALSE};
    const std::wstring name = pipe::pipeName();
    HANDLE quitEv = static_cast<HANDLE>(quitEvent);

    while (!quit) {
        HANDLE p = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                    PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, kMax, kMax, 0, &sa);
        if (p == INVALID_HANDLE_VALUE) {
            err = GetLastError() == ERROR_ACCESS_DENIED ? "Another program is using the Stream Deck pipe name" : "Couldn't open the Stream Deck pipe";
            if (WaitForSingleObject(quitEv, 3000) == WAIT_OBJECT_0) break;
            continue;
        }
        err.clear();
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        bool connected = ConnectNamedPipe(p, &ov) != 0;
        if (!connected) {
            const DWORD e = GetLastError();
            if (e == ERROR_PIPE_CONNECTED) connected = true;
            else if (e == ERROR_IO_PENDING) {
                HANDLE hs[2] = {ov.hEvent, quitEv};
                if (WaitForMultipleObjects(2, hs, FALSE, INFINITE) == WAIT_OBJECT_0) {
                    DWORD dummy = 0;
                    connected = GetOverlappedResult(p, &ov, &dummy, FALSE) != 0;
                } else {
                    CancelIoEx(p, &ov);
                    DWORD dummy = 0;
                    GetOverlappedResult(p, &ov, &dummy, TRUE);
                }
            }
        }
        CloseHandle(ov.hEvent);
        if (connected && !quit) {
            std::string req;
            char buf[4096];
            while (req.size() < kMax && req.find('\n') == std::string::npos) {
                DWORD got = 0;
                if (!io(p, false, buf, sizeof buf, got, quitEv, 2000) || got == 0) break;
                req.append(buf, got);
            }
            const size_t nl = req.find('\n');
            if (nl != std::string::npos && req.size() <= kMax) {
                std::string resp = handler(req.substr(0, nl));
                resp.push_back('\n');
                DWORD wrote = 0;
                if (io(p, true, resp.data(), DWORD(resp.size()), wrote, quitEv, 2000)) {
                    // Wait (briefly) for the client to read and hang up, so the reply isn't cut off.
                    DWORD got = 0;
                    io(p, false, buf, sizeof buf, got, quitEv, 2000);
                }
            }
            DisconnectNamedPipe(p);
        }
        CloseHandle(p);
    }
    LocalFree(sd);
#endif
}

} // namespace jm::win
