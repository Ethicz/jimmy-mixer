// Checks the built-in effects against their references. Included by engine_test.cpp (uses its CHECK macro).
//  - EQ: every filter type against the RBJ Audio EQ Cookbook biquad response (an independent formula),
//    and the real filter's measured impulse response against the analytic curve the UI draws.
//  - Compressor: steady-state levels against the Giannoulis et al. static curve; auto make-up.
//  - Gate: opens, closes to its range, hysteresis holds state between the two thresholds.
//  - Limiter: never exceeds the ceiling on +12 dB peaks; transparent below it; latency as reported.
#pragma once

#include <random>

#include "fx/Builtins.h"
#include "fx/Dsp.h"

namespace dspcheck {
using namespace jm::dsp;
constexpr double fs = 48000;

/** RBJ cookbook biquad magnitude in dB. */
inline double rbjDb(FilterType t, double f0, double q, double g, double f) {
    const double A = std::pow(10, g / 40), w0 = 2 * kPi * f0 / fs, cw = std::cos(w0), al = std::sin(w0) / (2 * q), sA = std::sqrt(A);
    double b0, b1, b2, a0, a1, a2;
    switch (t) {
        case FilterType::Bell: b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A; break;
        case FilterType::LowShelf:
            b0 = A * ((A + 1) - (A - 1) * cw + 2 * sA * al); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - 2 * sA * al);
            a0 = (A + 1) + (A - 1) * cw + 2 * sA * al; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - 2 * sA * al; break;
        case FilterType::HighShelf:
            b0 = A * ((A + 1) + (A - 1) * cw + 2 * sA * al); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - 2 * sA * al);
            a0 = (A + 1) - (A - 1) * cw + 2 * sA * al; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - 2 * sA * al; break;
        case FilterType::LowCut: b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
        case FilterType::HighCut: b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
        default: b0 = 1; b1 = -2 * cw; b2 = 1; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
    }
    const std::complex<double> z1 = std::polar(1.0, -2 * kPi * f / fs), z2 = z1 * z1;
    return linToDb(std::abs((b0 + b1 * z1 + b2 * z2) / (a0 + a1 * z1 + a2 * z2)));
}

/** Measured magnitude (dB) of an EqBand at frequency f, from its impulse response. */
struct Measured {
    std::vector<float> h; // impulse response
    explicit Measured(const EqBandParams& p) {
        EqBand band;
        band.setTarget(p);
        band.prepare(fs);
        const int n = 1 << 16;
        h.assign(size_t(n), 0.0f);
        std::vector<float> R(size_t(n), 0.0f);
        h[0] = R[0] = 1.0f;
        band.process(h.data(), R.data(), n);
    }
    /** DFT of the impulse response at exactly f (no bin rounding). */
    double db(double f) const {
        const std::complex<double> step = std::polar(1.0, -2 * kPi * f / fs);
        std::complex<double> w(1), acc(0);
        for (size_t i = 0; i < h.size(); ++i) {
            acc += double(h[i]) * w;
            w *= step;
            if ((i & 1023) == 1023) w /= std::abs(w); // keep |w| = 1
        }
        return linToDb(std::abs(acc));
    }
};

inline double peakDb(const std::vector<float>& x, size_t from) {
    float m = 0;
    for (size_t i = from; i < x.size(); ++i) m = std::max(m, std::abs(x[i]));
    return linToDb(m);
}
inline std::vector<float> sine(double f, double db, double seconds) {
    std::vector<float> v(size_t(seconds * fs));
    const double a = dbToLin(db);
    for (size_t i = 0; i < v.size(); ++i) v[i] = float(a * std::sin(2 * kPi * f * double(i) / fs));
    return v;
}
template <class P>
void run(P& proc, std::vector<float>& x) {
    std::vector<float> r = x;
    for (size_t i = 0; i < x.size(); i += 240) {
        const int n = int(std::min<size_t>(240, x.size() - i));
        proc.process(x.data() + i, r.data() + i, n);
    }
}

/** Writes the EQ's measured curves for the UI test (tests/eq_curve_test.mjs). */
inline void writeReference(const juce::File& f) {
    juce::Array<juce::var> cases;
    const std::vector<EqBandParams> ps = {
        {true, FilterType::Bell, 1000, 6, 1, 1},        {true, FilterType::Bell, 250, -9, 4, 1},
        {true, FilterType::LowShelf, 120, 4, 0.707, 1}, {true, FilterType::HighShelf, 9000, -5, 0.707, 1},
        {true, FilterType::LowCut, 90, 0, 0.707, 2},    {true, FilterType::HighCut, 12000, 0, 0.707, 4},
        {true, FilterType::Notch, 3000, 0, 6, 1},       {true, FilterType::LowCut, 200, 0, 2, 1},
    };
    const double probe[] = {25, 50, 90, 120, 250, 500, 1000, 2000, 3000, 5000, 9000, 12000, 16000, 20000};
    for (auto& p : ps) {
        Measured m(p);
        auto* o = new juce::DynamicObject();
        o->setProperty("type", int(p.type));
        o->setProperty("freq", p.freq);
        o->setProperty("gain", p.gain);
        o->setProperty("q", p.q);
        o->setProperty("slope", p.slope);
        juce::Array<juce::var> pts;
        for (double fq : probe) {
            juce::Array<juce::var> pt;
            pt.add(fq);
            pt.add(m.db(fq));
            pts.add(pt);
        }
        o->setProperty("points", pts);
        cases.add(juce::var(o));
    }
    f.replaceWithText(juce::JSON::toString(cases));
}

inline void runAll(int& failures) {
    std::puts("built-in EQ (vs RBJ cookbook and measured)");
    {
        const FilterType types[] = {FilterType::Bell, FilterType::LowShelf, FilterType::HighShelf, FilterType::LowCut, FilterType::HighCut, FilterType::Notch};
        double worstRbj = 0, worstMeasured = 0;
        for (FilterType t : types)
            for (double f0 : {60.0, 1000.0, 8000.0})
                for (double q : {0.5, 0.707, 2.0})
                    for (double g : {-12.0, 6.0}) {
                        EqBandParams p{true, t, f0, g, q, 1};
                        const SvfCoeffs c = svfDesign(t, f0, q, g, fs);
                        Measured m(p);
                        for (double f = 30; f < 20000; f *= 1.37) {
                            const double ours = linToDb(svfMagnitude(c, f, fs));
                            worstRbj = std::max(worstRbj, std::abs(ours - rbjDb(t, f0, q, g, f)));
                            if (ours > -60) worstMeasured = std::max(worstMeasured, std::abs(ours - m.db(f)));
                        }
                    }
        std::printf("       largest difference: vs cookbook %.4f dB, measured vs drawn curve %.4f dB\n", worstRbj, worstMeasured);
        CHECK(worstRbj < 0.01, "all 6 filter types match the RBJ cookbook response");
        CHECK(worstMeasured < 0.05, "the real filter's measured response matches the curve the UI draws");

        Measured bell({true, FilterType::Bell, 1000, 6, 1, 1});
        CHECK(std::abs(bell.db(1000) - 6.0) < 0.05, "bell +6 dB at 1 kHz measures +6 dB");
        Measured hp24({true, FilterType::LowCut, 100, 0, 0.707, 2});
        CHECK(std::abs(hp24.db(100) + 3.01) < 0.1, "24 dB/oct low cut is -3 dB at its frequency (Butterworth)");
        CHECK(std::abs(hp24.db(25) + 48.2) < 0.5, "...and about -48 dB two octaves below");
        Measured hp48({true, FilterType::LowCut, 100, 0, 0.707, 4});
        CHECK(std::abs(hp48.db(100) + 3.01) < 0.1 && hp48.db(50) < -46, "48 dB/oct low cut: -3 dB at cutoff, -48 one octave below");

        // Sweep every knob fast on loud noise: must stay finite and bounded.
        EqBand band;
        band.prepare(fs);
        std::mt19937 rng(7);
        std::uniform_real_distribution<float> u(-1, 1);
        bool sane = true;
        float buf[2][32];
        for (int blk = 0; blk < 6000; ++blk) {
            const double ph = blk / 6000.0;
            band.setTarget({true, FilterType(blk / 1000 % 6), 20 * std::pow(1000, ph), 24 * std::sin(blk * 0.05), 0.1 + 17 * std::abs(std::cos(blk * 0.03)), 1 + blk / 1500 % 3});
            for (int i = 0; i < 32; ++i) buf[0][i] = buf[1][i] = u(rng);
            band.smooth(32);
            band.process(buf[0], buf[1], 32);
            for (int i = 0; i < 32; ++i) sane = sane && std::isfinite(buf[0][i]) && std::abs(buf[0][i]) < 1000;
        }
        CHECK(sane, "EQ stays stable while every setting is swept fast");

        Spectrum sp;
        auto s = sine(1000, -6, 0.2);
        sp.push(s.data(), s.data(), int(s.size()));
        float bands[64];
        sp.compute(fs, bands);
        const int bi = int(std::floor(std::log(1000.0 / 20.0) / std::log(1000.0) * 64));
        std::printf("       analyzer reads a -6 dBFS 1 kHz sine as %.2f dB\n", bands[bi]);
        CHECK(std::abs(bands[bi] + 6) < 0.5, "analyzer level is calibrated");
    }

    std::puts("built-in compressor (vs Giannoulis et al. static curve)");
    {
        auto steady = [](CompParams p, double inDb) {
            Compressor c;
            c.set(p);
            c.prepare(fs);
            auto x = sine(1000, inDb, 1.5);
            run(c, x);
            return peakDb(x, x.size() - size_t(0.2 * fs));
        };
        CompParams p;
        p.threshDb = -20; p.ratio = 4; p.kneeDb = 0; p.attackMs = 5; p.releaseMs = 200; p.autoMakeup = false;
        double out = steady(p, -10);
        std::printf("       -10 dB in, T -20, 4:1 -> %.2f dB (expect -17.5)\n", out);
        CHECK(std::abs(out + 17.5) < 0.3, "4:1 above threshold follows the static curve");
        CHECK(std::abs(steady(p, -30) + 30) < 0.05, "below threshold the level is untouched");
        p.kneeDb = 6;
        out = steady(p, -20);
        std::printf("       at threshold with a 6 dB soft knee -> %.2f dB (expect %.2f)\n", out, compCurve(-20, -20, 4, 6));
        CHECK(std::abs(out - compCurve(-20, -20, 4, 6)) < 0.3, "soft knee matches the paper's quadratic");
        p.threshDb = -24; p.kneeDb = 6; p.autoMakeup = true;
        CHECK(std::abs(steady(p, -18) + 18) < 0.3, "auto make-up: a -18 dBFS voice comes out at -18 dBFS");
        p.autoMakeup = false; p.mix = 0.5; p.threshDb = -40; p.ratio = 20; p.kneeDb = 0;
        out = steady(p, -10);
        std::printf("       50 %% parallel mix, heavy compression -> %.2f dB (dry half alone is -16.0)\n", out);
        CHECK(out > -16.1 && out < -15.0, "50 % parallel mix keeps the dry signal underneath");

        // Attack timing: a 10 dB step above threshold; after one time constant most of the change has happened.
        Compressor c;
        CompParams q;
        q.threshDb = -30; q.ratio = 10; q.kneeDb = 0; q.attackMs = 10; q.releaseMs = 100; q.autoMakeup = false;
        c.set(q);
        c.prepare(fs);
        std::vector<float> dc(size_t(0.1 * fs), float(dbToLin(-20)));
        run(c, dc);
        const double grAfter = -linToDb(dc[size_t(0.01 * fs)] / dbToLin(-20)), grEnd = -linToDb(dc.back() / dbToLin(-20));
        std::printf("       attack 10 ms: %.1f dB reduction after 10 ms, %.1f dB settled\n", grAfter, grEnd);
        CHECK(std::abs(grEnd - 9) < 0.2 && grAfter > 0.55 * grEnd && grAfter < 0.75 * grEnd, "attack time constant behaves as specified (~63 % in one tau)");
    }

    std::puts("built-in gate");
    {
        GateParams p;
        p.threshDb = -40; p.hystDb = 6; p.attackMs = 1; p.holdMs = 50; p.releaseMs = 50; p.rangeDb = -40; p.scHz = 20;
        Gate g;
        g.set(p);
        g.prepare(fs);
        auto loud = sine(1000, -30, 0.5);
        run(g, loud);
        CHECK(std::abs(peakDb(loud, loud.size() - 4800) + 30) < 0.1, "above threshold: opens and passes audio untouched");
        auto quiet = sine(1000, -50, 1.0);
        run(g, quiet);
        CHECK(std::abs(peakDb(quiet, quiet.size() - 4800) + 90) < 0.5, "below the close threshold: closes to its range (-40 dB)");
        auto mid = sine(1000, -43, 0.5);
        run(g, mid);
        CHECK(peakDb(mid, mid.size() - 4800) < -80, "hysteresis: between the thresholds a closed gate stays closed");
        Gate g2;
        g2.set(p);
        g2.prepare(fs);
        auto a = sine(1000, -30, 0.3), b = sine(1000, -43, 0.5);
        run(g2, a);
        run(g2, b);
        CHECK(std::abs(peakDb(b, b.size() - 4800) + 43) < 0.1, "...and an open gate stays open");
        // Hold: after the signal drops, nothing changes for `hold` ms.
        Gate g3;
        p.holdMs = 200;
        g3.set(p);
        g3.prepare(fs);
        auto c1 = sine(1000, -30, 0.3), c2 = sine(1000, -60, 0.4);
        run(g3, c1);
        run(g3, c2);
        const double during = peakDb(std::vector<float>(c2.begin() + 4800, c2.begin() + 7200), 0);
        CHECK(std::abs(during + 60) < 0.2, "hold keeps it open after the signal drops");
        CHECK(peakDb(c2, c2.size() - 2400) < -95, "...then it closes");
    }

    std::puts("built-in limiter");
    {
        Limiter lim;
        LimiterParams p;
        p.ceilingDb = -1; p.releaseMs = 50;
        lim.set(p);
        lim.prepare(fs);
        std::mt19937 rng(3);
        std::uniform_real_distribution<float> u(-1, 1);
        std::vector<float> x(size_t(fs * 3));
        for (size_t i = 0; i < x.size(); ++i) x[i] = u(rng) * (i % 9000 < 40 ? 4.0f : 0.5f); // bursts of +12 dB peaks
        run(lim, x);
        const double worst = peakDb(x, 0);
        std::printf("       +12 dB peaks into a -1 dB ceiling -> loudest output %.4f dB\n", worst);
        CHECK(worst <= -1.0 + 1e-4, "never goes over the ceiling");
        Limiter clean;
        clean.set(p);
        clean.prepare(fs);
        auto s = sine(1000, -12, 0.5), orig = s;
        run(clean, s);
        double err = 0;
        for (size_t i = size_t(clean.latency()); i < s.size(); ++i) err = std::max(err, double(std::abs(s[i] - orig[i - size_t(clean.latency())])));
        CHECK(err < 1e-4, "below the ceiling it's transparent (just delayed by its look-ahead)");
        CHECK(clean.latency() == 95, "look-ahead latency is 95 samples (2 ms), reported to the mixer");
        p.driveDb = 12;
        Limiter loud;
        loud.set(p);
        loud.prepare(fs);
        auto v = sine(1000, -6, 1.0);
        run(loud, v);
        CHECK(peakDb(v, v.size() - 9600) <= -1.0 + 1e-4 && peakDb(v, v.size() - 9600) > -1.6, "drive pushes level up to the ceiling");
    }

    std::puts("built-in de-esser");
    {
        // A "voice" tone at 300 Hz plus a sharp S at 9 kHz, both at -12 dBFS. Measured over the last
        // half second (whole numbers of cycles of both, so the two don't leak into each other).
        auto mix = [](double sDb) {
            std::vector<float> x(size_t(fs * 1.5));
            for (size_t i = 0; i < x.size(); ++i)
                x[i] = float(dbToLin(-12) * std::sin(2 * kPi * 300 * double(i) / fs) + dbToLin(sDb) * std::sin(2 * kPi * 9000 * double(i) / fs));
            return x;
        };
        auto at = [](const std::vector<float>& x, double f) { // amplitude in dBFS of the f component
            const size_t n = size_t(fs / 2), from = x.size() - n;
            std::complex<double> acc(0);
            for (size_t i = 0; i < n; ++i) acc += double(x[from + i]) * std::polar(1.0, -2 * kPi * f * double(i) / fs);
            return linToDb(2.0 * std::abs(acc) / double(n));
        };
        auto runDe = [](DeEsserParams p, std::vector<float> x) {
            DeEsser d;
            d.set(p);
            d.prepare(fs);
            run(d, x);
            return x;
        };
        DeEsserParams p;
        p.freqHz = 6000; p.threshDb = -30; p.rangeDb = 8;
        const auto split = runDe(p, mix(-12));
        std::printf("       split: voice %.2f dB, S %.2f dB (both went in at -12)\n", at(split, 300), at(split, 9000));
        CHECK(std::abs(at(split, 300) + 12) < 0.2, "split mode leaves the body of the voice alone");
        CHECK(at(split, 9000) < -18.5 && at(split, 9000) > -20.5, "a loud S is cut by about its max cut (8 dB)");
        const auto quiet = runDe(p, mix(-45));
        CHECK(std::abs(at(quiet, 9000) + 45) < 0.2 && std::abs(at(quiet, 300) + 12) < 0.2, "an S below the threshold is untouched");
        auto low = sine(300, -6, 1.5), lowIn = low;
        low = runDe(p, low);
        double err = 0;
        for (size_t i = 0; i < low.size(); ++i) err = std::max(err, double(std::abs(low[i] - lowIn[i])));
        CHECK(err < 1e-5, "a loud low voice with no S passes bit-for-bit (the detector only hears the S range)");
        p.wide = true;
        const auto wide = runDe(p, mix(-12));
        std::printf("       wide: voice %.2f dB, S %.2f dB\n", at(wide, 300), at(wide, 9000));
        CHECK(at(wide, 300) < -19 && at(wide, 9000) < -19, "wide mode turns the whole voice down during an S");
        p.wide = false;
        p.listen = true;
        const auto heard = runDe(p, mix(-12));
        std::printf("       listen: voice %.1f dB, S %.2f dB\n", at(heard, 300), at(heard, 9000));
        CHECK(at(heard, 300) < -50 && std::abs(at(heard, 9000) + 12) < 1.0, "listen mode plays only what the detector hears");
        CHECK(DeEsser::cutFor(-20, p) == 8.0 && std::abs(DeEsser::cutFor(-25, p) - 4.0) < 1e-9 && DeEsser::cutFor(-31, p) == 0.0, "cut follows 5:1 above the threshold, capped at max cut");
    }

    std::puts("built-in presets");
    {
        int presets = 0;
        bool inRange = true, finite = true;
        for (auto& e : jm::fx::effects()) {
            for (auto& pr : e.presets) {
                ++presets;
                for (auto& [k, val] : pr.values) {
                    const auto& ps = e.params[size_t(e.index(k))];
                    inRange = inRange && val >= ps.min && val <= ps.max;
                }
                auto proc = jm::fx::create(e.id);
                const juce::var desc = jm::fx::describe();
                juce::var params;
                for (auto& d : *desc.getArray())
                    if (d["id"] == juce::String(e.id))
                        for (auto& pv : *d["presets"].getArray())
                            if (pv["name"] == juce::String(pr.name)) params = pv["params"];
                proc->setParams(params);
                proc->setRateAndBufferSizeDetails(fs, 240);
                proc->prepareToPlay(fs, 240);
                juce::AudioBuffer<float> buf(2, 240);
                juce::MidiBuffer midi;
                std::mt19937 rng(11);
                std::uniform_real_distribution<float> u(-0.5f, 0.5f);
                for (int blk = 0; blk < 400; ++blk) {
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < 240; ++i) buf.setSample(c, i, u(rng));
                    proc->processBlock(buf, midi);
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < 240; ++i) finite = finite && std::isfinite(buf.getSample(c, i)) && std::abs(buf.getSample(c, i)) < 16;
                }
                juce::MemoryBlock mb;
                proc->getStateInformation(mb);
                auto again = jm::fx::create(e.id);
                again->setStateInformation(mb.getData(), int(mb.getSize()));
                finite = finite && juce::JSON::toString(again->getParams()) == juce::JSON::toString(proc->getParams());
            }
        }
        std::printf("       %d presets across %d effects\n", presets, int(jm::fx::effects().size()));
        CHECK(inRange, "every preset value is inside its control's range");
        CHECK(finite, "every preset processes noise cleanly and round-trips its settings");
        const juce::var junk = jm::fx::sanitize(*jm::fx::find("builtin:comp"), juce::JSON::parse(R"({"ratio": 1e9, "thresh": "abc", "evil": 5})"));
        CHECK(double(junk["ratio"]) == 20.0 && double(junk["thresh"]) == -24.0 && !junk.hasProperty("evil"), "bad settings are clamped, defaulted or dropped");
    }

#if JM_HAVE_RNNOISE
    std::puts("noise removal (RNNoise)");
    {
        auto make = [](double amount, double vad) {
            auto p = jm::fx::create("builtin:denoise");
            auto* o = new juce::DynamicObject();
            o->setProperty("amount", amount);
            o->setProperty("vad", vad);
            p->setParams(juce::var(o));
            p->setRateAndBufferSizeDetails(fs, 240);
            p->prepareToPlay(fs, 240);
            return p;
        };
        // 4 s of input: a voice-like buzz (110 Hz harmonics, syllable envelope) for 2 s, then plain noise.
        const int total = 48000 * 4;
        std::vector<float> src(static_cast<size_t>(total));
        std::mt19937 rng(5);
        std::normal_distribution<float> nd(0.0f, 1.0f);
        for (int i = 0; i < total; ++i) {
            const double t = i / fs;
            double voice = 0;
            if (t < 2.0) {
                const double env = 0.5 + 0.5 * std::sin(2 * kPi * 4 * t);
                for (int hN = 1; hN <= 20; ++hN) voice += std::sin(2 * kPi * 110 * hN * t) / hN;
                voice *= 0.12 * env;
            }
            src[size_t(i)] = float(voice + 0.02 * nd(rng)); // noise about -34 dBFS
        }
        auto runAll2 = [&](jm::fx::BuiltinProcessor& p, std::vector<float>& out, double& msPerSecond) {
            out.assign(size_t(total), 0.0f);
            juce::AudioBuffer<float> buf(2, 240);
            juce::MidiBuffer midi;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            for (int pos = 0; pos < total; pos += 240) {
                for (int c = 0; c < 2; ++c) buf.copyFrom(c, 0, src.data() + pos, 240);
                p.processBlock(buf, midi);
                std::copy(buf.getReadPointer(0), buf.getReadPointer(0) + 240, out.data() + pos);
            }
            msPerSecond = (juce::Time::getMillisecondCounterHiRes() - t0) / 4.0;
        };
        auto rms = [](const std::vector<float>& x, int a, int b) { double e = 0; for (int i = a; i < b; ++i) e += double(x[size_t(i)]) * x[size_t(i)]; return linToDb(std::sqrt(e / (b - a))); };

        auto dry = make(0, 0);
        std::vector<float> out;
        double ms = 0;
        runAll2(*dry, out, ms);
        const int lat = dry->getLatencySamples();
        bool aligned = true;
        for (int i = lat; i < total; ++i) aligned = aligned && out[size_t(i)] == src[size_t(i - lat)];
        std::printf("       latency %d samples (%.1f ms)\n", lat, lat / 48.0);
        CHECK(aligned, "at 0 percent strength the output is the input, exactly, delayed by the reported latency");

        auto wet = make(100, 0);
        runAll2(*wet, out, ms);
        // find RNNoise's real delay against the voice part and make sure it matches what we report
        int best = 0; double bestC = -1;
        for (int lag = 0; lag < 3000; lag += 1) {
            double c = 0;
            for (int i = 24000; i < 72000; i += 2) c += double(src[size_t(i)]) * out[size_t(i + lag)];
            if (c > bestC) { bestC = c; best = lag; }
        }
        const double noiseIn = rms(src, 48000 * 3, total), noiseOut = rms(out, 48000 * 3 + lat, total);
        const double voiceIn = rms(src, 24000, 72000), voiceOut = rms(out, 24000 + lat, 72000 + lat);
        std::printf("       measured delay %d, noise %.1f -> %.1f dB, voice %.1f -> %.1f dB, CPU %.1f ms per second of audio\n",
                    best, noiseIn, noiseOut, voiceIn, voiceOut, ms);
        CHECK(std::abs(best - lat) <= 2, "the reported latency matches the measured delay");
        CHECK(noiseOut < noiseIn - 15, "steady noise drops by more than 15 dB");
        CHECK(voiceIn - voiceOut < noiseIn - noiseOut - 6, "the voice-like part is cut far less than the noise");
        CHECK(ms < 200, "uses well under a fifth of one core");

        auto gated = make(100, 60);
        runAll2(*gated, out, ms);
        const double gatedNoise = rms(out, 48000 * 3 + lat, total);
        std::printf("       with the voice gate: noise %.1f dB\n", gatedNoise);
        CHECK(gatedNoise <= noiseOut + 0.5, "the voice gate never lets more noise through");
    }
#endif
}

} // namespace dspcheck
