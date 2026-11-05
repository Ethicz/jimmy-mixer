#pragma once
// DSP for the vocal effects (Fx library beyond the original six). Plain C++, no JUCE, testable on its own.
// Every effect is written from its standard textbook design; see docs/EFFECTS.md for references.
//
// Conventions: prepare(fs) resets everything; set(params) may be called between blocks; process(L, R, n)
// works in place on any block size. Nothing here allocates after prepare().

#include "Dsp.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace jm::dsp {

// =============================================================================================
// building blocks
// =============================================================================================

/** Fractional delay line (power-of-two ring, 4-point Hermite read). read(d) needs 1 <= d <= capacity - 3. */
class DelayLine {
public:
    void prepare(int maxDelay) {
        size_t n = 16;
        while (n < size_t(maxDelay) + 8) n <<= 1;
        buf.assign(n, 0.0f);
        mask = uint32_t(n - 1);
        w = 0;
    }
    void clear() { std::fill(buf.begin(), buf.end(), 0.0f); }
    void push(float x) { buf[w++ & mask] = x; }
    /** Sample written `d` pushes ago (0 = newest). */
    float tap(int d) const { return buf[(w - 1u - uint32_t(d)) & mask]; }
    float read(double d) const {
        d = std::clamp(d, 1.0, double(mask) - 3.0);
        const int i = int(d);
        const float t = float(d - i);
        const float y0 = tap(i - 1), y1 = tap(i), y2 = tap(i + 1), y3 = tap(i + 2);
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }
    int capacity() const { return int(mask) + 1; }

private:
    std::vector<float> buf;
    uint32_t mask = 0, w = 0;
};

/** Phase-accumulator LFO, phase in [0, 1). */
struct Lfo {
    double phase = 0, inc = 0;
    void setRate(double hz, double fs) { inc = hz / fs; }
    double sine(double offset = 0) const { return std::sin(2 * kPi * (phase + offset)); }
    double tri(double offset = 0) const { double p = phase + offset; p -= std::floor(p); return p < 0.5 ? 4 * p - 1 : 3 - 4 * p; }
    void tick() { phase += inc; if (phase >= 1) phase -= 1; }
};

/** One-pole low-pass. */
struct OnePole {
    double a = 0, y = 0;
    void setHz(double hz, double fs) { a = std::exp(-2 * kPi * std::clamp(hz, 1.0, 0.49 * fs) / fs); }
    double lp(double x) { y = x + (y - x) * a; return y; }
    double hp(double x) { return x - lp(x); }
    void reset() { y = 0; }
};

/** Linkwitz-Riley 4th-order crossover (two Butterworth 2nd-order stages each way): low + high is all-pass. */
struct LR4 {
    SvfCoeffs lp, hp;
    SvfState l1, l2, h1, h2;
    void design(double f, double fs) {
        lp = svfDesign(FilterType::HighCut, f, 0.70710678, 0, fs);
        hp = svfDesign(FilterType::LowCut, f, 0.70710678, 0, fs);
    }
    void split(double x, double& lo, double& hi) {
        lo = l2.tick(lp, l1.tick(lp, x));
        hi = h2.tick(hp, h1.tick(hp, x));
    }
    void reset() { l1.reset(); l2.reset(); h1.reset(); h2.reset(); }
};

/** Normalized band-pass (unity gain at the centre) from the Simper SVF. */
inline SvfCoeffs bandpassDesign(double f, double q, double fs) {
    SvfCoeffs c = svfDesign(FilterType::Bell, f, q, 0, fs); // k = 1/q
    c.m0 = 0;
    c.m1 = c.k;
    c.m2 = 0;
    return c;
}

/** tanh with first-order antiderivative anti-aliasing (Parker, Zavalishin, Le Bivic, DAFx 2016). */
struct AdaaTanh {
    double x1 = 0;
    static double F(double x) { const double a = std::abs(x); return a + std::log1p(std::exp(-2 * a)) - 0.6931471805599453; } // log(cosh x)
    double tick(double x) {
        const double d = x - x1;
        const double y = std::abs(d) < 1e-6 ? std::tanh(0.5 * (x + x1)) : (F(x) - F(x1)) / d;
        x1 = x;
        return y;
    }
};

/** Soft clip x - x^3/3 (flat at +-2/3 beyond |x| = 1), with antiderivative anti-aliasing. */
struct AdaaSoft {
    double x1 = 0;
    static double f(double x) { return std::abs(x) <= 1 ? x - x * x * x / 3 : (x > 0 ? 2.0 / 3 : -2.0 / 3); }
    static double F(double x) { const double a = std::abs(x); return a <= 1 ? x * x / 2 - x * x * x * x / 12 : 5.0 / 12 + 2.0 / 3 * (a - 1); }
    double tick(double x) {
        const double d = x - x1;
        const double y = std::abs(d) < 1e-6 ? f(0.5 * (x + x1)) : (F(x) - F(x1)) / d;
        x1 = x;
        return y;
    }
};

/** Envelope follower in dB (peak, separate attack / release time constants). */
struct EnvDb {
    double env = 0, att = 0, rel = 0;
    void set(double attackMs, double releaseMs, double fs) { att = coefTau(attackMs, fs); rel = coefTau(releaseMs, fs); }
    double tick(double x) {
        const double a = std::abs(x);
        env = a > env ? a + (env - a) * att : a + (env - a) * rel;
        return linToDb(env);
    }
};

/** Pitch shifter: a read head moves through a delay line at `ratio` times normal speed (higher = faster);
 *  when it runs out of room it hands over to a second head placed one grain back (or forward). The new
 *  head's exact spot is chosen by cross-correlation so its waveform lines up with the old one, then the
 *  two crossfade over 10 ms (pitch-synchronous splicing, as in Lent 1989 and later SOLA designs). */
class PitchShifter {
public:
    void prepare(double sampleRate, double maxGrainMs = 100) {
        fs = sampleRate;
        maxGrain = maxGrainMs * 0.001 * fs;
        xfLen = int(0.010 * fs);
        search = int(0.0125 * fs);
        dl.prepare(int(maxGrain) + 2 * search + kCorr + xfLen * 4 + 64);
        reset();
    }
    void reset() {
        dl.clear();
        d[0] = d[1] = low() + 0.5 * grain;
        active = 0;
        xfLeft = 0;
    }
    void setGrainMs(double ms) { grain = std::clamp(ms * 0.001 * fs, 0.015 * fs, maxGrain); }
    void setRatio(double r) { ratio = std::clamp(r, 0.25, 4.0); }
    double latency() const { return low() + 0.5 * grain; }
    float tick(float x) {
        dl.push(x);
        const double rate = 1.0 - ratio; // how a head's delay changes per sample
        d[0] += rate;
        d[1] += rate;
        if (xfLeft == 0) {
            const double lo = low(), hi = low() + grain;
            if (ratio > 1.0 && d[active] < lo) splice(d[active] + grain);
            else if (ratio < 1.0 && d[active] > hi) splice(d[active] - grain);
        }
        if (xfLeft > 0) {
            const double t = 1.0 - double(xfLeft) / xfLen;
            const double g = 0.5 - 0.5 * std::cos(kPi * t);
            const double y = dl.read(d[active]) * (1 - g) + dl.read(d[next]) * g;
            if (--xfLeft == 0) active = next;
            return float(y);
        }
        return float(dl.read(d[active]));
    }

private:
    static constexpr int kCorr = 256; // correlation window (5.3 ms)
    /** Shortest delay a head may use: far enough that the old head stays readable through a crossfade. */
    double low() const { return 4.0 + xfLen * std::max(0.0, ratio - 1.0); }
    void splice(double target) {
        next = 1 - active;
        const int cur = int(std::lround(d[active]));
        const int from = std::max(int(low()), int(target) - search / 2), to = std::min(dl.capacity() - kCorr - 8, int(target) + search / 2);
        int best = int(std::clamp(target, double(from), double(to)));
        double bestScore = -1e30;
        auto score = [&](int k) {
            double c = 0, e = 1e-9;
            for (int j = 0; j < kCorr; j += 2) {
                const double v = dl.tap(k + j);
                c += dl.tap(cur + j) * v;
                e += v * v;
            }
            return c / std::sqrt(e);
        };
        for (int k = from; k <= to; k += 4) // coarse, then refine around the best
            if (const double sc = score(k); sc > bestScore) { bestScore = sc; best = k; }
        for (int k = std::max(from, best - 3); k <= std::min(to, best + 3); ++k)
            if (const double sc = score(k); sc > bestScore) { bestScore = sc; best = k; }
        d[next] = best + (d[active] - cur); // keep the fractional part so both heads stay in step
        xfLeft = xfLen;
    }
    DelayLine dl;
    double fs = 48000, grain = 1920, maxGrain = 4800, ratio = 1;
    double d[2] = {960, 960};
    int active = 0, next = 1, xfLeft = 0, xfLen = 480, search = 600;
};

// =============================================================================================
// Expander (downward): below the threshold, every dB under becomes `ratio` dB under, down to `range`.
// =============================================================================================
struct ExpanderParams { double threshDb = -45, ratio = 2, rangeDb = 20, attackMs = 2, releaseMs = 150; };
class Expander {
public:
    void prepare(double sampleRate) { fs = sampleRate; env = {}; env.set(0.5, 30, fs); g = 0; update(); }
    void set(const ExpanderParams& np) { p = np; update(); }
    static double target(double levelDb, const ExpanderParams& q) {
        const double under = q.threshDb - levelDb;
        return under > 0 ? -std::min(q.rangeDb, under * (q.ratio - 1)) : 0.0;
    }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            lev = env.tick(std::max(std::abs(L[i]), std::abs(R[i])));
            const double t = target(lev, p);
            g = t + (g - t) * (t > g ? att : rel); // opening uses attack
            const float k = float(dbToLin(g));
            L[i] *= k;
            R[i] *= k;
        }
    }
    double reductionDb() const { return -g; }
    double detectorDb() const { return lev; }

private:
    void update() { att = coefTau(p.attackMs, fs); rel = coefTau(p.releaseMs, fs); }
    ExpanderParams p;
    EnvDb env;
    double fs = 48000, g = 0, att = 0, rel = 0, lev = -120;
};

// =============================================================================================
// Multiband compressor: 3 bands split with LR4 crossovers. The low band also runs through the high
// crossover's all-pass, so with no compression the bands add back to a flat magnitude response.
// =============================================================================================
struct MultibandParams {
    double xLow = 200, xHigh = 3000, attackMs = 10, releaseMs = 120;
    std::array<double, 3> thresh{-24, -24, -24}, ratio{2, 2, 2}, gain{0, 0, 0};
};
class Multiband {
public:
    void prepare(double sampleRate) {
        fs = sampleRate;
        for (auto& c : comp) c.prepare(fs);
        for (int c = 0; c < 2; ++c) { x1[c].reset(); x2[c].reset(); ap[c].reset(); }
        design();
    }
    void set(const MultibandParams& np) {
        const bool xo = np.xLow != p.xLow || np.xHigh != p.xHigh;
        p = np;
        for (int b = 0; b < 3; ++b) {
            CompParams cp;
            cp.threshDb = p.thresh[size_t(b)];
            cp.ratio = p.ratio[size_t(b)];
            cp.kneeDb = 6;
            cp.attackMs = p.attackMs;
            cp.releaseMs = p.releaseMs;
            cp.autoMakeup = false;
            cp.makeupDb = p.gain[size_t(b)];
            comp[size_t(b)].set(cp);
        }
        if (xo) design();
    }
    void process(float* L, float* R, int n) {
        for (int start = 0; start < n; start += kChunk) {
            const int len = std::min(kChunk, n - start);
            for (int i = 0; i < len; ++i) {
                const float in[2] = {L[start + i], R[start + i]};
                for (int c = 0; c < 2; ++c) {
                    double lo, rest, mid, hi, apl, aph;
                    x1[c].split(in[c], lo, rest);
                    x2[c].split(rest, mid, hi);
                    ap[c].split(lo, apl, aph); // low band through the high crossover's all-pass
                    band[0][c][i] = float(apl + aph);
                    band[1][c][i] = float(mid);
                    band[2][c][i] = float(hi);
                }
            }
            for (int b = 0; b < 3; ++b) comp[size_t(b)].process(band[b][0], band[b][1], len);
            for (int i = 0; i < len; ++i) {
                L[start + i] = band[0][0][i] + band[1][0][i] + band[2][0][i];
                R[start + i] = band[0][1][i] + band[1][1][i] + band[2][1][i];
            }
        }
    }
    double reductionDb() const { return std::max({comp[0].reductionDb(), comp[1].reductionDb(), comp[2].reductionDb()}); }

private:
    static constexpr int kChunk = 64;
    void design() {
        const double lo = std::clamp(p.xLow, 40.0, 1000.0), hi = std::clamp(std::max(p.xHigh, lo * 2), 500.0, 16000.0);
        for (int c = 0; c < 2; ++c) { x1[c].design(lo, fs); x2[c].design(hi, fs); ap[c].design(hi, fs); }
    }
    MultibandParams p;
    double fs = 48000;
    LR4 x1[2], x2[2], ap[2];
    std::array<Compressor, 3> comp;
    float band[3][2][kChunk] = {};
};

// =============================================================================================
// Auto level (AGC): rides the gain so talking sits at `target` (RMS, ~400 ms), slewing at `speed` dB/s.
// Below `floor` (silence, breaths) it holds the gain instead of boosting the room.
// =============================================================================================
struct AutoLevelParams { double targetDb = -18, speedDbS = 6, maxBoostDb = 12, maxCutDb = 12, floorDb = -50; };
class AutoLevel {
public:
    void prepare(double sampleRate) { fs = sampleRate; ms = fast = 0; g = 0; rmsC = coefTau(200, fs); fastC = coefTau(5, fs); }
    void set(const AutoLevelParams& np) { p = np; }
    void process(float* L, float* R, int n) {
        const double step = p.speedDbS / fs;
        for (int i = 0; i < n; ++i) {
            const double x2 = 0.5 * (double(L[i]) * L[i] + double(R[i]) * R[i]);
            ms = x2 + (ms - x2) * rmsC;
            fast = x2 + (fast - x2) * fastC;
            lev = 10 * std::log10(std::max(ms, 1e-14));
            // the moment you stop, the fast detector drops under the floor and the gain holds (the slow one
            // is still fading out and would otherwise read as "getting quieter, boost it")
            if (10 * std::log10(std::max(fast, 1e-14)) > p.floorDb && lev > p.floorDb) {
                const double want = std::clamp(p.targetDb - lev, -p.maxCutDb, p.maxBoostDb);
                g += std::clamp(want - g, -step, step);
            }
            const float k = float(dbToLin(g));
            L[i] *= k;
            R[i] *= k;
        }
    }
    double gainDb() const { return g; }
    double detectorDb() const { return lev; }

private:
    AutoLevelParams p;
    double fs = 48000, ms = 0, fast = 0, g = 0, rmsC = 0, fastC = 0, lev = -120;
};

// =============================================================================================
// De-plosive: splits at `freqHz` with an LR4 crossover (low + high adds back flat) and, on a pop,
// pulls only the low band down.
// =============================================================================================
struct DePlosiveParams { double freqHz = 150, threshDb = -30, rangeDb = 15; };
class DePlosive {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (auto& x : xo) x.reset(); env = {}; env.set(0.3, 60, fs); g = 1; gDb = 0; design(); }
    void set(const DePlosiveParams& np) { const bool f = np.freqHz != p.freqHz; p = np; if (f) design(); }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            double lo[2], hi[2];
            xo[0].split(L[i], lo[0], hi[0]);
            xo[1].split(R[i], lo[1], hi[1]);
            lev = env.tick(std::max(std::abs(lo[0]), std::abs(lo[1])));
            const double over = lev - p.threshDb;
            const double t = over > 0 ? -std::min(p.rangeDb, over * 0.875) : 0.0; // 8:1
            gDb = t + (gDb - t) * (t < gDb ? att : rel);
            g = dbToLin(gDb);
            L[i] = float(g * lo[0] + hi[0]);
            R[i] = float(g * lo[1] + hi[1]);
        }
    }
    double reductionDb() const { return -gDb; }
    double detectorDb() const { return lev; }

private:
    void design() { for (auto& x : xo) x.design(std::clamp(p.freqHz, 40.0, 400.0), fs); att = coefTau(0.3, fs); rel = coefTau(60, fs); }
    DePlosiveParams p;
    LR4 xo[2];
    EnvDb env;
    double fs = 48000, g = 1, gDb = 0, att = 0, rel = 0, lev = -120;
};

// =============================================================================================
// Dynamic EQ (one band): a bell whose gain moves with the level in that band. Range < 0 cuts when
// the band gets loud (tame boxiness, harshness); range > 0 boosts when it's loud.
// =============================================================================================
struct DynEqParams { double freqHz = 400, q = 1.5, threshDb = -30, rangeDb = -6, attackMs = 5, releaseMs = 120; };
class DynEq {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (auto& s : det) s.reset(); for (auto& s : bell) s.reset(); env = {}; gDb = 0; update(); designBell(); }
    void set(const DynEqParams& np) { const bool f = np.freqHz != p.freqHz || np.q != p.q; p = np; update(); if (f) designBell(); }
    void process(float* L, float* R, int n) {
        for (int start = 0; start < n; start += 16) {
            const int len = std::min(16, n - start);
            for (int i = start; i < start + len; ++i) {
                const double b = std::max(std::abs(det[0].tick(dc, L[i])), std::abs(det[1].tick(dc, R[i])));
                lev = env.tick(b);
                const double over = lev - p.threshDb;
                const double t = over > 0 ? (p.rangeDb < 0 ? -1 : 1) * std::min(std::abs(p.rangeDb), over * 0.75) : 0.0; // 4:1
                gDb = t + (gDb - t) * (std::abs(t) > std::abs(gDb) ? att : rel);
            }
            if (std::abs(gDb - designed) > 0.01) designBell();
            for (int i = start; i < start + len; ++i) {
                L[i] = float(bell[0].tick(bc, L[i]));
                R[i] = float(bell[1].tick(bc, R[i]));
            }
        }
    }
    double reductionDb() const { return std::abs(gDb); }
    double detectorDb() const { return lev; }

private:
    void update() {
        dc = bandpassDesign(std::clamp(p.freqHz, 20.0, 18000.0), std::clamp(p.q, 0.2, 20.0), fs);
        env.set(0.5, 30, fs);
        att = coefTau(p.attackMs, fs);
        rel = coefTau(p.releaseMs, fs);
    }
    void designBell() { designed = gDb; bc = svfDesign(FilterType::Bell, std::clamp(p.freqHz, 20.0, 18000.0), std::clamp(p.q, 0.2, 20.0), gDb, fs); }
    DynEqParams p;
    SvfCoeffs dc, bc;
    SvfState det[2], bell[2];
    EnvDb env;
    double fs = 48000, gDb = 0, designed = 0, att = 0, rel = 0, lev = -120;
};

// =============================================================================================
// Exciter: high-passes the voice, saturates that band (with a little bias for even harmonics),
// high-passes the result again (only the new harmonics), and mixes it in.
// =============================================================================================
struct ExciterParams { double freqHz = 3000, driveDb = 12, amount = 0.3; };
class Exciter {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (auto& a : st) for (auto& s : a) s.reset(); for (auto& a : sat) { a = {}; a.x1 = kBias; } design(); }
    void set(const ExciterParams& np) { const bool f = np.freqHz != p.freqHz; p = np; d = dbToLin(p.driveDb); if (f) design(); }
    static constexpr double kBias = 0.15;
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        const double off = std::tanh(kBias);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) {
                const double b = st[c][1].tick(hc, st[c][0].tick(hc, io[c][i]));
                const double s = (sat[c].tick(d * b + kBias) - off) / d;
                const double h = st[c][3].tick(hc, st[c][2].tick(hc, s - b)); // only what the saturation added
                io[c][i] = float(io[c][i] + p.amount * h * 4.0);
            }
    }

private:
    void design() { hc = svfDesign(FilterType::LowCut, std::clamp(p.freqHz, 500.0, 16000.0), 0.70710678, 0, fs); }
    ExciterParams p;
    SvfCoeffs hc;
    SvfState st[2][4];
    AdaaTanh sat[2];
    double fs = 48000, d = 4;
};

// =============================================================================================
// Saturation: drive into tape (tanh), tube (biased tanh, DC removed) or soft clip, all anti-aliased.
// Small signals keep unity gain (out = f(d x) / d), so drive shapes peaks rather than just getting louder.
// =============================================================================================
struct SaturationParams { double driveDb = 6; int type = 0; double toneHz = 20000, mix = 1, outDb = 0; };
class Saturation {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (int c = 0; c < 2; ++c) { t[c] = {}; s[c] = {}; dcb[c].reset(); tone[c].reset(); } update(); }
    void clear() { for (int c = 0; c < 2; ++c) { t[c].x1 = p.type == 1 ? 0.25 : 0.0; s[c] = {}; dcb[c].reset(); tone[c].reset(); } }
    void set(const SaturationParams& np) {
        if (np.type != p.type) for (auto& a : t) a.x1 = np.type == 1 ? 0.25 : 0.0; // where silence puts the curve
        p = np;
        update();
    }
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        constexpr double bias = 0.25;
        const double off = std::tanh(bias);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) {
                const double x = io[c][i];
                double y;
                if (p.type == 2) y = s[c].tick(d * x * 1.5) / (1.5 * d);
                else if (p.type == 1) y = dcb[c].hp((t[c].tick(d * x + bias) - off) / d);
                else y = t[c].tick(d * x) / d;
                if (toneOn) y = tone[c].lp(y);
                io[c][i] = float((x + (y - x) * p.mix) * out);
            }
    }

private:
    void update() {
        d = dbToLin(p.driveDb);
        out = dbToLin(p.outDb);
        toneOn = p.toneHz < 19000;
        for (int c = 0; c < 2; ++c) { tone[c].setHz(p.toneHz, fs); dcb[c].setHz(8, fs); }
    }
    SaturationParams p;
    AdaaTanh t[2];
    AdaaSoft s[2];
    OnePole dcb[2], tone[2];
    double fs = 48000, d = 2, out = 1;
    bool toneOn = false;
};

// =============================================================================================
// Lo-fi: band limit (telephone / radio), drive, bit depth, sample-rate reduction (sample and hold),
// and a little hiss. bits >= 16 and rate >= 47000 are off.
// =============================================================================================
struct LoFiParams { double lowCutHz = 20, highCutHz = 20000, driveDb = 0, bits = 16, rateHz = 48000, noiseDb = -90, mix = 1; };
class LoFi {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (auto& a : st) for (auto& s : a) s.reset(); hold[0] = hold[1] = 0; acc = 1; rng = 22222; update(); }
    void set(const LoFiParams& np) { p = np; update(); }
    void clear() { for (auto& a : st) for (auto& s : a) s.reset(); hold[0] = hold[1] = 0; acc = 1; }
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        const double levels = std::pow(2.0, std::clamp(p.bits, 1.0, 16.0) - 1);
        const bool crush = p.bits < 15.5, decim = p.rateHz < 47000;
        const double step = std::clamp(p.rateHz, 200.0, fs) / fs;
        for (int i = 0; i < n; ++i) {
            acc += step;
            const bool take = !decim || acc >= 1.0;
            if (take && decim) acc -= 1.0;
            for (int c = 0; c < 2; ++c) {
                const double x = io[c][i];
                double y = x;
                if (lcOn) y = st[c][1].tick(lc, st[c][0].tick(lc, y));
                if (hcOn) y = st[c][3].tick(hc, st[c][2].tick(hc, y));
                if (p.driveDb > 0.05) y = std::tanh(y * d) / std::tanh(d);
                if (take) hold[c] = y;
                y = hold[c];
                if (crush) y = std::round(y * levels) / levels;
                if (noise > 0) y += noise * (double(next()) / 4294967296.0 - 0.5) * 2;
                io[c][i] = float(x + (y - x) * p.mix);
            }
        }
    }

private:
    uint32_t next() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
    void update() {
        lcOn = p.lowCutHz > 21;
        hcOn = p.highCutHz < 19500;
        lc = svfDesign(FilterType::LowCut, std::clamp(p.lowCutHz, 20.0, 5000.0), 0.70710678, 0, fs);
        hc = svfDesign(FilterType::HighCut, std::clamp(p.highCutHz, 200.0, 20000.0), 0.70710678, 0, fs);
        d = dbToLin(p.driveDb);
        noise = p.noiseDb > -89 ? dbToLin(p.noiseDb) : 0;
    }
    LoFiParams p;
    SvfCoeffs lc, hc;
    SvfState st[2][4];
    double fs = 48000, hold[2] = {0, 0}, acc = 1, d = 1, noise = 0;
    bool lcOn = false, hcOn = false;
    uint32_t rng = 22222;
};

// =============================================================================================
// Modulated delays: chorus, flanger, vibrato, doubler
// =============================================================================================
struct ChorusParams { double rateHz = 0.8, depthMs = 3, delayMs = 12, mix = 0.5, width = 1, feedback = 0; };
class Chorus {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (auto& d : dl) d.prepare(int(0.06 * fs)); lfo = {}; fb[0] = fb[1] = 0; lfo.setRate(p.rateHz, fs); }
    void set(const ChorusParams& np) { p = np; lfo.setRate(p.rateHz, fs); }
    void clear() { for (auto& d : dl) d.clear(); fb[0] = fb[1] = 0; }
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        for (int i = 0; i < n; ++i) {
            for (int c = 0; c < 2; ++c) {
                const double m = 0.5 + 0.5 * lfo.sine(c ? 0.25 * p.width : 0.0);
                const double dMs = p.delayMs + p.depthMs * m;
                const double x = io[c][i];
                dl[c].push(float(x + fb[c] * p.feedback));
                const double wet = dl[c].read(dMs * 0.001 * fs);
                fb[c] = wet;
                io[c][i] = float(x * (1 - 0.5 * p.mix) + wet * p.mix);
            }
            lfo.tick();
        }
    }

private:
    ChorusParams p;
    DelayLine dl[2];
    Lfo lfo;
    double fs = 48000, fb[2] = {0, 0};
};

struct FlangerParams { double rateHz = 0.25, depthMs = 2, delayMs = 1, feedback = 0.5, mix = 0.5; };
class Flanger {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (auto& d : dl) d.prepare(int(0.03 * fs)); lfo = {}; fb[0] = fb[1] = 0; lfo.setRate(p.rateHz, fs); }
    void set(const FlangerParams& np) { p = np; lfo.setRate(p.rateHz, fs); }
    void clear() { for (auto& d : dl) d.clear(); fb[0] = fb[1] = 0; }
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        for (int i = 0; i < n; ++i) {
            for (int c = 0; c < 2; ++c) {
                const double m = 0.5 + 0.5 * lfo.tri(c ? 0.25 : 0.0);
                const double d = std::max(1.0, (p.delayMs + p.depthMs * m) * 0.001 * fs);
                const double x = io[c][i];
                dl[c].push(float(x + std::clamp(fb[c] * p.feedback, -4.0, 4.0)));
                const double wet = dl[c].read(d);
                fb[c] = wet;
                io[c][i] = float(x * (1 - 0.5 * p.mix) + wet * p.mix);
            }
            lfo.tick();
        }
    }

private:
    FlangerParams p;
    DelayLine dl[2];
    Lfo lfo;
    double fs = 48000, fb[2] = {0, 0};
};

struct VibratoParams { double rateHz = 5, depthCents = 30; };
class Vibrato {
public:
    static constexpr double kMaxMs = 12;
    void prepare(double sampleRate) { fs = sampleRate; for (auto& d : dl) d.prepare(int(0.03 * fs)); lfo = {}; set(p); }
    void set(const VibratoParams& np) {
        p = np;
        lfo.setRate(std::max(0.05, p.rateHz), fs);
        // delay d(t) = D0 + A sin(wt) gives a pitch ratio of 1 - A w cos(wt): A from the peak ratio
        const double w = 2 * kPi * std::max(0.05, p.rateHz);
        amp = std::min((std::pow(2.0, p.depthCents / 1200.0) - 1) / w, kMaxMs * 0.001); // seconds
    }
    double latency() const { return (amp + 0.001) * fs; }
    void clear() { for (auto& d : dl) d.clear(); }
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        for (int i = 0; i < n; ++i) {
            const double d = (amp + 0.001 + amp * lfo.sine()) * fs;
            for (int c = 0; c < 2; ++c) {
                dl[c].push(io[c][i]);
                io[c][i] = dl[c].read(std::max(1.0, d));
            }
            lfo.tick();
        }
    }

private:
    VibratoParams p;
    DelayLine dl[2];
    Lfo lfo;
    double fs = 48000, amp = 0;
};

struct DoublerParams { double delayMs = 14, detune = 0.5, width = 1, mix = 0.5; };
class Doubler {
public:
    void prepare(double sampleRate) { fs = sampleRate; for (auto& d : dl) d.prepare(int(0.08 * fs)); a = {}; b = {}; a.setRate(0.13, fs); b.setRate(0.21, fs); b.phase = 0.37; }
    void set(const DoublerParams& np) { p = np; }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            const float mono = 0.5f * (L[i] + R[i]);
            dl[0].push(mono);
            dl[1].push(mono);
            const double dep = 1.5 * p.detune; // ms of wander, a few cents of drift
            const double v1 = dl[0].read((p.delayMs + dep * (0.5 + 0.5 * a.sine())) * 0.001 * fs);
            const double v2 = dl[1].read((p.delayMs * 1.45 + dep * (0.5 + 0.5 * b.sine())) * 0.001 * fs);
            const double side = 0.5 * p.width;
            L[i] = float(L[i] + p.mix * ((0.5 + side) * v1 + (0.5 - side) * v2));
            R[i] = float(R[i] + p.mix * ((0.5 - side) * v1 + (0.5 + side) * v2));
            a.tick();
            b.tick();
        }
    }

private:
    DoublerParams p;
    DelayLine dl[2];
    Lfo a, b;
    double fs = 48000;
};

// =============================================================================================
// Phaser: chain of first-order all-passes whose corner sweeps exponentially around `centerHz`.
// =============================================================================================
struct PhaserParams { int stages = 6; double rateHz = 0.4, depth = 0.7, centerHz = 800, feedback = 0.3, mix = 0.5; };
class Phaser {
public:
    static constexpr int kMax = 12;
    void prepare(double sampleRate) { fs = sampleRate; for (auto& c : z) for (auto& v : c) v = {0, 0}; lfo = {}; fb[0] = fb[1] = 0; lfo.setRate(p.rateHz, fs); }
    void set(const PhaserParams& np) { p = np; p.stages = std::clamp(p.stages, 2, kMax); lfo.setRate(p.rateHz, fs); }
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        for (int start = 0; start < n; start += 16) {
            const int len = std::min(16, n - start);
            for (int c = 0; c < 2; ++c) {
                const double f = std::clamp(p.centerHz * std::pow(2.0, 2.0 * p.depth * lfo.sine(c ? 0.25 : 0.0)), 30.0, 0.45 * fs);
                const double t = std::tan(kPi * f / fs);
                coef[c] = (t - 1) / (t + 1);
            }
            for (int i = start; i < start + len; ++i) {
                for (int c = 0; c < 2; ++c) {
                    const double x = io[c][i];
                    double y = x + std::clamp(fb[c] * p.feedback, -2.0, 2.0);
                    for (int s = 0; s < p.stages; ++s) { // y = a x + x1 - a y1
                        auto& [x1, y1] = z[c][size_t(s)];
                        const double out = coef[c] * y + x1 - coef[c] * y1;
                        x1 = y;
                        y1 = out;
                        y = out;
                    }
                    fb[c] = y;
                    io[c][i] = float(x * (1 - p.mix * 0.5) + y * p.mix * 0.5);
                }
                lfo.tick();
            }
        }
    }

private:
    PhaserParams p;
    std::array<std::array<std::pair<double, double>, kMax>, 2> z{};
    Lfo lfo;
    double fs = 48000, fb[2] = {0, 0}, coef[2] = {0, 0};
};

// =============================================================================================
// Tremolo / auto-pan, ring modulator
// =============================================================================================
struct TremoloParams { double rateHz = 5, depth = 0.5; int shape = 0; bool pan = false; };
class Tremolo {
public:
    void prepare(double sampleRate) { fs = sampleRate; lfo = {}; lfo.setRate(p.rateHz, fs); }
    void set(const TremoloParams& np) { p = np; lfo.setRate(p.rateHz, fs); }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            auto wave = [&](double off) {
                const double s = p.shape == 1 ? std::tanh(4 * lfo.sine(off)) / std::tanh(4.0) : p.shape == 2 ? lfo.tri(off) : lfo.sine(off);
                return 1 - p.depth * (0.5 - 0.5 * s);
            };
            L[i] *= float(wave(0));
            R[i] *= float(wave(p.pan ? 0.5 : 0.0));
            lfo.tick();
        }
    }

private:
    TremoloParams p;
    Lfo lfo;
    double fs = 48000;
};

struct RingModParams { double freqHz = 120, mix = 1; int shape = 0; };
class RingMod {
public:
    void prepare(double sampleRate) { fs = sampleRate; lfo = {}; lfo.setRate(p.freqHz, fs); }
    void set(const RingModParams& np) { p = np; lfo.setRate(p.freqHz, fs); }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            const double c = p.shape == 1 ? std::tanh(6 * lfo.sine()) / std::tanh(6.0) : lfo.sine();
            const double g = 1 - p.mix + p.mix * c;
            L[i] = float(L[i] * g);
            R[i] = float(R[i] * g);
            lfo.tick();
        }
    }

private:
    RingModParams p;
    Lfo lfo;
    double fs = 48000;
};

// =============================================================================================
// Widener: Haas delay on the right side (makes a mono voice wide) plus mid / side width.
// =============================================================================================
struct WidenerParams { double haasMs = 0, width = 1; };
class Widener {
public:
    void prepare(double sampleRate) { fs = sampleRate; dl.prepare(int(0.04 * fs)); }
    void set(const WidenerParams& np) { p = np; }
    void process(float* L, float* R, int n) {
        const int d = int(std::round(p.haasMs * 0.001 * fs));
        for (int i = 0; i < n; ++i) {
            dl.push(R[i]);
            const double r = d > 0 ? dl.tap(d) : R[i];
            const double m = 0.5 * (L[i] + r), s = 0.5 * (L[i] - r) * p.width;
            L[i] = float(m + s);
            R[i] = float(m - s);
        }
    }

private:
    WidenerParams p;
    DelayLine dl;
    double fs = 48000;
};

// =============================================================================================
// Delay (echo): filtered feedback, optional ping-pong, and ducking (echoes duck while you talk).
// =============================================================================================
struct DelayParams { double timeMs = 350, feedback = 0.35, mix = 0.25, lowCutHz = 200, highCutHz = 6000, duck = 0; bool pingPong = false; };
class Delay {
public:
    void prepare(double sampleRate) {
        fs = sampleRate;
        for (auto& d : dl) d.prepare(int(2.05 * fs));
        for (auto& a : st) for (auto& s : a) s.reset();
        env = {};
        env.set(5, 250, fs);
        fresh = true;
        update();
    }
    void set(const DelayParams& np) { p = np; update(); }
    void clear() { for (auto& d : dl) d.clear(); for (auto& a : st) for (auto& s : a) s.reset(); env.env = 0; fresh = true; }
    void process(float* L, float* R, int n) {
        const double target = std::clamp(p.timeMs, 1.0, 2000.0) * 0.001 * fs;
        if (fresh) { smoothT = target; fresh = false; } // glide only on later changes
        for (int i = 0; i < n; ++i) {
            smoothT += (target - smoothT) * 0.0005; // glide on time changes (tape-style), no clicks
            const double lev = env.tick(std::max(std::abs(L[i]), std::abs(R[i])));
            const double duckG = 1 - p.duck * std::clamp((lev + 45) / 30, 0.0, 1.0);
            double wet[2] = {dl[0].read(smoothT), dl[1].read(smoothT)};
            for (int c = 0; c < 2; ++c) {
                if (lcOn) wet[c] = st[c][0].tick(lc, wet[c]);
                if (hcOn) wet[c] = st[c][1].tick(hc, wet[c]);
            }
            if (p.pingPong) {
                const double mono = 0.5 * (L[i] + R[i]);
                dl[0].push(float(mono + wet[1] * p.feedback));
                dl[1].push(float(wet[0] * p.feedback));
            } else {
                dl[0].push(float(L[i] + wet[0] * p.feedback));
                dl[1].push(float(R[i] + wet[1] * p.feedback));
            }
            L[i] = float(L[i] + wet[0] * p.mix * duckG);
            R[i] = float(R[i] + wet[1] * p.mix * duckG);
        }
    }

private:
    void update() {
        lcOn = p.lowCutHz > 21;
        hcOn = p.highCutHz < 19500;
        lc = svfDesign(FilterType::LowCut, std::clamp(p.lowCutHz, 20.0, 5000.0), 0.70710678, 0, fs);
        hc = svfDesign(FilterType::HighCut, std::clamp(p.highCutHz, 500.0, 20000.0), 0.70710678, 0, fs);
        p.feedback = std::clamp(p.feedback, 0.0, 0.95);
    }
    DelayParams p;
    DelayLine dl[2];
    SvfCoeffs lc, hc;
    SvfState st[2][2];
    EnvDb env;
    double fs = 48000, smoothT = 16800;
    bool lcOn = true, hcOn = true, fresh = true;
};

// =============================================================================================
// Reverb: Schroeder / Moorer network as in the public-domain Freeverb design: 8 parallel damped comb
// filters into 4 series all-passes per side (right side tuned 23 samples longer), plus pre-delay
// and low / high cut on the reverb only.
// =============================================================================================
struct ReverbParams { double size = 0.6, damp = 0.5, preDelayMs = 20, lowCutHz = 150, highCutHz = 8000, width = 1, mix = 0.2; };
class Reverb {
public:
    void prepare(double sampleRate) {
        fs = sampleRate;
        static const int combT[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617}, apT[4] = {556, 441, 341, 225};
        const double k = fs / 44100.0;
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < 8; ++i) { comb[c][i].len = int((combT[i] + 23 * c) * k); comb[c][i].buf.assign(size_t(comb[c][i].len), 0.0f); comb[c][i].pos = 0; comb[c][i].store = 0; }
            for (int i = 0; i < 4; ++i) { ap[c][i].len = int((apT[i] + 23 * c) * k); ap[c][i].buf.assign(size_t(ap[c][i].len), 0.0f); ap[c][i].pos = 0; }
            for (auto& s : st[c]) s.reset();
        }
        pre.prepare(int(0.21 * fs));
        update();
    }
    void set(const ReverbParams& np) { p = np; update(); }
    void clear() {
        for (int c = 0; c < 2; ++c) {
            for (auto& cb : comb[c]) { std::fill(cb.buf.begin(), cb.buf.end(), 0.0f); cb.store = 0; }
            for (auto& a : ap[c]) std::fill(a.buf.begin(), a.buf.end(), 0.0f);
            for (auto& s : st[c]) s.reset();
        }
        pre.clear();
    }
    void process(float* L, float* R, int n) {
        const int pd = std::max(0, int(p.preDelayMs * 0.001 * fs));
        for (int i = 0; i < n; ++i) {
            pre.push(0.5f * (L[i] + R[i]));
            const float in = (pd > 0 ? pre.tap(pd) : pre.tap(0)) * 0.03f;
            double out[2];
            for (int c = 0; c < 2; ++c) {
                double acc = 0;
                for (auto& cb : comb[c]) acc += cb.tick(in, fbk, dmp);
                for (auto& a : ap[c]) acc = a.tick(float(acc));
                if (lcOn) acc = st[c][0].tick(lc, acc);
                if (hcOn) acc = st[c][1].tick(hc, acc);
                out[c] = acc;
            }
            const double w1 = 0.5 * (1 + p.width), w2 = 0.5 * (1 - p.width);
            const double wl = out[0] * w1 + out[1] * w2, wr = out[1] * w1 + out[0] * w2;
            L[i] = float(L[i] * (1 - 0.5 * p.mix) + wl * p.mix * 3);
            R[i] = float(R[i] * (1 - 0.5 * p.mix) + wr * p.mix * 3);
        }
    }

private:
    struct Comb {
        std::vector<float> buf;
        int len = 1, pos = 0;
        float store = 0;
        float tick(float x, float fb, float damp) {
            const float y = buf[size_t(pos)];
            store = y * (1 - damp) + store * damp;
            buf[size_t(pos)] = x + store * fb;
            if (++pos >= len) pos = 0;
            return y;
        }
    };
    struct Allpass {
        std::vector<float> buf;
        int len = 1, pos = 0;
        float tick(float x) {
            const float b = buf[size_t(pos)];
            buf[size_t(pos)] = x + b * 0.5f;
            if (++pos >= len) pos = 0;
            return b - x;
        }
    };
    void update() {
        fbk = float(0.7 + 0.28 * std::clamp(p.size, 0.0, 1.0));
        dmp = float(0.4 * std::clamp(p.damp, 0.0, 1.0));
        lcOn = p.lowCutHz > 21;
        hcOn = p.highCutHz < 19500;
        lc = svfDesign(FilterType::LowCut, std::clamp(p.lowCutHz, 20.0, 2000.0), 0.70710678, 0, fs);
        hc = svfDesign(FilterType::HighCut, std::clamp(p.highCutHz, 1000.0, 20000.0), 0.70710678, 0, fs);
    }
    ReverbParams p;
    Comb comb[2][8];
    Allpass ap[2][4];
    DelayLine pre;
    SvfCoeffs lc, hc;
    SvfState st[2][2];
    double fs = 48000;
    float fbk = 0.84f, dmp = 0.2f;
    bool lcOn = true, hcOn = true;
};

// =============================================================================================
// Pitch tracking for pitch correction: YIN (de Cheveigne and Kawahara 2002) on a 12 kHz copy,
// 43 ms window, run every 5.3 ms. 70-600 Hz.
// =============================================================================================
class PitchTracker {
public:
    static constexpr int kDec = 4, kWin = 512, kTauMin = 20, kTauMax = 171, kHop = 64, kBuf = 1024;
    void prepare(double sampleRate) {
        fs = sampleRate;
        c0 = svfDesign(FilterType::HighCut, 4000, butterQ(2, 0), 0, fs);
        c1 = svfDesign(FilterType::HighCut, 4000, butterQ(2, 1), 0, fs);
        s0.reset(); s1.reset();
        std::fill(std::begin(ring), std::end(ring), 0.0f);
        pos = 0; count = 0; dec = 0; f0 = 0;
    }
    /** Feed one sample. Returns true when a new estimate is ready (f0 = 0 means no pitch). */
    bool push(float x) {
        const double y = s1.tick(c1, s0.tick(c0, x));
        if (++dec < kDec) return false;
        dec = 0;
        ring[pos++ & (kBuf - 1)] = float(y);
        if (++count < kHop) return false;
        count = 0;
        f0 = estimate();
        return true;
    }
    double pitch() const { return f0; }

private:
    double estimate() {
        float x[kWin + kTauMax + 2];
        const int n = kWin + kTauMax + 1;
        for (int i = 0; i < n; ++i) x[i] = ring[(pos - uint32_t(n) + uint32_t(i)) & (kBuf - 1)];
        double e = 0;
        for (int i = 0; i < kWin; ++i) e += double(x[i]) * x[i];
        if (e / kWin < 1e-6) return 0; // quiet (about -60 dBFS)
        double run = 0;
        double cm[kTauMax + 2];
        cm[0] = 1;
        for (int tau = 1; tau <= kTauMax; ++tau) {
            double s = 0;
            for (int j = 0; j < kWin; ++j) { const double d = double(x[j]) - x[j + tau]; s += d * d; }
            run += s;
            cm[tau] = run > 0 ? s * tau / run : 1;
        }
        for (int tau = kTauMin; tau < kTauMax; ++tau)
            if (cm[tau] < 0.12) {
                while (tau + 1 < kTauMax && cm[tau + 1] < cm[tau]) ++tau;
                const double a = cm[tau - 1], b = cm[tau], c = cm[tau + 1], den = a - 2 * b + c;
                const double t = tau + (std::abs(den) > 1e-12 ? 0.5 * (a - c) / den : 0.0);
                return fs / kDec / t;
            }
        return 0;
    }
    double fs = 48000, f0 = 0;
    SvfCoeffs c0, c1;
    SvfState s0, s1;
    float ring[kBuf] = {};
    uint32_t pos = 0;
    int count = 0, dec = 0;
};

/** Nearest allowed note (Hz) for a pitch in a key and scale. scale: 0 chromatic, 1 major, 2 minor, 3 pentatonic. */
inline double nearestNoteHz(double hz, int key, int scale) {
    static const int masks[4] = {0xFFF, 0xAB5, 0x5AD, 0x295}; // bit n = semitone n above the key is allowed
    const double midi = 69 + 12 * std::log2(hz / 440.0);
    double best = midi, bestD = 1e9;
    for (int m = int(std::floor(midi)) - 2; m <= int(std::ceil(midi)) + 2; ++m) {
        const int deg = ((m - key) % 12 + 12) % 12;
        if (!(masks[std::clamp(scale, 0, 3)] >> deg & 1)) continue;
        if (std::abs(m - midi) < bestD) { bestD = std::abs(m - midi); best = m; }
    }
    return 440.0 * std::pow(2.0, (best - 69) / 12.0);
}

struct PitchCorrectParams { int key = 0, scale = 0; double speedMs = 40, amount = 1, mix = 1; };
class PitchCorrect {
public:
    void prepare(double sampleRate) { fs = sampleRate; tr.prepare(fs); for (auto& s : sh) { s.prepare(fs, 60); s.setGrainMs(30); s.setRatio(1); } ratio = 1; target = 1; }
    void set(const PitchCorrectParams& np) { p = np; }
    void clear() { tr.prepare(fs); for (auto& s : sh) s.reset(); ratio = target = 1; }
    double latency() const { return sh[0].latency(); }
    double detectedHz() const { return tr.pitch(); }
    void process(float* L, float* R, int n) {
        const double k = p.speedMs <= 0.5 ? 0.0 : coefTau(p.speedMs, fs);
        for (int i = 0; i < n; ++i) {
            if (tr.push(0.5f * (L[i] + R[i]))) {
                const double f = tr.pitch();
                if (f > 0) {
                    const double cents = 1200 * std::log2(nearestNoteHz(f, p.key, p.scale) / f) * std::clamp(p.amount, 0.0, 1.0);
                    target = std::pow(2.0, cents / 1200);
                } else target = 1; // unvoiced: let it through unchanged
            }
            ratio = target + (ratio - target) * k;
            sh[0].setRatio(ratio);
            sh[1].setRatio(ratio);
            const float l = sh[0].tick(L[i]), r = sh[1].tick(R[i]);
            L[i] = float(l * p.mix + L[i] * (1 - p.mix)); // (the corrected path is ~15 ms late; Mix below 100 % gives a doubled sound)
            R[i] = float(r * p.mix + R[i] * (1 - p.mix));
        }
    }

private:
    PitchCorrectParams p;
    PitchTracker tr;
    PitchShifter sh[2];
    double fs = 48000, ratio = 1, target = 1;
};

// =============================================================================================
// Vocoder: 16 bands (100 Hz-8 kHz). Your voice's level in each band shapes the same band of a
// built-in synth (band-limited saws: one note or a chord). Hiss above 5 kHz passes through so
// consonants stay clear. Output is level-matched to the input.
// =============================================================================================
struct VocoderParams { int note = 45; int chord = 0; double releaseMs = 60, hiss = 0.3, mix = 1; };
class Vocoder {
public:
    static constexpr int kBands = 16;
    void prepare(double sampleRate) {
        fs = sampleRate;
        for (int b = 0; b < kBands; ++b) {
            const double f = 100 * std::pow(80.0, double(b) / (kBands - 1));
            bc[b] = bandpassDesign(f, 6.0, fs);
            mod[b].reset(); car[b].reset();
            env[b] = 0;
        }
        for (auto& ph : osc) ph = 0;
        hiss = svfDesign(FilterType::LowCut, 5000, 0.70710678, 0, fs);
        hs.reset();
        inMs = outMs = 1e-6;
        update();
    }
    void set(const VocoderParams& np) { p = np; update(); }
    void clear() { for (int b = 0; b < kBands; ++b) { mod[b].reset(); car[b].reset(); env[b] = 0; } hs.reset(); inMs = outMs = 1e-6; }
    void process(float* L, float* R, int n) {
        const double msC = coefTau(300, fs);
        for (int i = 0; i < n; ++i) {
            const double v = 0.5 * (L[i] + R[i]);
            double c = 0;
            for (int k = 0; k < voices; ++k) c += saw(k);
            c *= 0.5 / voices;
            double y = 0;
            for (int b = 0; b < kBands; ++b) {
                const double m = std::abs(mod[b].tick(bc[b], v));
                env[b] = m > env[b] ? m + (env[b] - m) * att : m + (env[b] - m) * rel;
                y += car[b].tick(bc[b], c) * env[b];
            }
            y += hs.tick(hiss, v) * p.hiss;
            inMs = v * v + (inMs - v * v) * msC;
            outMs = y * y + (outMs - y * y) * msC;
            const double g = std::clamp(std::sqrt(inMs / std::max(outMs, 1e-12)), 0.0, 30.0);
            const double out = y * g;
            L[i] = float(L[i] + (out - L[i]) * p.mix);
            R[i] = float(R[i] + (out - R[i]) * p.mix);
        }
    }

private:
    double saw(int k) { // PolyBLEP band-limited sawtooth
        double& ph = osc[size_t(k)];
        const double dt = inc[size_t(k)];
        double s = 2 * ph - 1;
        if (ph < dt) { const double t = ph / dt; s -= t + t - t * t - 1; }
        else if (ph > 1 - dt) { const double t = (ph - 1) / dt; s -= t * t + t + t + 1; }
        ph += dt;
        if (ph >= 1) ph -= 1;
        return s;
    }
    void update() {
        static const int chords[4][3] = {{0, 0, 0}, {0, 4, 7}, {0, 3, 7}, {0, 7, 12}};
        const int ch = std::clamp(p.chord, 0, 3);
        voices = ch ? 3 : 1;
        for (int k = 0; k < 3; ++k) inc[size_t(k)] = 440.0 * std::pow(2.0, (p.note + chords[ch][k] - 69) / 12.0) / fs;
        att = coefTau(2, fs);
        rel = coefTau(std::max(5.0, p.releaseMs), fs);
    }
    VocoderParams p;
    SvfCoeffs bc[kBands], hiss;
    SvfState mod[kBands], car[kBands], hs;
    double env[kBands] = {};
    std::array<double, 3> osc{}, inc{};
    int voices = 1;
    double fs = 48000, att = 0, rel = 0, inMs = 1e-6, outMs = 1e-6;
};

// =============================================================================================
// Hum remover: narrow notches at 50 or 60 Hz and its harmonics.
// =============================================================================================
struct HumParams { int base = 1; int harmonics = 4; double q = 20; };
class HumRemover {
public:
    static constexpr int kMax = 8;
    void prepare(double sampleRate) { fs = sampleRate; for (auto& c : st) for (auto& s : c) s.reset(); update(); }
    void set(const HumParams& np) { p = np; update(); }
    void process(float* L, float* R, int n) {
        float* io[2] = {L, R};
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) {
                double y = io[c][i];
                for (int h = 0; h < count; ++h) y = st[c][size_t(h)].tick(nc[size_t(h)], y);
                io[c][i] = float(y);
            }
    }

private:
    void update() {
        const double f0 = p.base == 0 ? 50.0 : 60.0;
        count = std::clamp(p.harmonics, 1, kMax);
        for (int h = 0; h < count; ++h) nc[size_t(h)] = svfDesign(FilterType::Notch, f0 * (h + 1), std::clamp(p.q, 2.0, 100.0), 0, fs);
    }
    HumParams p;
    std::array<SvfCoeffs, kMax> nc{};
    std::array<std::array<SvfState, kMax>, 2> st{};
    int count = 4;
    double fs = 48000;
};

// =============================================================================================
// Utility: gain, constant-power pan, width, mono, polarity, swap.
// =============================================================================================
struct UtilityParams { double gainDb = 0, pan = 0, width = 1; bool mono = false, invL = false, invR = false, swap = false; };
class Utility {
public:
    void prepare(double) {}
    void set(const UtilityParams& np) {
        p = np;
        g = dbToLin(p.gainDb);
        const double a = (std::clamp(p.pan, -1.0, 1.0) + 1) * 0.25 * kPi; // -1 left .. +1 right
        // normalized so the centre is unity (a mono voice keeps its level when centred)
        pl = std::cos(a) * std::sqrt(2.0);
        pr = std::sin(a) * std::sqrt(2.0);
    }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            double l = L[i], r = R[i];
            if (p.swap) std::swap(l, r);
            if (p.invL) l = -l;
            if (p.invR) r = -r;
            if (p.mono) l = r = 0.5 * (l + r);
            const double m = 0.5 * (l + r), s = 0.5 * (l - r) * p.width;
            l = m + s;
            r = m - s;
            L[i] = float(l * g * std::min(1.0, pl));
            R[i] = float(r * g * std::min(1.0, pr));
        }
    }

private:
    UtilityParams p;
    double g = 1, pl = 1, pr = 1;
};

// =============================================================================================
// Voice changer (Voice FX): one effect holding every voice, so switching is a setting change, not a
// chain rebuild. Each voice is a tuned combination of the effects above. Switching fades the voice
// out to your normal voice over 20 ms, clears the old voice's echoes, sets up the new one and fades
// it in, so there's never a click or a gap. Off passes your voice through untouched.
// =============================================================================================
class VoiceChanger {
public:
    static constexpr int kVoices = 22; // including Off (0)
    void prepare(double sampleRate) {
        fs = sampleRate;
        sh.prepare(fs, 110);
        pc.prepare(fs);
        voc.prepare(fs);
        ring.prepare(fs);
        sat.prepare(fs);
        lofi.prepare(fs);
        for (auto& b : tone) b.prepare(fs);
        vib.prepare(fs);
        ch.prepare(fs);
        fl.prepare(fs);
        dl.prepare(fs);
        rv.prepare(fs);
        step = 1.0 / (0.02 * fs);
        cur = 0;
        g = 0;
        configure(0);
    }
    void set(int voice, double mixAmount, double outDb) {
        target = std::clamp(voice, 0, kVoices - 1);
        mix = std::clamp(mixAmount, 0.0, 1.0);
        out = dbToLin(outDb);
    }
    int voice() const { return cur; }
    /** Hiss is part of these voices (radio, walkie-talkie), so they aren't silent on silence. */
    static bool hisses(int v) { return v == 10 || v == 11; }
    void process(float* L, float* R, int n) {
        for (int start = 0; start < n; start += kChunk) {
            const int len = std::min(kChunk, n - start);
            float* l = L + start;
            float* r = R + start;
            // Switch only at a chunk boundary once the old voice has faded out completely.
            if (cur != target && g <= 0) { cur = target; configure(cur); }
            if (cur == 0 && g <= 0) continue; // Off: untouched
            std::copy_n(l, len, wl);
            std::copy_n(r, len, wr);
            if (cur != 0) chain(len);
            for (int i = 0; i < len; ++i) {
                g = (cur != target || cur == 0) ? std::max(0.0, g - step) : std::min(1.0, g + step);
                const double k = g * mix;
                l[i] = float(l[i] + (wl[i] * out - l[i]) * k);
                r[i] = float(r[i] + (wr[i] * out - r[i]) * k);
            }
        }
    }

private:
    static constexpr int kChunk = 64;
    struct On { bool pitch = false, tune = false, voc = false, ring = false, sat = false, lofi = false, tone = false, vib = false, ch = false, fl = false, dl = false, rv = false; };
    void chain(int n) {
        if (on.pitch)
            for (int i = 0; i < n; ++i) wl[i] = wr[i] = sh.tick(0.5f * (wl[i] + wr[i]));
        if (on.tune) pc.process(wl, wr, n);
        if (on.voc) voc.process(wl, wr, n);
        if (on.ring) ring.process(wl, wr, n);
        if (on.sat) sat.process(wl, wr, n);
        if (on.lofi) lofi.process(wl, wr, n);
        if (on.tone)
            for (auto& b : tone) { b.smooth(n); b.process(wl, wr, n); }
        if (on.vib) vib.process(wl, wr, n);
        if (on.ch) ch.process(wl, wr, n);
        if (on.fl) fl.process(wl, wr, n);
        if (on.dl) dl.process(wl, wr, n);
        if (on.rv) rv.process(wl, wr, n);
        if (gain != 1.0)
            for (int i = 0; i < n; ++i) { wl[i] = float(wl[i] * gain); wr[i] = float(wr[i] * gain); }
    }
    void eq(int i, FilterType t, double f, double gainDb, double q = 0.707) {
        EqBandParams p;
        p.on = true;
        p.type = t;
        p.freq = f;
        p.gain = gainDb;
        p.q = q;
        p.slope = 1;
        tone[size_t(i)].setTarget(p);
    }
    /** Audio thread, while the voice is faded out: set up voice `v` and clear every leftover tail. */
    void configure(int v) {
        on = {};
        gain = 1;
        for (auto& b : tone) { b.setTarget({}); b.reset(); }
        sh.reset();
        pc.clear();
        voc.clear();
        sat.clear();
        lofi.clear();
        vib.clear();
        ch.clear();
        fl.clear();
        dl.clear();
        rv.clear();
        auto pitch = [&](double semis, double grainMs = 40) { on.pitch = true; sh.setRatio(std::pow(2.0, semis / 12)); sh.setGrainMs(grainMs); };
        auto lo = [&](double lc, double hc, double drive, double bits = 16, double rate = 48000, double noise = -90) { on.lofi = true; lofi.set({lc, hc, drive, bits, rate, noise, 1}); };
        auto verb = [&](double size, double damp, double pre, double m, double lc = 150, double hc = 8000) { on.rv = true; rv.set({size, damp, pre, lc, hc, 1, m}); };
        auto echo = [&](double ms, double fb, double m, bool pp = false, double hc = 6000) { on.dl = true; dl.set({ms, fb, m, 200, hc, 0, pp}); };
        switch (v) {
            case 1: // Robot: low ring mod and a short metallic comb
                on.ring = true; ring.set({55, 1, 0});
                on.fl = true; fl.set({0.01, 0, 6, 0.75, 0.6});
                break;
            case 2: pitch(7); on.tone = true; eq(0, FilterType::Bell, 3500, 2, 0.8); break;                        // Chipmunk
            case 3: pitch(12, 25); break;                                                                       // Helium
            case 4: pitch(-5, 50); on.tone = true; eq(0, FilterType::LowShelf, 120, 3); break;                  // Deep voice
            case 5: pitch(-12, 60); on.sat = true; sat.set({12, 1, 12000, 1, -6}); on.tone = true; eq(0, FilterType::LowShelf, 150, 4); verb(0.35, 0.6, 5, 0.15); break; // Monster
            case 6: pitch(-7, 50); on.ring = true; ring.set({30, 0.3, 0}); on.sat = true; sat.set({18, 2, 9000, 0.6, -6}); verb(0.85, 0.4, 20, 0.25); break; // Demon
            case 7: pitch(3); on.ring = true; ring.set({440, 0.7, 0}); on.ch = true; ch.set({2, 6, 12, 0.5, 1, 0}); break; // Alien
            case 8: on.ring = true; ring.set({30, 1, 0}); on.sat = true; sat.set({6, 0, 20000, 1, 0}); break;   // Dalek
            case 9: lo(300, 3400, 6); break;                                                                   // Telephone
            case 10: lo(200, 4500, 4, 16, 48000, -52); break;                                                  // AM radio
            case 11: lo(500, 2800, 16, 16, 11025, -45); break;                                                 // Walkie-talkie
            case 12: lo(600, 4000, 20); gain = 0.8; break;                                                     // Megaphone
            case 13: echo(180, 0.45, 0.3, false, 3000); verb(0.9, 0.5, 30, 0.35); break;                       // Cave
            case 14: verb(0.97, 0.3, 60, 0.4); break;                                                          // Cathedral
            case 15: echo(320, 0.5, 0.35, true); break;                                                        // Echo
            case 16: lo(20, 700, 0); on.vib = true; vib.set({1.2, 40}); on.ch = true; ch.set({0.3, 5, 15, 0.5, 1, 0}); gain = 1.4; break; // Underwater
            case 17: on.vib = true; vib.set({0.7, 60}); on.ch = true; ch.set({0.4, 6, 14, 0.4, 1, 0}); break;  // Drunk
            case 18: pitch(-2, 50); on.sat = true; sat.set({4, 0, 20000, 1, 0}); on.tone = true; eq(0, FilterType::Bell, 3000, 3, 0.8); echo(120, 0.2, 0.25); verb(0.85, 0.45, 35, 0.25); break; // Stadium announcer
            case 19: on.tune = true; pc.set({0, 0, 0, 1, 1}); break;                                           // Hard auto-tune
            case 20: on.voc = true; voc.set({48, 1, 50, 0.3, 1}); break;                                       // Robot choir (C3 major)
            case 21: pitch(5); on.fl = true; fl.set({0.1, 3, 2, 0.5, 0.5}); on.tone = true; eq(0, FilterType::LowShelf, 200, -6); verb(0.95, 0.3, 40, 0.45); break; // Ghost
            default: break;                                                                                    // Off
        }
    }
    double fs = 48000, step = 0.001, g = 0, mix = 1, out = 1, gain = 1;
    int cur = 0, target = 0;
    On on;
    float wl[kChunk] = {}, wr[kChunk] = {};
    PitchShifter sh;
    PitchCorrect pc;
    Vocoder voc;
    RingMod ring;
    Saturation sat;
    LoFi lofi;
    std::array<EqBand, 2> tone;
    Vibrato vib;
    Chorus ch;
    Flanger fl;
    Delay dl;
    Reverb rv;
};

} // namespace jm::dsp
