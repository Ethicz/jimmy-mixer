#pragma once
// Lock-free audio plumbing shared by every stream. No JUCE, no Windows: plain C++17.
//
//  StereoRing   single-producer / single-consumer FIFO of interleaved stereo float frames
//  DriftReader  consumer side of a ring: keeps a steady fill level and gently resamples
//               (+/- 0.5 % max) so devices with slightly different clocks never click or drift apart.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace jm {

class StereoRing {
public:
    explicit StereoRing(uint32_t capacityFrames) : cap(capacityFrames), buf(size_t(capacityFrames) * 2, 0.0f) {}

    uint32_t capacity() const { return cap; }
    uint32_t available() const { return uint32_t(w.load(std::memory_order_acquire) - r.load(std::memory_order_acquire)); }
    uint32_t space() const { return cap - available(); }

    /** Producer: copies as many frames as fit; the rest is dropped (the consumer catches up by skipping). */
    uint32_t write(const float* src, uint32_t frames) {
        const uint64_t wi = w.load(std::memory_order_relaxed);
        const uint64_t ri = r.load(std::memory_order_acquire);
        const uint32_t n = std::min<uint32_t>(frames, cap - uint32_t(wi - ri));
        copyIn(wi, src, n);
        w.store(wi + n, std::memory_order_release);
        return n;
    }

    /** Producer: writes silence (used when the OS flags a packet as silent). */
    uint32_t writeSilence(uint32_t frames) {
        const uint64_t wi = w.load(std::memory_order_relaxed);
        const uint64_t ri = r.load(std::memory_order_acquire);
        const uint32_t n = std::min<uint32_t>(frames, cap - uint32_t(wi - ri));
        for (uint32_t i = 0; i < n; ++i) {
            const size_t p = size_t((wi + i) % cap) * 2;
            buf[p] = buf[p + 1] = 0.0f;
        }
        w.store(wi + n, std::memory_order_release);
        return n;
    }

    /** Consumer. */
    uint32_t read(float* dst, uint32_t frames) {
        const uint64_t ri = r.load(std::memory_order_relaxed);
        const uint64_t wi = w.load(std::memory_order_acquire);
        const uint32_t n = std::min<uint32_t>(frames, uint32_t(wi - ri));
        for (uint32_t i = 0; i < n; ++i) {
            const size_t p = size_t((ri + i) % cap) * 2;
            dst[i * 2] = buf[p];
            dst[i * 2 + 1] = buf[p + 1];
        }
        r.store(ri + n, std::memory_order_release);
        return n;
    }

    /** Consumer: throw frames away. */
    void skip(uint32_t frames) {
        const uint64_t ri = r.load(std::memory_order_relaxed);
        const uint64_t wi = w.load(std::memory_order_acquire);
        r.store(ri + std::min<uint64_t>(frames, wi - ri), std::memory_order_release);
    }

private:
    void copyIn(uint64_t wi, const float* src, uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) {
            const size_t p = size_t((wi + i) % cap) * 2;
            buf[p] = src[i * 2];
            buf[p + 1] = src[i * 2 + 1];
        }
    }

    const uint32_t cap;
    std::vector<float> buf;
    std::atomic<uint64_t> w{0}, r{0};
};

/**
 * Reads a StereoRing at a steady latency. Each pull asks for exactly `frames` frames:
 *  - waits (outputs silence) until `target` frames are buffered, so playback starts cleanly
 *  - nudges the read speed up or down a hair to hold the fill near `target` (clock drift)
 *  - if the producer falls far behind or races ahead it re-centres instead of glitching forever
 * Interpolation is 4-point Hermite, transparent at ratios this close to 1.
 */
class DriftReader {
public:
    DriftReader(StereoRing& r, uint32_t targetFrames) : ring(r), target(double(targetFrames)) {}

    void setTarget(uint32_t frames) { target = double(frames); }
    bool isPrimed() const { return primed; }
    uint32_t underruns() const { return underrunCount.load(std::memory_order_relaxed); } // any thread

    void pull(float* out, uint32_t frames) {
        const double fill = double(ring.available()) + double(cacheLen - cachePos);
        if (!primed) {
            if (fill < target) {
                std::memset(out, 0, sizeof(float) * frames * 2);
                return;
            }
            primed = true;
            ema = fill;
        }
        // Way too much buffered (producer burst, or we were stalled): drop back to the target.
        if (fill > target * 3.0 + frames * 2.0) {
            const uint32_t extra = uint32_t(fill - target);
            const uint32_t fromCache = std::min<uint32_t>(extra, cacheLen - cachePos);
            cachePos += fromCache;
            ring.skip(extra - fromCache);
            ema = target;
        }
        ema += (fill - ema) * 0.01;
        const double err = ema - target;
        ratio = 1.0 + std::clamp(err * 2.0e-5, -0.005, 0.005);

        for (uint32_t i = 0; i < frames; ++i) {
            while (pos >= 1.0) {
                float frame[2];
                if (!next(frame)) { // ran dry: silence until we're refilled
                    underrunCount.fetch_add(1, std::memory_order_relaxed);
                    primed = false;
                    std::memset(out + i * 2, 0, sizeof(float) * (frames - i) * 2);
                    return;
                }
                for (int c = 0; c < 2; ++c) {
                    h[c][0] = h[c][1];
                    h[c][1] = h[c][2];
                    h[c][2] = h[c][3];
                    h[c][3] = frame[c];
                }
                pos -= 1.0;
            }
            const float t = float(pos);
            for (int c = 0; c < 2; ++c) out[i * 2 + c] = hermite(h[c][0], h[c][1], h[c][2], h[c][3], t);
            pos += ratio;
        }
    }

private:
    static float hermite(float y0, float y1, float y2, float y3, float t) {
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }

    bool next(float* frame) {
        if (cachePos >= cacheLen) {
            cacheLen = ring.read(cache, kCache);
            cachePos = 0;
            if (cacheLen == 0) return false;
        }
        frame[0] = cache[cachePos * 2];
        frame[1] = cache[cachePos * 2 + 1];
        ++cachePos;
        return true;
    }

    static constexpr uint32_t kCache = 64;
    StereoRing& ring;
    double target;
    double ema = 0.0, ratio = 1.0, pos = 1.0;
    bool primed = false;
    std::atomic<uint32_t> underrunCount{0};
    float h[2][4] = {};
    float cache[kCache * 2] = {};
    uint32_t cacheLen = 0, cachePos = 0;
};

} // namespace jm
