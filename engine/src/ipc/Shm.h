#pragma once
// Cross-process building blocks for the plugin sandbox: named shared memory + named auto-reset events.
// Windows: file mappings and events in the session's Local\ namespace, locked to the current user
// (explicit ACL). POSIX (tests): shm_open + named semaphores, mode 0600.
// Names include a random 128-bit token, so other programs can't guess or pre-create them.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace jm::ipc {

std::string randomToken(); // 32 hex chars

class SharedMemory {
public:
    /** create=true: the owner (engine). create=false: the child (sandbox host). */
    static std::unique_ptr<SharedMemory> open(const std::string& name, size_t size, bool create);
    ~SharedMemory();
    void* data() const { return ptr; }
    size_t size() const { return bytes; }

private:
    SharedMemory() = default;
    void* ptr = nullptr;
    size_t bytes = 0;
    void* handle = nullptr; // Windows HANDLE
    int fd = -1;
    std::string posixName;
    bool owner = false;
};

/** Auto-reset event: signal() wakes exactly one wait(). */
class Event {
public:
    static std::unique_ptr<Event> open(const std::string& name, bool create);
    ~Event();
    void signal();
    /** true if signalled within timeoutMs. */
    bool wait(int timeoutMs);

private:
    Event() = default;
    void* handle = nullptr; // Windows HANDLE or sem_t*
    std::string posixName;
    bool owner = false;
};

/** Is the process still alive? (Used by sandbox hosts to exit when the mixer goes away.) */
bool processAlive(uint32_t pid);
uint32_t currentPid();

} // namespace jm::ipc
