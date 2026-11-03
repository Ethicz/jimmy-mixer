#include "Shm.h"

#include <random>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <sddl.h>
 #include "../win/PipeCommon.h"
#else
 #include <cerrno>
 #include <ctime>
 #include <fcntl.h>
 #include <semaphore.h>
 #include <signal.h>
 #include <sys/mman.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace jm::ipc {

std::string randomToken() {
    std::random_device rd; // OS entropy (BCryptGenRandom / getrandom)
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (int i = 0; i < 4; ++i) {
        uint32_t v = rd();
        for (int j = 0; j < 8; ++j) {
            s += hex[v & 15];
            v >>= 4;
        }
    }
    return s;
}

#ifdef _WIN32
namespace {
/** Security attributes that only let the current user in. Freed with LocalFree(sa.lpSecurityDescriptor). */
bool userOnly(SECURITY_ATTRIBUTES& sa) {
    const std::wstring sddl = L"D:P(A;;GA;;;" + pipe::currentUserSid() + L")";
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
    sa = {sizeof sa, sd, FALSE};
    return true;
}
std::wstring wname(const std::string& n) { return L"Local\\JimmyMixer-" + std::wstring(n.begin(), n.end()); }
} // namespace

std::unique_ptr<SharedMemory> SharedMemory::open(const std::string& name, size_t size, bool create) {
    std::unique_ptr<SharedMemory> m(new SharedMemory());
    const std::wstring n = wname(name);
    HANDLE h = nullptr;
    if (create) {
        SECURITY_ATTRIBUTES sa{};
        if (!userOnly(sa)) return nullptr;
        h = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, DWORD(uint64_t(size) >> 32), DWORD(size & 0xffffffffu), n.c_str());
        const bool existed = h && GetLastError() == ERROR_ALREADY_EXISTS;
        LocalFree(sa.lpSecurityDescriptor);
        if (existed) { // someone got there first: refuse
            CloseHandle(h);
            return nullptr;
        }
    } else {
        h = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, n.c_str());
    }
    if (!h) return nullptr;
    void* p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!p) {
        CloseHandle(h);
        return nullptr;
    }
    m->handle = h;
    m->ptr = p;
    m->bytes = size;
    m->owner = create;
    return m;
}

SharedMemory::~SharedMemory() {
    if (ptr) UnmapViewOfFile(ptr);
    if (handle) CloseHandle(static_cast<HANDLE>(handle));
}

std::unique_ptr<Event> Event::open(const std::string& name, bool create) {
    std::unique_ptr<Event> e(new Event());
    const std::wstring n = wname(name);
    HANDLE h = nullptr;
    if (create) {
        SECURITY_ATTRIBUTES sa{};
        if (!userOnly(sa)) return nullptr;
        h = CreateEventW(&sa, FALSE, FALSE, n.c_str());
        const bool existed = h && GetLastError() == ERROR_ALREADY_EXISTS;
        LocalFree(sa.lpSecurityDescriptor);
        if (existed) {
            CloseHandle(h);
            return nullptr;
        }
    } else {
        h = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, n.c_str());
    }
    if (!h) return nullptr;
    e->handle = h;
    e->owner = create;
    return e;
}

Event::~Event() {
    if (handle) CloseHandle(static_cast<HANDLE>(handle));
}
void Event::signal() { SetEvent(static_cast<HANDLE>(handle)); }
bool Event::wait(int timeoutMs) { return WaitForSingleObject(static_cast<HANDLE>(handle), DWORD(timeoutMs)) == WAIT_OBJECT_0; }

bool processAlive(uint32_t pid) {
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!p) return false;
    const bool alive = WaitForSingleObject(p, 0) == WAIT_TIMEOUT;
    CloseHandle(p);
    return alive;
}
uint32_t currentPid() { return GetCurrentProcessId(); }

#else // ---------------------------------------------------------------- POSIX (tests)

std::unique_ptr<SharedMemory> SharedMemory::open(const std::string& name, size_t size, bool create) {
    std::unique_ptr<SharedMemory> m(new SharedMemory());
    m->posixName = "/jm-" + name;
    const int fd = create ? shm_open(m->posixName.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600) : shm_open(m->posixName.c_str(), O_RDWR, 0600);
    if (fd < 0) return nullptr;
    if (create && ftruncate(fd, off_t(size)) != 0) {
        close(fd);
        shm_unlink(m->posixName.c_str());
        return nullptr;
    }
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        if (create) shm_unlink(m->posixName.c_str());
        return nullptr;
    }
    m->fd = fd;
    m->ptr = p;
    m->bytes = size;
    m->owner = create;
    return m;
}

SharedMemory::~SharedMemory() {
    if (ptr) munmap(ptr, bytes);
    if (fd >= 0) close(fd);
    if (owner) shm_unlink(posixName.c_str());
}

std::unique_ptr<Event> Event::open(const std::string& name, bool create) {
    std::unique_ptr<Event> e(new Event());
    e->posixName = "/jm-" + name;
    sem_t* s = create ? sem_open(e->posixName.c_str(), O_CREAT | O_EXCL, 0600, 0) : sem_open(e->posixName.c_str(), 0);
    if (s == SEM_FAILED) return nullptr;
    e->handle = s;
    e->owner = create;
    return e;
}

Event::~Event() {
    if (handle) sem_close(static_cast<sem_t*>(handle));
    if (owner) sem_unlink(posixName.c_str());
}
void Event::signal() {
    // Auto-reset semantics: never let the count exceed 1.
    int v = 0;
    sem_getvalue(static_cast<sem_t*>(handle), &v);
    if (v < 1) sem_post(static_cast<sem_t*>(handle));
}
bool Event::wait(int timeoutMs) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeoutMs / 1000;
    ts.tv_nsec += long(timeoutMs % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    while (sem_timedwait(static_cast<sem_t*>(handle), &ts) != 0)
        if (errno != EINTR) return false;
    return true;
}

bool processAlive(uint32_t pid) { return kill(pid_t(pid), 0) == 0 || errno == EPERM; }
uint32_t currentPid() { return uint32_t(getpid()); }
#endif

} // namespace jm::ipc
