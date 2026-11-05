#pragma once
// OBSBOT extras (AI tracking, tracking style, Meet auto framing, sleep / wake) through OBSBOT Center's own remote
// control (OSC over UDP, Settings > OSC in OBSBOT Center). These aren't standard camera settings, so OBSBOT Center
// has to be running; everything else about the camera works without it (see Cams.h).
//
// Rules: off until switched on; only ever talks to this PC (127.0.0.1); only the fixed commands below are sent;
// replies are only accepted from 127.0.0.1 and are bounds-checked.
//
// Command names and values come from the community libraries that talk to OBSBOT Center (ObsbotSharp, MIT; the
// OBSBOT Streamer.bot extension). No code was copied.

#include <JuceHeader.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <variant>

namespace jm::cams {

namespace oscmsg {
using Arg = std::variant<int, juce::String>;
juce::MemoryBlock encode(const juce::String& address, const std::vector<Arg>& args);
/** False if it isn't a well-formed message of ints and strings. */
bool decode(const void* data, size_t size, juce::String& address, std::vector<Arg>& args);
} // namespace oscmsg

class ObsbotLink {
public:
    ObsbotLink(const juce::File& dir, std::function<void()> changed, bool startWorker = true);
    ~ObsbotLink();

    /** "settings" (enabled, port) from the window; "do" (camera name, what, value) from the window or deck keys. */
    juce::var settings(const juce::var& r);
    juce::var run(const juce::String& cameraName, const juce::String& what, int value);
    juce::var view() const;
    /** The family a camera belongs to by name ("tiny", "meet", or "" if it isn't an OBSBOT we know). */
    static juce::String family(const juce::String& name);
    /** Tests: wait until OBSBOT Center has answered (or `ms` passes). */
    bool waitConnected(int ms);

private:
    struct Job { juce::String camera, what; int value = 0; };
    void worker();
    bool ask(juce::DatagramSocket& s, int port);                    // GetDeviceInfo -> slots
    void send(juce::DatagramSocket& s, int port, const juce::String& address, const std::vector<oscmsg::Arg>& args);
    int slotFor(const juce::String& name) const;
    void save();

    juce::File dir;
    std::function<void()> changed;
    mutable std::mutex m;
    std::condition_variable cv;
    bool enabled = false, quit = false, connected = false, sleeping = false;
    int port = 16284, selected = -1;
    juce::String status = "Off";
    juce::StringArray slots; // camera name in each of OBSBOT Center's four slots ("" = empty)
    std::map<juce::String, int> lastMode; // camera name -> AI mode last set here (for on / off keys)
    std::deque<Job> jobs;
    std::thread th;
};

} // namespace jm::cams
