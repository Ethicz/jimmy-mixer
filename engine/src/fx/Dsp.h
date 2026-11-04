#pragma once
// DSP for Jimmy Mixer's built-in effects. Plain C++, no JUCE, so it can be tested on its own.
//
// References (see docs/EFFECTS.md for the full list):
//  - Filters: Andrew Simper (Cytomic), "Solving the continuous SVF equations using trapezoidal integration
//    and equivalent currents" (SvfLinearTrapOptimised2, 2013). Same magnitude response as the RBJ Audio EQ
//    Cookbook biquads, but stays stable and click-free while parameters move.
//  - Compressor: D. Giannoulis, M. Massberg, J. D. Reiss, "Digital Dynamic Range Compressor Design: A Tutorial
//    and Analysis", JAES 60(6), 2012. Log-domain, soft-knee gain computer, smooth decoupled peak detector.
//  - Gate: threshold with hysteresis, hold, range; attack/release use the 10-90 % convention (MathWorks noiseGate).
//  - Limiter: look-ahead peak hold + box filter (moving average) of the same length. The average of values that
//    are all at or below the gain a peak needs is also at or below it, so the ceiling can't be exceeded.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace jm::dsp {

constexpr double kPi = 3.14159265358979323846;

inline double dbToLin(double db) { return std::pow(10.0, db / 20.0); }
inline double linToDb(double x) { return 20.0 * std::log10(std::max(x, 1e-12)); }
/** One-pole coefficient that gets 10 % -> 90 % of the way in `ms`. */
inline double coef1090(double ms, double fs) { return ms <= 0.0 ? 0.0 : std::exp(-std::log(9.0) / (ms * 0.001 * fs)); }
/** One-pole coefficient with time constant `ms` (63 %), as in Giannoulis et al. */
inline double coefTau(double ms, double fs) { return ms <= 0.0 ? 0.0 : std::exp(-1.0 / (ms * 0.001 * fs)); }

// =============================================================================================
// State variable filter
// =============================================================================================
enum class FilterType : int { Bell = 0, LowShelf, HighShelf, LowCut, HighCut, Notch };

struct SvfCoeffs {
    double g = 0, k = 1;           // analog-prototype parameters (g already includes the shelf scaling)
    double a1 = 1, a2 = 0, a3 = 0; // tick coefficients
    double m0 = 1, m1 = 0, m2 = 0; // output mix of input / band / low
};

/** Simper's coefficient table. q is ignored by nothing; fc is clamped below Nyquist. */
inline SvfCoeffs svfDesign(FilterType t, double fc, double q, double gainDb, double fs) {
    fc = std::clamp(fc, 1.0, 0.49 * fs);
    q = std::max(q, 0.025);
    const double A = std::pow(10.0, gainDb / 40.0);
    SvfCoeffs c;
    c.g = std::tan(kPi * fc / fs);
    c.k = 1.0 / q;
    switch (t) {
        case FilterType::Bell:
            c.k = 1.0 / (q * A);
            c.m0 = 1; c.m1 = c.k * (A * A - 1); c.m2 = 0;
            break;
        case FilterType::LowShelf:
            c.g /= std::sqrt(A);
            c.m0 = 1; c.m1 = c.k * (A - 1); c.m2 = A * A - 1;
            break;
        case FilterType::HighShelf:
            c.g *= std::sqrt(A);
            c.m0 = A * A; c.m1 = c.k * (1 - A) * A; c.m2 = 1 - A * A;
            break;
        case FilterType::LowCut: // high-pass
            c.m0 = 1; c.m1 = -c.k; c.m2 = -1;
            break;
        case FilterType::HighCut: // low-pass
            c.m0 = 0; c.m1 = 0; c.m2 = 1;
            break;
        case FilterType::Notch:
            c.m0 = 1; c.m1 = -c.k; c.m2 = 0;
            break;
    }
    c.a1 = 1.0 / (1.0 + c.g * (c.g + c.k));
    c.a2 = c.g * c.a1;
    c.a3 = c.g * c.a2;
    return c;
}

/** Exact magnitude response (linear) of the digital filter at frequency f. Mirrors engine/ui/dsp.js. */
inline double svfMagnitude(const SvfCoeffs& c, double f, double fs) {
    const std::complex<double> s(0.0, std::tan(kPi * std::min(f, 0.4999 * fs) / fs) / c.g);
    const std::complex<double> d = s * s + c.k * s + 1.0;
    return std::abs(c.m0 + c.m1 * s / d + c.m2 / d);
}

struct SvfState {
    double ic1 = 0, ic2 = 0;
    inline double tick(const SvfCoeffs& c, double v0) {
        const double v3 = v0 - ic2;
        const double v1 = c.a1 * ic1 + c.a2 * v3;
        const double v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        return c.m0 * v0 + c.m1 * v1 + c.m2 * v2;
    }
    void reset() { ic1 = ic2 = 0; }
};

/** Butterworth Q values for a cascade of `sections` 2nd-order stages (12 dB/oct each). */
inline double butterQ(int sections, int i) {
    const int n = sections * 2;
    return 1.0 / (2.0 * std::cos(kPi * (2.0 * i + 1.0) / (2.0 * n)));
}

// =============================================================================================
// One EQ band (up to 4 cascaded sections for steep cuts), stereo
// =============================================================================================
struct EqBandParams {
    bool on = false;
    FilterType type = FilterType::Bell;
    double freq = 1000, gain = 0, q = 1;
    int slope = 1; // cuts: 1 = 12, 2 = 24, 4 = 48 dB/oct
    bool operator==(const EqBandParams&) const = default;
};

inline int sectionsFor(const EqBandParams& p) {
    return (p.type == FilterType::LowCut || p.type == FilterType::HighCut) ? std::clamp(p.slope, 1, 4) : 1;
}
inline SvfCoeffs sectionDesign(const EqBandParams& p, int i, double fs) {
    const bool cut = p.type == FilterType::LowCut || p.type == FilterType::HighCut;
    const int n = sectionsFor(p);
    return svfDesign(p.type, p.freq, cut ? (n == 1 ? p.q : butterQ(n, i)) : p.q, p.gain, fs);
}
/** Whole band's magnitude in dB (what the UI draws). */
inline double bandResponseDb(const EqBandParams& p, double f, double fs) {
    if (!p.on) return 0;
    double m = 1;
    for (int i = 0; i < sectionsFor(p); ++i) m *= svfMagnitude(sectionDesign(p, i, fs), f, fs);
    return linToDb(m);
}

class EqBand {
public:
    void prepare(double sampleRate) {
        fs = sampleRate;
        reset();
        cur = target;
        design();
    }
    void reset() {
        for (auto& ch : st)
            for (auto& s : ch) s.reset();
    }
    void setTarget(const EqBandParams& p) { target = p; }
    const EqBandParams& current() const { return cur; }

    /** Moves the live parameters toward the target (call every sub-block). */
    void smooth(int samples) {
        if (cur == target) return;
        const bool jump = cur.on != target.on || cur.type != target.type || sectionsFor(cur) != sectionsFor(target);
        if (jump) {
            cur = target;
            reset();
        } else {
            const double a = 1.0 - std::exp(-double(samples) / (0.02 * fs)); // ~20 ms glide
            auto glideLog = [&](double& x, double t) { x = std::exp(std::log(x) + (std::log(t) - std::log(x)) * a); if (std::abs(x - t) < 1e-3 * t) x = t; };
            glideLog(cur.freq, target.freq);
            glideLog(cur.q, target.q);
            cur.gain += (target.gain - cur.gain) * a;
            if (std::abs(cur.gain - target.gain) < 1e-3) cur.gain = target.gain;
            cur.slope = target.slope;
        }
        design();
    }

    void process(float* L, float* R, int n) {
        if (!cur.on) return;
        const int secs = sectionsFor(cur);
        for (int i = 0; i < n; ++i) {
            double l = L[i], r = R[i];
            for (int s = 0; s < secs; ++s) {
                l = st[0][size_t(s)].tick(c[size_t(s)], l);
                r = st[1][size_t(s)].tick(c[size_t(s)], r);
            }
            L[i] = float(l);
            R[i] = float(r);
        }
    }

private:
    void design() {
        for (int s = 0; s < sectionsFor(cur); ++s) c[size_t(s)] = sectionDesign(cur, s, fs);
    }
    double fs = 48000;
    EqBandParams target, cur;
    std::array<SvfCoeffs, 4> c{};
    std::array<std::array<SvfState, 4>, 2> st{};
};

// =============================================================================================
// Gate
// =============================================================================================
struct GateParams {
    double threshDb = -45, hystDb = 6, attackMs = 1, holdMs = 120, releaseMs = 150, rangeDb = -40, scHz = 80;
};

class Gate {
public:
    void prepare(double sampleRate) {
        fs = sampleRate;
        env = 0;
        open = false;
        holdLeft = 0;
        gainDb = p.rangeDb;
        for (auto& s : sc) s.reset();
        update();
    }
    void set(const GateParams& np) {
        p = np;
        update();
    }
    /** Returns the gain reduction in dB (positive) at the end of the block. */
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            const double kl = useSc ? sc[0].tick(scC, L[i]) : L[i];
            const double kr = useSc ? sc[1].tick(scC, R[i]) : R[i];
            env = std::max(std::max(std::abs(kl), std::abs(kr)), env * envRel);
            levelDb = linToDb(env);
            if (levelDb >= p.threshDb) {
                open = true;
                holdLeft = holdSamples;
            } else if (levelDb < p.threshDb - p.hystDb) {
                if (holdLeft > 0) --holdLeft;
                else open = false;
            }
            const double target = open ? 0.0 : p.rangeDb;
            const double a = target > gainDb ? att : rel;
            gainDb = target + (gainDb - target) * a;
            const float g = float(dbToLin(gainDb));
            L[i] *= g;
            R[i] *= g;
        }
    }
    double reductionDb() const { return -gainDb; }
    double detectorDb() const { return levelDb; }
    bool isOpen() const { return open; }

private:
    void update() {
        att = coef1090(p.attackMs, fs);
        rel = coef1090(p.releaseMs, fs);
        envRel = coefTau(10.0, fs); // detector: instant attack, 10 ms decay (bridges low-frequency cycles)
        holdSamples = int(p.holdMs * 0.001 * fs);
        useSc = p.scHz > 20.5;
        scC = svfDesign(FilterType::LowCut, std::max(p.scHz, 20.0), 0.7071, 0, fs);
    }
    GateParams p;
    double fs = 48000, att = 0, rel = 0, envRel = 0, env = 0, gainDb = -40, levelDb = -120;
    bool open = false, useSc = false;
    int holdSamples = 0, holdLeft = 0;
    SvfCoeffs scC;
    SvfState sc[2];
};

// =============================================================================================
// Compressor (Giannoulis, Massberg, Reiss 2012)
// =============================================================================================
struct CompParams {
    double threshDb = -24, ratio = 4, kneeDb = 6, attackMs = 5, releaseMs = 100, makeupDb = 0, mix = 1, scHz = 0;
    bool autoMakeup = true;
};

/** Static gain computer, eq. (4) of the paper: output level for an input level (dB). */
inline double compCurve(double x, double T, double R, double W) {
    if (W > 0 && 2 * std::abs(x - T) <= W) return x + (1.0 / R - 1.0) * (x - T + W / 2) * (x - T + W / 2) / (2 * W);
    if (2 * (x - T) > W) return T + (x - T) / R;
    return x;
}
/** Auto make-up: a -18 dBFS signal (typical speech level) comes out at -18 dBFS. */
inline double compAutoMakeup(const CompParams& p) { return -(compCurve(-18.0, p.threshDb, p.ratio, p.kneeDb) + 18.0); }

class Compressor {
public:
    void prepare(double sampleRate) {
        fs = sampleRate;
        y1 = yL = 0;
        for (auto& s : sc) s.reset();
        update();
    }
    void set(const CompParams& np) {
        p = np;
        update();
    }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            const double kl = useSc ? sc[0].tick(scC, L[i]) : L[i];
            const double kr = useSc ? sc[1].tick(scC, R[i]) : R[i];
            const double xG = linToDb(std::max(std::abs(kl), std::abs(kr))); // stereo-linked
            levelDb = xG;
            const double xL = xG - compCurve(xG, p.threshDb, p.ratio, p.kneeDb);
            y1 = std::max(xL, aR * y1 + (1 - aR) * xL); // smooth decoupled peak detector
            yL = aA * yL + (1 - aA) * y1;
            const double g = dbToLin(makeup - yL);
            const double wet = p.mix, dry = 1.0 - p.mix;
            L[i] = float(L[i] * (dry + wet * g));
            R[i] = float(R[i] * (dry + wet * g));
        }
    }
    double reductionDb() const { return yL; }
    double detectorDb() const { return levelDb; }

private:
    void update() {
        aA = coefTau(p.attackMs, fs);
        aR = coefTau(p.releaseMs, fs);
        makeup = p.autoMakeup ? compAutoMakeup(p) : p.makeupDb;
        useSc = p.scHz > 20.5;
        scC = svfDesign(FilterType::LowCut, std::max(p.scHz, 20.0), 0.7071, 0, fs);
    }
    CompParams p;
    double fs = 48000, aA = 0, aR = 0, y1 = 0, yL = 0, makeup = 0, levelDb = -120;
    bool useSc = false;
    SvfCoeffs scC;
    SvfState sc[2];
};

// =============================================================================================
// De-esser (split-band dynamic shelf)
// =============================================================================================
// The detector hears only the S range (a 2-pole high-pass at `freqHz`, stereo-linked peak with a fast
// attack and a short release). How far it goes over the threshold sets the cut, at a fixed 5:1 and never
// more than `rangeDb`. Split mode applies the cut with a high shelf at the same frequency, so only the
// S range moves and the body of the voice is untouched. Wide mode turns the whole voice down instead
// (more natural on very bright voices). Listen mode outputs what the detector hears, for tuning.
// The shelf is redesigned every 16 samples from the smoothed gain, so it never clicks.
struct DeEsserParams {
    double freqHz = 6000, threshDb = -30, rangeDb = 8;
    bool wide = false, listen = false;
};

class DeEsser {
public:
    static constexpr double kRatio = 5.0, kAttackMs = 0.5, kReleaseMs = 60.0;
    static constexpr int kSub = 16;

    void prepare(double sampleRate) {
        fs = sampleRate;
        env = 0;
        gainDb = 0;
        levelDb = -120;
        for (auto& s : det) s.reset();
        for (auto& s : shelf) s.reset();
        update();
        designShelf();
    }
    void set(const DeEsserParams& np) {
        const bool freqChanged = np.freqHz != p.freqHz;
        const bool modeChanged = np.wide != p.wide || np.listen != p.listen;
        p = np;
        update();
        if (modeChanged) // the shelf sat idle in the other modes: start it clean rather than from stale state
            for (auto& s : shelf) s.reset();
        if (freqChanged || modeChanged) designShelf();
    }
    /** Cut (dB, >= 0) for a detector level, before smoothing. */
    static double cutFor(double levelDb, const DeEsserParams& q) {
        const double over = levelDb - q.threshDb;
        return over <= 0 ? 0.0 : std::min(q.rangeDb, over * (1.0 - 1.0 / kRatio));
    }
    void process(float* L, float* R, int n) {
        for (int start = 0; start < n; start += kSub) {
            const int len = std::min(kSub, n - start);
            for (int i = start; i < start + len; ++i) {
                const double hl = det[0].tick(detC, L[i]), hr = det[1].tick(detC, R[i]);
                const double pk = std::max(std::abs(hl), std::abs(hr));
                env = pk > env ? pk : env * envRel;
                levelDb = linToDb(env);
                const double target = -cutFor(levelDb, p);
                gainDb = target + (gainDb - target) * (target < gainDb ? att : rel);
                if (p.listen) {
                    L[i] = float(hl);
                    R[i] = float(hr);
                }
            }
            if (p.listen) continue;
            if (p.wide) {
                const float g = float(dbToLin(gainDb));
                for (int i = start; i < start + len; ++i) {
                    L[i] *= g;
                    R[i] *= g;
                }
                continue;
            }
            if (std::abs(gainDb - designedDb) > 0.01) designShelf();
            for (int i = start; i < start + len; ++i) {
                L[i] = float(shelf[0].tick(shC, L[i]));
                R[i] = float(shelf[1].tick(shC, R[i]));
            }
        }
    }
    double reductionDb() const { return -gainDb; }
    double detectorDb() const { return levelDb; }

private:
    void update() {
        detC = svfDesign(FilterType::LowCut, std::clamp(p.freqHz, 1000.0, 16000.0), 0.7071, 0, fs);
        att = coefTau(kAttackMs, fs);
        rel = coefTau(kReleaseMs, fs);
        envRel = coefTau(5.0, fs); // peak detector decay; bridges the cycles of a 2 kHz+ signal
    }
    void designShelf() {
        designedDb = gainDb;
        shC = svfDesign(FilterType::HighShelf, std::clamp(p.freqHz, 1000.0, 16000.0), 0.7071, gainDb, fs);
    }
    DeEsserParams p;
    double fs = 48000, env = 0, envRel = 0, att = 0, rel = 0, gainDb = 0, designedDb = 0, levelDb = -120;
    SvfCoeffs detC, shC;
    SvfState det[2], shelf[2];
};

// =============================================================================================
// Look-ahead peak limiter
// =============================================================================================
struct LimiterParams {
    double ceilingDb = -1, releaseMs = 80, driveDb = 0;
};

class Limiter {
public:
    static constexpr int kLook = 96; // 2 ms at 48 kHz; latency is kLook - 1 samples
    int latency() const { return kLook - 1; }

    void prepare(double sampleRate) {
        fs = sampleRate;
        std::fill(std::begin(dl), std::end(dl), 0.0f);
        std::fill(std::begin(dr), std::end(dr), 0.0f);
        std::fill(std::begin(box), std::end(box), 1.0);
        qHead = qTail = 0;
        pos = 0;
        sum = kLook;
        held = smoothG = 1.0;
        n = 0;
        update();
    }
    void set(const LimiterParams& np) {
        p = np;
        update();
    }
    void process(float* L, float* R, int count) {
        for (int i = 0; i < count; ++i) {
            const double l = L[i] * drive, r = R[i] * drive;
            const double peak = std::max(std::abs(l), std::abs(r));
            const double need = peak > ceiling ? ceiling / peak : 1.0;
            // sliding-window minimum over the last kLook samples (monotonic queue)
            while (qTail != qHead && qv[(qTail + kQ - 1) % kQ] >= need) qTail = (qTail + kQ - 1) % kQ;
            qv[qTail] = need;
            qi[qTail] = n;
            qTail = (qTail + 1) % kQ;
            while (qi[qHead] <= n - kLook) qHead = (qHead + 1) % kQ;
            held = qv[qHead];
            // release: instant down, exponential back up (never above `held`)
            smoothG = held < smoothG ? held : smoothG + (held - smoothG) * (1.0 - relC);
            // box filter of length kLook
            sum += smoothG - box[pos];
            box[pos] = smoothG;
            if ((n & 4095) == 0) { // refresh the running sum so rounding can't drift
                sum = 0;
                for (double v : box) sum += v;
            }
            const double g = std::min(1.0, sum / kLook) * 0.99999; // tiny guard for float rounding
            // delay line: output the sample from kLook - 1 ago
            const int out = (pos + 1) % kLook;
            dl[pos] = float(l);
            dr[pos] = float(r);
            L[i] = float(dl[out] * g);
            R[i] = float(dr[out] * g);
            gain = g;
            pos = out;
            ++n;
        }
    }
    double reductionDb() const { return -linToDb(gain); }

private:
    void update() {
        ceiling = dbToLin(p.ceilingDb);
        drive = dbToLin(p.driveDb);
        relC = coef1090(p.releaseMs, fs);
    }
    static constexpr int kQ = kLook + 1;
    LimiterParams p;
    double fs = 48000, ceiling = 1, drive = 1, relC = 0, held = 1, smoothG = 1, sum = kLook, gain = 1;
    float dl[kLook] = {}, dr[kLook] = {};
    double box[kLook] = {};
    double qv[kQ] = {};
    int64_t qi[kQ] = {};
    int qHead = 0, qTail = 0, pos = 0;
    int64_t n = 0;
};

// =============================================================================================
// Spectrum (for the EQ's analyzer): 4096-point Hann FFT folded into 64 log-spaced bands
// =============================================================================================
class Spectrum {
public:
    static constexpr int kSize = 4096, kBands = 64;

    /** Audio thread: feed mono samples. */
    void push(const float* L, const float* R, int n) {
        uint32_t w = write.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) ring[(w + uint32_t(i)) & (kSize - 1)] = 0.5f * (L[i] + R[i]);
        write.store(w + uint32_t(n), std::memory_order_release);
    }
    /** Any other thread: band levels in dBFS (a full-scale sine reads 0 dB). */
    void compute(double fs, float* out) {
        const uint32_t w = write.load(std::memory_order_acquire);
        std::vector<std::complex<double>> x(kSize);
        for (int i = 0; i < kSize; ++i) {
            const double win = 0.5 - 0.5 * std::cos(2 * kPi * i / (kSize - 1));
            x[size_t(i)] = ring[(w + uint32_t(i)) & (kSize - 1)] * win;
        }
        fft(x);
        const double binHz = fs / kSize;
        for (int b = 0; b < kBands; ++b) {
            const double f0 = 20.0 * std::pow(1000.0, double(b) / kBands), f1 = 20.0 * std::pow(1000.0, double(b + 1) / kBands);
            int i0 = int(std::floor(f0 / binHz)), i1 = int(std::ceil(f1 / binHz));
            i0 = std::clamp(i0, 1, kSize / 2 - 1);
            i1 = std::clamp(i1, i0, kSize / 2 - 1);
            int k = i0;
            for (int i = i0; i <= i1; ++i)
                if (std::abs(x[size_t(i)]) > std::abs(x[size_t(k)])) k = i;
            double peakDb = linToDb(std::abs(x[size_t(k)]) * 4.0 / kSize);
            // Hann scalloping: a tone between bins reads up to 1.4 dB low. Parabolic interpolation on the
            // log magnitude of the peak bin and its neighbours recovers the true level.
            const double a = linToDb(std::abs(x[size_t(k - 1)]) * 4.0 / kSize), c = linToDb(std::abs(x[size_t(k + 1)]) * 4.0 / kSize);
            if (peakDb > a && peakDb >= c) {
                const double den = a - 2 * peakDb + c;
                if (den < 0) {
                    const double pfrac = 0.5 * (a - c) / den;
                    peakDb -= 0.25 * (a - c) * pfrac;
                }
            }
            out[b] = float(peakDb);
        }
    }
    static void fft(std::vector<std::complex<double>>& a) {
        const size_t n = a.size();
        for (size_t i = 1, j = 0; i < n; ++i) {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(a[i], a[j]);
        }
        for (size_t len = 2; len <= n; len <<= 1) {
            const std::complex<double> wl = std::polar(1.0, -2 * kPi / double(len));
            for (size_t i = 0; i < n; i += len) {
                std::complex<double> wv(1);
                for (size_t j = 0; j < len / 2; ++j) {
                    const auto u = a[i + j], v = a[i + j + len / 2] * wv;
                    a[i + j] = u + v;
                    a[i + j + len / 2] = u - v;
                    wv *= wl;
                }
            }
        }
    }

private:
    float ring[kSize] = {};
    std::atomic<uint32_t> write{0};
};

} // namespace jm::dsp
