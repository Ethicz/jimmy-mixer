#pragma once
// Parsers for the "anything can be a controller" inputs. Pure and bounds-checked, so they're tested on any OS.
//
// OSC (phones and tablets with TouchOSC or Open Stage Control, ESP32 boards on Wi-Fi):
//   any message with an address like /jimmy/fader1 and a number. 0..1 floats are faders, 0/1 or true/false
//   are buttons, a message with no arguments is a press. Bundles are unpacked (one level of nesting).
// Serial (Arduino Uno/Nano and other boards that only do serial), one control per line:
//   name value [max]    e.g. "knob1 512" (0-1023 by default, what analogRead gives), "fader 0.5", "btn1 1",
//   "slider 64 127". Name and value can also be joined with ':' or '='.
// Both produce: a control name and a value 0-127, the same scale every other controller uses.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace jm::ctl {

struct Value {
    std::string name;
    int value = 0; // 0-127
};

inline bool validName(const std::string& s, size_t maxLen) {
    if (s.empty() || s.size() > maxLen) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '_' || c == '-' || c == '.')) return false;
    return true;
}

inline int to127(double v) { return int(std::lround(std::fmin(1.0, std::fmax(0.0, v)) * 127.0)); }

// ---- OSC --------------------------------------------------------------------------------------
namespace osc {

inline uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]); }

/** A NUL-terminated string padded to 4 bytes. Returns the offset after it, or 0 if malformed. */
inline size_t readString(const uint8_t* b, size_t n, size_t at, std::string& out) {
    size_t end = at;
    while (end < n && b[end] != 0) ++end;
    if (end >= n) return 0;
    out.assign(reinterpret_cast<const char*>(b + at), end - at);
    const size_t next = (end + 4) & ~size_t(3);
    return next <= n ? next : 0;
}

inline bool parseMessage(const uint8_t* b, size_t n, Value& out) {
    std::string address, tags;
    size_t i = readString(b, n, 0, address);
    if (!i || address.empty() || address[0] != '/' || !validName(address, 128)) return false;
    out.name = address;
    out.value = 127; // no arguments: a press
    if (i >= n) return true;
    i = readString(b, n, i, tags);
    if (!i || tags.empty() || tags[0] != ',') return false;
    for (size_t k = 1; k < tags.size(); ++k) {
        const char t = tags[k];
        if (t == 'f') {
            if (i + 4 > n) return false;
            const uint32_t u = be32(b + i);
            float f;
            std::memcpy(&f, &u, 4);
            if (!std::isfinite(f)) return false;
            out.value = f > 1.0f ? int(std::fmin(127.0f, std::fmax(0.0f, f))) : to127(f);
            return true;
        }
        if (t == 'd') {
            if (i + 8 > n) return false;
            const uint64_t u = (uint64_t(be32(b + i)) << 32) | be32(b + i + 4);
            double d;
            std::memcpy(&d, &u, 8);
            if (!std::isfinite(d)) return false;
            out.value = d > 1.0 ? int(std::fmin(127.0, std::fmax(0.0, d))) : to127(d);
            return true;
        }
        if (t == 'i') {
            if (i + 4 > n) return false;
            const int32_t v = int32_t(be32(b + i));
            out.value = v == 1 ? 127 : v < 0 ? 0 : v > 127 ? 127 : v;
            return true;
        }
        if (t == 'T') { out.value = 127; return true; }
        if (t == 'F') { out.value = 0; return true; }
        if (t == 's' || t == 'S') { // skip strings to reach a number after them
            std::string skip;
            i = readString(b, n, i, skip);
            if (!i) return false;
            continue;
        }
        if (t == 'h' || t == 't') { i += 8; if (i > n) return false; continue; }
        if (t == 'N' || t == 'I') continue;
        return false; // blobs and anything else: not a control
    }
    return true;
}

/** One UDP packet: a message, or a bundle of them. Appends what it finds (at most 32). */
inline void parsePacket(const uint8_t* b, size_t n, std::vector<Value>& out, int depth = 0) {
    if (!b || n < 4 || n > 65536 || out.size() >= 32) return;
    if (n >= 16 && std::memcmp(b, "#bundle\0", 8) == 0) {
        if (depth >= 2) return;
        size_t i = 16; // "#bundle\0" + 8-byte time tag
        while (i + 4 <= n && out.size() < 32) {
            const uint32_t len = be32(b + i);
            i += 4;
            if (len == 0 || len > n - i || (len & 3)) return;
            parsePacket(b + i, len, out, depth + 1);
            i += len;
        }
        return;
    }
    Value v;
    if (parseMessage(b, n, v)) out.push_back(v);
}

} // namespace osc

// ---- serial -----------------------------------------------------------------------------------
/** Turns lines into values. Remembers which names have only ever sent 0 or 1 (buttons). */
class SerialLines {
public:
    /** Feed raw bytes as they arrive; complete lines come out through `out`. */
    void feed(const char* data, size_t n, std::vector<Value>& out) {
        for (size_t k = 0; k < n; ++k) {
            const char c = data[k];
            if (c == '\n' || c == '\r') {
                if (!line.empty() && !overflow) parseLine(line, out);
                line.clear();
                overflow = false;
            } else if (line.size() < 96) {
                line += c;
            } else {
                overflow = true; // a line that long isn't ours: drop it
            }
        }
    }

    bool parseLine(const std::string& raw, std::vector<Value>& out) {
        std::string s;
        for (char c : raw) s += (c == ':' || c == '=' || c == '\t' || c == ',') ? ' ' : c;
        std::vector<std::string> parts;
        size_t i = 0;
        while (i < s.size() && parts.size() < 4) {
            while (i < s.size() && s[i] == ' ') ++i;
            size_t j = i;
            while (j < s.size() && s[j] != ' ') ++j;
            if (j > i) parts.push_back(s.substr(i, j - i));
            i = j;
        }
        if (parts.size() < 2 || parts.size() > 3 || !validName(parts[0], 32)) return false;
        char* stop = nullptr;
        const double v = std::strtod(parts[1].c_str(), &stop);
        if (!stop || *stop || !std::isfinite(v)) return false;
        double max = 0;
        if (parts.size() == 3) {
            max = std::strtod(parts[2].c_str(), &stop);
            if (!stop || *stop || !std::isfinite(max) || max <= 0) return false;
        }
        if (maxSeen.size() >= 256 && !maxSeen.count(parts[0])) maxSeen.clear(); // a board spamming new names
        double& seen = maxSeen[parts[0]];
        seen = std::fmax(seen, v);
        Value val;
        val.name = parts[0];
        if (max > 0) val.value = to127(v / max);
        else if (parts[1].find('.') != std::string::npos) val.value = to127(v);   // 0.0 - 1.0
        else if (seen <= 1.0) val.value = v >= 1.0 ? 127 : 0;                       // a button: 0 or 1
        else val.value = to127(v / 1023.0);                                          // analogRead
        out.push_back(val);
        return true;
    }

private:
    std::string line;
    bool overflow = false;
    std::map<std::string, double> maxSeen;
};

} // namespace jm::ctl
