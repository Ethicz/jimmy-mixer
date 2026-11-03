#pragma once
// RODECaster Duo / Pro II: the state changes the device reports to the PC on its vendor HID interface
// (usage page FF00). Worked out from what the Duo itself sends (tools/duoprobe.cpp), nothing else.
//
// One input report = one property change on a node of the device's state tree:
//   04 <len> 00 00 00 | 01 01 <n> {<k> <k bytes, little-endian>} x n | <name> 00 | 01 <vlen> <vtype> <vdata>
//   <len> counts the bytes after the 00 00 00. vtype 05 is a NUL-terminated string, 02 is true, 03 is false.
// The ones Jimmy Mixer follows (one node per mix send; a fader updates all of its channel's sends, ids in a row):
//   mixLevelWithAnchor  "0.629921|0.629921"  fader position 0..1 (steps of 1/127)
//   mixMute             true / false           the channel's mute button
// Parsing is strict and bounds-checked: anything that doesn't fit the shape is ignored.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace jm::duo {

struct Prop {
    std::vector<uint32_t> path;
    std::string name;
    int vtype = 0;     // 5 string, 2 true, 3 false
    std::string text;  // string values
};

inline bool parse(const uint8_t* b, size_t n, Prop& p) {
    p = Prop{};
    if (!b || n < 9 || b[0] != 0x04) return false;
    const size_t end = 5 + size_t(b[1]);
    if (end > n || b[2] != 0 || b[3] != 0 || b[4] != 0) return false;
    size_t i = 5;
    if (i + 3 > end) return false;
    const int count = b[i + 2];
    i += 3;
    if (count < 1 || count > 8) return false;
    for (int k = 0; k < count; ++k) {
        if (i >= end) return false;
        const size_t len = b[i++];
        if (len > 4 || i + len > end) return false;
        uint32_t v = 0;
        for (size_t j = 0; j < len; ++j) v |= uint32_t(b[i + j]) << (8 * j);
        p.path.push_back(v);
        i += len;
    }
    const size_t nameAt = i;
    while (i < end && b[i] != 0) {
        const uint8_t c = b[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
        ++i;
    }
    if (i >= end || i == nameAt || i - nameAt > 64) return false;
    p.name.assign(reinterpret_cast<const char*>(b + nameAt), i - nameAt);
    ++i; // NUL
    if (i + 3 > end || b[i] != 0x01) return false;
    const size_t vlen = b[i + 1];
    i += 2;
    if (vlen < 1 || i + vlen > end) return false;
    p.vtype = b[i];
    if (p.vtype == 5) {
        size_t j = i + 1;
        while (j < i + vlen && b[j] != 0 && b[j] >= 0x20 && b[j] < 0x7f) ++j;
        p.text.assign(reinterpret_cast<const char*>(b + i + 1), j - (i + 1));
    }
    return true;
}

/** What a report means for the mixer: a fader moved, or a mute changed. */
struct Event {
    enum Kind { None, Fader, Mute } kind = None;
    uint32_t node = 0;
    int value = 0; // fader 0-127, mute 127 (muted) or 0
};

inline Event interpret(const Prop& p) {
    Event e;
    if (p.path.size() != 1) return e;
    if (p.name == "mixLevelWithAnchor" && p.vtype == 5 && !p.text.empty()) {
        const std::string first = p.text.substr(0, p.text.find('|'));
        char* stop = nullptr;
        const double v = std::strtod(first.c_str(), &stop);
        if (stop == first.c_str() || !(v >= 0.0 && v <= 1.0)) return e;
        e.kind = Event::Fader;
        e.value = int(v * 127.0 + 0.5);
    } else if (p.name == "mixMute" && (p.vtype == 2 || p.vtype == 3)) {
        e.kind = Event::Mute;
        e.value = p.vtype == 2 ? 127 : 0;
    } else {
        return e;
    }
    e.node = p.path[0];
    return e;
}

/** A physical fader or mute moves every mix send of its channel at once: a run of consecutive node ids with
    the same value. A single send changed on its own (say, Mic to Headphones 1 in the RODECaster app's
    routing page) is a run of one, and isn't a fader. So: report a run once it has 3 sends, and name it by its
    channel. On the Duo each channel's 13 sends sit in a fixed block of 13 ids starting at 1 mod 13 (79, 170,
    235, 261... seen on firmware 1.7.7), so the channel id stays the same even when some sends are unlinked
    and skip the run. block 0: name it by the run's first id instead. */
class Grouper {
public:
    explicit Grouper(uint32_t block = 0) : block(block) {}
    /** Returns true when `e` completes a fader or mute move; e.node is then the channel id. */
    bool take(Event& e, uint64_t ms) {
        const bool next = e.kind == kind && e.node == lastNode + 1 && e.value == value && ms - lastMs <= 30;
        if (!next) {
            kind = e.kind;
            value = e.value;
            start = e.node;
            length = 0;
            reported = false;
        }
        ++length;
        lastNode = e.node;
        lastMs = ms;
        if (reported || length < 3) return false;
        reported = true;
        e.node = block > 0 && start >= 1 ? start - ((start - 1) % block) : start;
        return true;
    }

private:
    uint32_t block;
    Event::Kind kind = Event::None;
    uint32_t lastNode = 0, start = 0;
    int value = -1, length = 0;
    bool reported = false;
    uint64_t lastMs = 0;
};

} // namespace jm::duo
