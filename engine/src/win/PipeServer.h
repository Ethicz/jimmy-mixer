#pragma once
// Private local pipe for Stream Deck / Companion (via jmctl.exe).
//  - only your Windows account can open it (explicit ACL), remote machines are refused
//  - we refuse to start if someone else already created a pipe with our name (anti-squatting)
//  - one request per connection, max 64 KB, 2 second read timeout
#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace jm::win {

class PipeServer {
public:
    using Handler = std::function<std::string(const std::string& request)>;
    explicit PipeServer(Handler h);
    ~PipeServer();
    std::string error() const;

private:
    void run();
    Handler handler;
    std::atomic<bool> quit{false};
    void* quitEvent = nullptr;
    std::string err;
    std::thread thread;
};

} // namespace jm::win
