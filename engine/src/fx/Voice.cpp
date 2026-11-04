#include "Voice.h"

#include "Builtins.h"
#include "Dsp.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>

namespace jm::voice {

using dsp::dbToLin;
using dsp::FilterType;
using dsp::linToDb;
using PV = std::vector<std::pair<std::string, float>>;

namespace {

constexpr int kFrame = 480; // 10 ms
constexpr double kTargetSpeechDb = -18; // where the effects expect a voice (average RMS, dBFS)

double pct(std::vector<double> v, double p) {
    if (v.empty()) return -120;
    const size_t k = size_t(std::clamp(p, 0.0, 1.0) * double(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + long(k), v.end());
    return v[k];
}
double powDb(double meanSquare) { return 10.0 * std::log10(std::max(meanSquare, 1e-14)); }
double round05(double x) { return std::round(x * 2.0) / 2.0; }
std::string num(double x, int dp = 0) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", dp, x);
    return buf;
}
std::string signedDb(double x) { return (x > 0 ? "+" : x < 0 ? "\xE2\x88\x92" : "") + num(std::abs(x), std::abs(x) < 10 && std::fmod(std::abs(x), 1.0) > 0.01 ? 1 : 0) + " dB"; }
std::string hz(double f) { return f >= 1000 ? num(f / 1000.0, f >= 10000 ? 0 : 1) + " kHz" : num(f) + " Hz"; }

std::vector<float> monoOf(const Clip& c) {
    double el = 0, er = 0;
    for (int i = 0; i < c.size(); ++i) {
        el += double(c.l[size_t(i)]) * c.l[size_t(i)];
        er += double(c.r[size_t(i)]) * c.r[size_t(i)];
    }
    std::vector<float> m(c.l.size());
    // a mic on one side only: use that side, so the level isn't halved
    if (el > 100 * er) return c.l;
    if (er > 100 * el) return c.r;
    for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (c.l[i] + c.r[i]);
    return m;
}

/** 10 ms frames: RMS and peak (dB), and which frames are voice. */
struct Frames {
    std::vector<double> rms, pk;
    std::vector<bool> voice;
    double noise = -120;
    int voiced = 0;
};
Frames frames(const std::vector<float>& m) {
    Frames f;
    const int n = int(m.size()) / kFrame;
    for (int i = 0; i < n; ++i) {
        double s = 0, p = 0;
        for (int j = 0; j < kFrame; ++j) {
            const double x = m[size_t(i * kFrame + j)];
            s += x * x;
            p = std::max(p, std::abs(x));
        }
        f.rms.push_back(powDb(s / kFrame));
        f.pk.push_back(linToDb(p));
    }
    const double floor0 = pct(f.rms, 0.10);
    f.voice.assign(size_t(n), false);
    for (int i = 0; i < n; ++i) f.voice[size_t(i)] = f.rms[size_t(i)] > std::max(floor0 + 12.0, -66.0);
    // a voice frame's neighbours are breaths and word edges: keep them out of the noise estimate
    std::vector<double> quiet;
    for (int i = 0; i < n; ++i) {
        bool nearVoice = false;
        for (int k = std::max(0, i - 8); k <= std::min(n - 1, i + 8) && !nearVoice; ++k) nearVoice = f.voice[size_t(k)];
        if (!nearVoice) quiet.push_back(f.rms[size_t(i)]);
    }
    f.noise = quiet.size() >= 30 ? pct(quiet, 0.5) : floor0;
    f.voiced = int(std::count(f.voice.begin(), f.voice.end(), true));
    return f;
}

/** Third-octave long-term spectrum of the voiced parts, normalized so 500 Hz-2 kHz averages 0 dB. */
std::array<double, kBands> toneOf(const std::vector<float>& m, const Frames& fr) {
    constexpr int N = 4096, hop = 2048;
    std::vector<double> acc(N / 2, 0.0), win(N);
    for (int i = 0; i < N; ++i) win[size_t(i)] = 0.5 - 0.5 * std::cos(2 * dsp::kPi * i / (N - 1));
    std::vector<std::complex<double>> x(N);
    int used = 0;
    for (int start = 0; start + N <= int(m.size()); start += hop) {
        int v = 0, tot = 0;
        for (int k = start / kFrame; k < (start + N) / kFrame && k < int(fr.voice.size()); ++k, ++tot) v += fr.voice[size_t(k)] ? 1 : 0;
        if (tot == 0 || v * 10 < tot * 7) continue; // mostly voice only
        for (int i = 0; i < N; ++i) x[size_t(i)] = m[size_t(start + i)] * win[size_t(i)];
        dsp::Spectrum::fft(x);
        for (int i = 1; i < N / 2; ++i) acc[size_t(i)] += std::norm(x[size_t(i)]);
        ++used;
    }
    std::array<double, kBands> out{};
    const double binHz = kFs / N;
    for (int b = 0; b < kBands; ++b) {
        const double fc = bandHz(b), lo = fc * std::pow(2.0, -1.0 / 6), hi = fc * std::pow(2.0, 1.0 / 6);
        double p = 0;
        const int i0 = std::max(1, int(std::floor(lo / binHz))), i1 = std::min(N / 2 - 1, int(std::ceil(hi / binHz)));
        for (int i = i0; i <= i1; ++i) {
            const double bl = (i - 0.5) * binHz, bh = (i + 0.5) * binHz;
            const double overlap = std::max(0.0, std::min(bh, hi) - std::max(bl, lo)) / binHz; // share of this bin inside the band
            p += acc[size_t(i)] * overlap;
        }
        out[size_t(b)] = powDb(p / std::max(1, used));
    }
    double mid = 0;
    int k = 0;
    for (int b = 0; b < kBands; ++b)
        if (bandHz(b) >= 490 && bandHz(b) <= 2100) { mid += out[size_t(b)]; ++k; }
    for (auto& v : out) v -= mid / std::max(1, k);
    return out;
}

/**
 * Average speech, third octaves 20 Hz-20 kHz (dB). From 100 Hz up the curve follows the shape of the
 * universal long-term average speech spectrum of Byrne et al. (1994), men and women combined (approximate
 * values: strongest around 250-500 Hz, falling about 10 dB from 1 kHz to 8 kHz). Below 100 Hz, where
 * speech has almost nothing, it just keeps falling. Normalized like toneOf(). The assistant only moves a
 * voice 60 % of the way toward a target built on this, with every EQ move capped, so a dB here or there
 * doesn't change its advice.
 */
std::array<double, kBands> averageVoice() {
    static const double raw[kBands] = {30, 32, 34, 36, 38, 40, 46, 54.4, 57.7, 56.8, 60.2, 60.3, 59.0, 62.1, 62.1, 60.5,
                                       56.8, 53.7, 53.0, 52.0, 48.7, 48.1, 46.8, 45.6, 44.5, 44.3, 43.7, 43.4, 41.3, 40.7, 38};
    std::array<double, kBands> out{};
    double mid = 0;
    int k = 0;
    for (int b = 0; b < kBands; ++b)
        if (bandHz(b) >= 490 && bandHz(b) <= 2100) { mid += raw[b]; ++k; }
    for (int b = 0; b < kBands; ++b) out[size_t(b)] = raw[b] - mid / k;
    return out;
}

// ---- vibes ------------------------------------------------------------------------------------
struct VibeSpec {
    const char* name;
    double warm, presence, air;     // tone moves on top of the average voice (dB)
    double ratio, grDb, attack, release, lufs;
    double deessDb, gateRange;
    bool gate;
};
VibeSpec spec(Vibe v) {
    switch (v) {
        case Vibe::Stream: return {"Streaming and chat", 0, 3, 1.5, 4, 6, 3, 80, -16, 6, -30, true};
        case Vibe::Warm: return {"Warm radio", 3, 0.5, -1, 4, 7, 10, 150, -16, 7, -15, true};
        case Vibe::Bright: return {"Bright and clear", -1, 2.5, 4, 3, 5, 5, 100, -16, 8, -20, true};
        case Vibe::Music: return {"Music vocal", 0.5, 1.5, 2.5, 2.5, 4, 15, 200, -18, 5, -12, false};
        case Vibe::Podcast:
        default: return {"Podcast", 1, 2, 1.5, 3, 5, 5, 120, -16, 6, -18, true};
    }
}
double bump(double f, double centre, double octaves) { // 1 at centre, smooth fall-off over `octaves`
    const double d = std::log2(f / centre) / octaves;
    return std::exp(-d * d * 2.0);
}
double shelf(double f, double corner) { return 1.0 / (1.0 + std::pow(corner / f, 3.0)); }

std::array<double, kBands> targetFor(Vibe vibe, Mic mic) {
    VibeSpec s = spec(vibe);
    auto t = averageVoice();
    if (mic == Mic::Headset) s.warm += 1.0; // small capsules sound thin
    for (int b = 0; b < kBands; ++b) {
        const double f = bandHz(b);
        t[size_t(b)] += s.warm * bump(f, 200, 0.8) + s.presence * bump(f, 3500, 0.9) + s.air * shelf(f, 9000);
    }
    return t;
}

double avgDev(const std::array<double, kBands>& d, double lo, double hi) {
    double s = 0;
    int k = 0;
    for (int b = 0; b < kBands; ++b)
        if (bandHz(b) >= lo * 0.99 && bandHz(b) <= hi * 1.01) { s += d[size_t(b)]; ++k; }
    return k ? s / k : 0;
}

void band(PV& p, int i, FilterType t, double f, double g, double q, int slope = 1) {
    const std::string k = "b" + std::to_string(i);
    p.insert(p.end(), {{k + "on", 1.f}, {k + "type", float(int(t))}, {k + "freq", float(std::round(f))}, {k + "gain", float(std::round(g * 10) / 10)},
                       {k + "q", float(q)}, {k + "slope", float(slope)}});
}

float get(const Fx& f, const std::string& k, float def = 0) {
    for (auto& [kk, v] : f.params)
        if (kk == k) return v;
    return def;
}
void put(Fx& f, const std::string& k, float v) {
    for (auto& [kk, vv] : f.params)
        if (kk == k) { vv = v; return; }
    f.params.emplace_back(k, v);
}

/** Median gain reduction (dB) the compressor applies while the voice is on. */
double medianGr(const Clip& c, const Frames& fr, const dsp::CompParams& p) {
    dsp::Compressor comp;
    comp.set(p);
    comp.prepare(kFs);
    std::vector<float> l(kFrame), r(kFrame);
    std::vector<double> gr;
    for (int i = 0; i + kFrame <= c.size(); i += kFrame) {
        std::copy_n(c.l.begin() + i, kFrame, l.begin());
        std::copy_n(c.r.begin() + i, kFrame, r.begin());
        comp.process(l.data(), r.data(), kFrame);
        const size_t k = size_t(i / kFrame);
        if (k < fr.voice.size() && fr.voice[k]) gr.push_back(comp.reductionDb());
    }
    return gr.empty() ? 0 : pct(gr, 0.5);
}

double peakOf(const Clip& c) {
    float p = 0;
    for (int i = 0; i < c.size(); ++i) p = std::max({p, std::abs(c.l[size_t(i)]), std::abs(c.r[size_t(i)])});
    return linToDb(p);
}

Clip scaled(const Clip& c, double db) {
    Clip o = c;
    const float g = float(dbToLin(db));
    for (auto& x : o.l) x *= g;
    for (auto& x : o.r) x *= g;
    return o;
}

} // namespace

double bandHz(int i) { return 1000.0 * std::pow(2.0, (i - 17) / 3.0); }

Vibe vibeFrom(const juce::String& s) {
    if (s == "stream") return Vibe::Stream;
    if (s == "warm") return Vibe::Warm;
    if (s == "bright") return Vibe::Bright;
    if (s == "music") return Vibe::Music;
    return Vibe::Podcast;
}
Mic micFrom(const juce::String& s) {
    if (s == "dynamic") return Mic::Dynamic;
    if (s == "condenser") return Mic::Condenser;
    if (s == "headset") return Mic::Headset;
    return Mic::Unknown;
}

// =============================================================================================
// Loudness (ITU-R BS.1770-4): K-weighting, 400 ms blocks with 75 % overlap, -70 LUFS absolute gate,
// -10 LU relative gate. Coefficients are the standard's own, for 48 kHz.
// =============================================================================================
double lufs(const float* l, const float* r, int n) {
    struct Biquad {
        double b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
        double tick(double x) {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    const Biquad shelfK{1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585};
    const Biquad hpK{1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621};
    Biquad s[2] = {shelfK, shelfK}, h[2] = {hpK, hpK};
    constexpr int block = 19200, step = 4800;
    std::vector<double> sq;
    sq.reserve(size_t(n / step + 1));
    std::vector<double> e(size_t(n / step + 1), 0.0); // energy per 100 ms step, both channels summed
    for (int i = 0; i < n; ++i) {
        const double yl = h[0].tick(s[0].tick(l[i])), yr = h[1].tick(s[1].tick(r[i]));
        e[size_t(i / step)] += yl * yl + yr * yr;
    }
    std::vector<double> z; // mean square of each 400 ms block
    for (int k = 0; (k + 4) * step <= n; ++k) z.push_back((e[size_t(k)] + e[size_t(k + 1)] + e[size_t(k + 2)] + e[size_t(k + 3)]) / block);
    auto loud = [](double ms) { return -0.691 + 10.0 * std::log10(std::max(ms, 1e-20)); };
    double sum = 0;
    int cnt = 0;
    for (double v : z)
        if (loud(v) > -70) { sum += v; ++cnt; }
    if (!cnt) return -70;
    const double rel = loud(sum / cnt) - 10;
    sum = 0;
    cnt = 0;
    for (double v : z)
        if (loud(v) > -70 && loud(v) > rel) { sum += v; ++cnt; }
    return cnt ? loud(sum / cnt) : -70;
}

// =============================================================================================
// Pitch: YIN (de Cheveigne and Kawahara 2002) on a copy filtered and decimated to 8 kHz
// =============================================================================================
double pitchHz(const std::vector<float>& mono, double* low10) {
    constexpr int dec = 6, W = 200, tauMin = 16, tauMax = 134; // 8 kHz: 25 ms window, 60-500 Hz
    dsp::SvfState st[2];
    const dsp::SvfCoeffs c0 = dsp::svfDesign(FilterType::HighCut, 3200, dsp::butterQ(2, 0), 0, kFs);
    const dsp::SvfCoeffs c1 = dsp::svfDesign(FilterType::HighCut, 3200, dsp::butterQ(2, 1), 0, kFs);
    std::vector<double> x;
    x.reserve(mono.size() / dec + 1);
    for (size_t i = 0; i < mono.size(); ++i) {
        const double y = st[1].tick(c1, st[0].tick(c0, mono[i]));
        if (i % dec == 0) x.push_back(y);
    }
    std::vector<double> found, d(size_t(tauMax + 2));
    for (int start = 0; start + W + tauMax + 1 < int(x.size()); start += 80) {
        double energy = 0;
        for (int j = 0; j < W; ++j) energy += x[size_t(start + j)] * x[size_t(start + j)];
        if (energy / W < 1e-7) continue; // silence (below about -70 dBFS)
        for (int tau = 1; tau <= tauMax + 1; ++tau) {
            double s = 0;
            for (int j = 0; j < W; ++j) {
                const double v = x[size_t(start + j)] - x[size_t(start + j + tau)];
                s += v * v;
            }
            d[size_t(tau)] = s;
        }
        // cumulative mean normalized difference
        double run = 0;
        std::vector<double> cm(size_t(tauMax + 2), 1.0);
        for (int tau = 1; tau <= tauMax + 1; ++tau) {
            run += d[size_t(tau)];
            cm[size_t(tau)] = run > 0 ? d[size_t(tau)] * tau / run : 1.0;
        }
        int best = -1;
        for (int tau = tauMin; tau <= tauMax; ++tau)
            if (cm[size_t(tau)] < 0.15) {
                while (tau + 1 <= tauMax && cm[size_t(tau + 1)] < cm[size_t(tau)]) ++tau;
                best = tau;
                break;
            }
        if (best < 0) continue;
        const double a = cm[size_t(best - 1)], b = cm[size_t(best)], c = cm[size_t(best + 1)];
        const double den = a - 2 * b + c;
        const double t = best + (std::abs(den) > 1e-12 ? 0.5 * (a - c) / den : 0.0);
        found.push_back(kFs / dec / t);
    }
    if (found.size() < 20) {
        if (low10) *low10 = 0;
        return 0;
    }
    if (low10) *low10 = pct(found, 0.10);
    return pct(found, 0.5);
}

// =============================================================================================
Measure measure(const Clip& c) {
    Measure m;
    m.seconds = c.size() / kFs;
    const auto mono = monoOf(c);
    const Frames fr = frames(mono);
    float pk = 0;
    int clipped = 0;
    for (int i = 0; i < c.size(); ++i) {
        const float a = std::max(std::abs(c.l[size_t(i)]), std::abs(c.r[size_t(i)]));
        pk = std::max(pk, a);
        if (a >= 0.9886f) ++clipped; // -0.1 dBFS
    }
    m.peakDb = linToDb(pk);
    m.clipPct = c.size() ? 100.0 * clipped / c.size() : 0;
    m.noiseDb = fr.noise;
    m.speechShare = fr.rms.empty() ? 0 : double(fr.voiced) / double(fr.rms.size());
    std::vector<double> qpk, npk;
    double sp = 0;
    for (size_t i = 0; i < fr.rms.size(); ++i) {
        if (fr.voice[i]) {
            sp += std::pow(10.0, fr.rms[i] / 10.0);
            qpk.push_back(fr.pk[i]);
        } else if (fr.rms[i] < fr.noise + 6) npk.push_back(fr.pk[i]);
    }
    m.speechDb = fr.voiced ? powDb(sp / fr.voiced) : -120;
    m.quietPeakDb = pct(qpk, 0.10);
    m.noisePeakDb = npk.size() >= 30 ? pct(npk, 0.90) : m.noiseDb + 10;
    std::vector<double> win;
    for (size_t i = 0; i + 40 <= fr.rms.size(); i += 10) {
        int v = 0;
        double s = 0;
        for (size_t k = i; k < i + 40; ++k) {
            v += fr.voice[k] ? 1 : 0;
            s += std::pow(10.0, fr.rms[k] / 10.0);
        }
        if (v >= 20) win.push_back(powDb(s / 40));
    }
    m.spreadDb = win.size() > 4 ? pct(win, 0.95) - pct(win, 0.10) : 0;
    m.speechLufs = lufs(c.l.data(), c.r.data(), c.size());
    m.f0Hz = pitchHz(mono, &m.f0LowHz);
    m.tone = toneOf(mono, fr);

    if (m.seconds < 8) m.problem = "That was too short. Record at least 8 seconds, 30 is best.";
    else if (m.peakDb < -60) m.problem = "Nothing was heard. Check that this channel's input is the mic you're using, then record again.";
    else if (fr.voiced * kFrame < 3 * kFs || m.speechShare < 0.15) m.problem = "Not enough talking was heard. Keep talking for most of the recording, then try again.";
    m.ok = m.problem.empty();
    return m;
}

Clip render(const Clip& in, double trimDb, const std::vector<Fx>& chain, const std::atomic<bool>* cancel) {
    Clip out = scaled(in, trimDb);
    std::vector<std::unique_ptr<fx::BuiltinProcessor>> procs;
    for (auto& f : chain)
        if (auto p = fx::create(juce::String(f.id))) {
            p->setParams(paramsVar(f));
            p->setRateAndBufferSizeDetails(kFs, 240);
            p->prepareToPlay(kFs, 240);
            procs.push_back(std::move(p));
        }
    if (procs.empty()) return out;
    juce::AudioBuffer<float> buf(2, 240);
    juce::MidiBuffer midi;
    for (int i = 0; i < out.size(); i += 240) {
        if (cancel && cancel->load(std::memory_order_relaxed)) break;
        const int n = std::min(240, out.size() - i);
        buf.setSize(2, n, false, false, true);
        buf.copyFrom(0, 0, out.l.data() + i, n);
        buf.copyFrom(1, 0, out.r.data() + i, n);
        for (auto& p : procs) p->processBlock(buf, midi);
        std::copy_n(buf.getReadPointer(0), n, out.l.begin() + i);
        std::copy_n(buf.getReadPointer(1), n, out.r.begin() + i);
    }
    return out;
}

juce::var paramsVar(const Fx& f) {
    auto* o = new juce::DynamicObject();
    for (auto& [k, v] : f.params) o->setProperty(juce::Identifier(k), v);
    const fx::EffectSpec* s = fx::find(juce::String(f.id));
    return s ? fx::sanitize(*s, juce::var(o)) : juce::var(o);
}

// =============================================================================================
Suggestion suggest(const Clip& c, const Measure& m, Vibe vibe, Mic mic, const std::atomic<bool>* cancel) {
    Suggestion s;
    auto stop = [cancel] { return cancel && cancel->load(std::memory_order_relaxed); };
    s.m = m;
    const VibeSpec v = spec(vibe);
    s.targetLufs = v.lufs;
    s.target = targetFor(vibe, mic);
    if (!m.ok) return s;

    // ---- 1. gain staging ------------------------------------------------------------------------
    double trim = kTargetSpeechDb - m.speechDb;
    trim = std::min(trim, -1.0 - m.peakDb); // effects run in floating point, but keep the input meter out of the red
    s.trimDb = std::clamp(round05(trim), -24.0, 24.0);
    const double snr = m.speechDb - m.noiseDb;
    if (m.clipPct > 0.02 || m.peakDb > -0.3)
        s.advice.push_back({"clipping", "Your loudest moment hit the top before it reached Jimmy Mixer, and software can't undo that. Turn the mic gain on your Duo down a little, then record again."});
    if (kTargetSpeechDb - m.speechDb > 18)
        s.advice.push_back({"quiet", "Your mic is coming in very quiet, so Jimmy Mixer has to boost it a lot, and that raises the hiss too. Turn the mic gain on your Duo up until your normal talking reaches about halfway up its level meter, then record again."});
    else if (m.speechDb > -8)
        s.advice.push_back({"hot", "Your mic is coming in very hot. Turn the mic gain on your Duo down a little so you have room for laughs and shouts."});
    if (snr < 25)
        s.advice.push_back({"noisy", "The room is loud compared with your voice. Moving closer to the mic (about a fist away) helps more than any effect can."});
    if (m.seconds < 15) s.advice.push_back({"short", "Longer recordings give better results. About 30 seconds is ideal."});

    const double na = m.noiseDb + s.trimDb, npa = m.noisePeakDb + s.trimDb, qpa = m.quietPeakDb + s.trimDb;
    std::vector<Fx> pre;

    // ---- 2. gate and noise removal (decided from the trimmed levels) ----------------------------
    const double gap = qpa - npa;
    const bool haveDn = fx::find("builtin:denoise") != nullptr;
    int dn = 0; // 0 none, 1 light, 2 normal, 3 strong
    if (haveDn) {
        if (vibe == Vibe::Music) dn = na > -55 ? (snr < 25 ? 2 : 1) : 0;
        else dn = (na <= -66 && snr >= 45) ? 0 : na <= -56 ? 1 : snr >= 25 ? 2 : 3;
        if (mic == Mic::Condenser && dn < 3 && na > -72) ++dn;
    }
    if (v.gate && gap >= 10 && (na > -70 || vibe == Vibe::Stream)) {
        Fx g{"builtin:gate", "Gate", "", {}};
        const double th = std::min(npa + std::max(4.0, 0.35 * gap), qpa - 6.0);
        const double range = dn ? std::max(v.gateRange, -20.0) : v.gateRange;
        g.params = {{"thresh", float(round05(th))}, {"hyst", float(round05(std::min(6.0, gap / 3)))}, {"attack", 1}, {"hold", 150}, {"release", 150},
                    {"range", float(range)}, {"schpf", 100}};
        g.why = "Turns the room down by " + num(-range) + " dB between your words. It opens at " + signedDb(round05(th)) +
                ", just above your room noise and below your quietest words.";
        pre.push_back(g);
    }
    if (dn) {
        static const char* names[] = {"", "Light", "Normal", "Strong"};
        Fx d{"builtin:denoise", "Noise removal", "", {}};
        d.params = {{"amount", dn == 1 ? 70.f : 100.f}, {"vad", dn == 3 ? 50.f : 0.f}, {"output", 0}};
        d.why = std::string(names[dn]) + " cleanup. Your room noise sits about " + num(snr) + " dB under your voice" +
                (dn == 1 ? ", so a light touch is enough." : dn == 2 ? ", which is normal for a home room." : ", which is a lot, so it also turns down sound between words.");
        pre.push_back(d);
    }

    // ---- 3. EQ: move the voice part of the way toward the vibe's target -------------------------
    {
        constexpr double k = 0.6; // keep 40 % of the voice's own character
        std::array<double, kBands> dev{};
        for (int b = 0; b < kBands; ++b) dev[size_t(b)] = m.tone[size_t(b)] - s.target[size_t(b)];
        Fx eq{"builtin:eq", "EQ", "", {}};
        std::vector<std::string> moves;
        const double f0low = m.f0LowHz > 0 ? m.f0LowHz : 0;
        double lc = vibe == Vibe::Music ? (f0low ? std::clamp(0.6 * f0low, 50.0, 110.0) : 70.0) : (f0low ? std::clamp(0.7 * f0low, 60.0, 130.0) : 80.0);
        lc = std::round(lc / 5) * 5;
        band(eq.params, 1, FilterType::LowCut, lc, 0, 0.707, 1);
        moves.push_back("cuts rumble below " + hz(lc) + (f0low ? " (your voice goes down to about " + hz(std::round(f0low / 5) * 5) + ")" : ""));
        const double warm = std::clamp(-k * avgDev(dev, std::max(125.0, lc * 1.4), 250), -4.0, 4.0);
        if (std::abs(warm) >= 1) {
            band(eq.params, 2, FilterType::LowShelf, 180, warm, 0.707);
            moves.push_back((warm > 0 ? "adds " : "trims ") + num(std::abs(warm), 1) + " dB of warmth");
        }
        auto peakIn = [&](double lo, double hi) {
            int best = -1;
            for (int b = 0; b < kBands; ++b)
                if (bandHz(b) >= lo * 0.99 && bandHz(b) <= hi * 1.01 && (best < 0 || dev[size_t(b)] > dev[size_t(best)])) best = b;
            return best;
        };
        if (int b = peakIn(250, 630); b >= 0 && dev[size_t(b)] > 1.5) {
            const double g = -std::clamp(k * dev[size_t(b)], 1.0, 6.0);
            band(eq.params, 3, FilterType::Bell, bandHz(b), g, 1.2);
            moves.push_back("clears muddiness at " + hz(bandHz(b)));
        }
        if (int b = peakIn(800, 1250); b >= 0 && dev[size_t(b)] > 2.5) {
            const double g = -std::clamp(k * dev[size_t(b)], 1.0, 4.0);
            band(eq.params, 4, FilterType::Bell, bandHz(b), g, 1.4);
            moves.push_back("takes out boxiness at " + hz(bandHz(b)));
        }
        const double pres = std::clamp(-k * avgDev(dev, 2500, 5000) + (mic == Mic::Dynamic ? 1.0 : 0.0), -4.0, 5.0);
        if (std::abs(pres) >= 1) {
            band(eq.params, 5, FilterType::Bell, 3500, pres, 0.9);
            moves.push_back(pres > 0 ? "brings your words forward (presence)" : "softens a forward, pushy edge");
        }
        int harsh = -1;
        double harshBy = 2.5;
        for (int b = 1; b + 1 < kBands; ++b) {
            if (bandHz(b) < 1990 || bandHz(b) > 8100) continue;
            const double over = dev[size_t(b)] - 0.5 * (dev[size_t(b - 1)] + dev[size_t(b + 1)]);
            if (over > harshBy) { harsh = b; harshBy = over; }
        }
        if (harsh >= 0) {
            band(eq.params, 6, FilterType::Bell, bandHz(harsh), -std::clamp(harshBy * 0.8, 1.5, 5.0), 3.0);
            moves.push_back("tames a harsh ring at " + hz(bandHz(harsh)));
        }
        double air = std::clamp(-k * avgDev(dev, 10000, 16000) + (mic == Mic::Dynamic ? 1.0 : mic == Mic::Condenser ? -1.0 : 0.0), -3.0, 5.0);
        if (na > -55) air = std::min(air, 2.0); // a noisy room: don't boost the hiss
        if (std::abs(air) >= 1) {
            band(eq.params, 7, FilterType::HighShelf, 10000, air, 0.707);
            moves.push_back(air > 0 ? "adds air on top" : "takes a little fizz off the top");
        }
        eq.why = "Shapes your voice toward " + std::string(v.name) + ": ";
        for (size_t i = 0; i < moves.size(); ++i) eq.why += (i ? (i + 1 == moves.size() ? " and " : ", ") : "") + moves[i];
        eq.why += ".";
        pre.push_back(eq);
    }

    // ---- 4. de-esser, measured on what comes out of the EQ ---------------------------------------
    {
        const Clip staged = render(c, s.trimDb, pre, cancel);
        if (stop()) return s;
        const auto mono = monoOf(staged);
        const Frames fr = frames(mono);
        const double freq = m.f0Hz > 165 ? 7000 : 5800;
        dsp::SvfState hs;
        const dsp::SvfCoeffs hc = dsp::svfDesign(FilterType::LowCut, freq, 0.7071, 0, kFs);
        std::vector<double> sPk, otherPk;
        for (size_t f = 0; f < fr.rms.size(); ++f) {
            double hsq = 0, hp = 0;
            for (int j = 0; j < kFrame; ++j) {
                const double y = hs.tick(hc, mono[f * kFrame + size_t(j)]);
                hsq += y * y;
                hp = std::max(hp, std::abs(y));
            }
            if (!fr.voice[f]) continue;
            const double hr = powDb(hsq / kFrame);
            if (hr >= fr.rms[f] - 4 && hr > fr.noise + 10) sPk.push_back(linToDb(hp));
            else otherPk.push_back(linToDb(hp));
        }
        if (sPk.size() >= 5) {
            const double sib = pct(sPk, 0.90), normal = pct(otherPk, 0.75);
            double cut = v.deessDb + (mic == Mic::Condenser ? 2 : 0);
            if (sib - normal < 3) cut = std::min(cut, 3.0);
            const double th = std::clamp(round05(std::max(sib - 1.25 * cut, normal + 2)), -60.0, 0.0);
            Fx d{"builtin:deess", "De-esser", "", {}};
            d.params = {{"freq", float(freq)}, {"thresh", float(th)}, {"range", float(std::clamp(cut + 4, 3.0, 16.0))}, {"mode", 0}, {"listen", 0}};
            d.why = "Your S sounds land around " + hz(freq) + ". It pulls them down about " + num(cut) + " dB only while you say them, so the rest of your voice keeps its sparkle.";
            pre.push_back(d);
        }
    }

    // ---- 5. compressor: search the threshold that gives the vibe's amount of leveling -----------
    if (stop()) return s;
    const Clip preOut = render(c, s.trimDb, pre, cancel);
    const Frames preFr = frames(monoOf(preOut));
    dsp::CompParams cp;
    cp.ratio = std::min(8.0, v.ratio + (m.spreadDb > 15 ? 1.0 : 0.0));
    cp.kneeDb = 6;
    cp.attackMs = v.attack;
    cp.releaseMs = v.release;
    cp.autoMakeup = false;
    cp.makeupDb = 0;
    cp.scHz = 80;
    double lo = -50, hi = -5;
    for (int it = 0; it < 14; ++it) {
        if (stop()) return s;
        cp.threshDb = 0.5 * (lo + hi);
        if (medianGr(preOut, preFr, cp) > v.grDb) lo = cp.threshDb; // too much: raise the threshold
        else hi = cp.threshDb;
    }
    cp.threshDb = round05(0.5 * (lo + hi));
    Fx comp{"builtin:comp", "Compressor", "", {}};
    comp.params = {{"thresh", float(cp.threshDb)}, {"ratio", float(cp.ratio)}, {"knee", 6}, {"attack", float(cp.attackMs)}, {"release", float(cp.releaseMs)},
                   {"auto", 0}, {"makeup", 0}, {"mix", 100}, {"schpf", 80}};
    comp.why = "Evens out loud and quiet moments: about " + num(v.grDb) + " dB of leveling while you talk, at " + num(cp.ratio, cp.ratio == std::floor(cp.ratio) ? 0 : 1) + ":1" +
               (m.spreadDb > 15 ? ", a bit firmer because your level moves a lot" : "") + ".";
    Fx lim{"builtin:limiter", "Limiter", "", {}};
    lim.params = {{"ceiling", -1}, {"release", vibe == Vibe::Music ? 150.f : 80.f}, {"drive", 0}};

    // ---- 6. output level: set the compressor's make-up until the chain hits the loudness target --
    std::vector<Fx> tail{comp, lim};
    Clip out;
    double makeup = 0;
    for (int it = 0; it < 4; ++it) {
        put(tail[0], "makeup", float(std::round(std::clamp(makeup, -12.0, 24.0) * 10) / 10));
        if (stop()) return s;
        out = render(preOut, 0, tail, cancel);
        s.outLufs = lufs(out.l.data(), out.r.data(), out.size());
        const double err = v.lufs - s.outLufs;
        if (std::abs(err) < 0.3) break;
        makeup += err;
    }
    makeup = get(tail[0], "makeup");
    tail[0].why += " Its output is set " + signedDb(makeup) + " so you come out at about " + num(v.lufs) + " LUFS, a common level for " + std::string(vibe == Vibe::Music ? "vocals before mixing." : "voice online.");
    tail[1].why = "A safety net: nothing goes over " + signedDb(-1) + ", which leaves room for stream and video encoders.";
    s.chain = pre;
    s.chain.insert(s.chain.end(), tail.begin(), tail.end());
    s.outPeakDb = peakOf(out);
    s.processed = std::move(out);
    s.after = toneOf(monoOf(s.processed), frames(monoOf(s.processed)));

    // ---- 7. "before", loudness-matched so the comparison is about sound, not volume -----------------
    Clip before = scaled(c, s.trimDb);
    const double bl = lufs(before.l.data(), before.r.data(), before.size());
    double g = s.outLufs - bl;
    g = std::min(g, -1.0 - peakOf(before)); // never clip the preview
    s.before = scaled(before, g);
    return s;
}

// =============================================================================================
juce::var toVar(const Suggestion& s) {
    auto* o = new juce::DynamicObject();
    const Measure& m = s.m;
    auto* mm = new juce::DynamicObject();
    mm->setProperty("ok", m.ok);
    mm->setProperty("problem", juce::String(m.problem));
    mm->setProperty("seconds", m.seconds);
    mm->setProperty("peakDb", m.peakDb);
    mm->setProperty("clipPct", m.clipPct);
    mm->setProperty("noiseDb", m.noiseDb);
    mm->setProperty("speechDb", m.speechDb);
    mm->setProperty("speechLufs", m.speechLufs);
    mm->setProperty("spreadDb", m.spreadDb);
    mm->setProperty("f0Hz", m.f0Hz);
    mm->setProperty("f0LowHz", m.f0LowHz);
    o->setProperty("measure", juce::var(mm));
    o->setProperty("trimDb", s.trimDb);
    o->setProperty("outLufs", s.outLufs);
    o->setProperty("outPeakDb", s.outPeakDb);
    o->setProperty("targetLufs", s.targetLufs);
    juce::Array<juce::var> adv, chain, bands, tone, target, after;
    for (auto& a : s.advice) {
        auto* ao = new juce::DynamicObject();
        ao->setProperty("code", juce::String(a.code));
        ao->setProperty("text", juce::String(juce::CharPointer_UTF8(a.text.c_str())));
        adv.add(juce::var(ao));
    }
    for (auto& f : s.chain) {
        auto* fo = new juce::DynamicObject();
        fo->setProperty("pluginId", juce::String(f.id));
        fo->setProperty("name", juce::String(f.name));
        fo->setProperty("why", juce::String(juce::CharPointer_UTF8(f.why.c_str())));
        fo->setProperty("params", paramsVar(f));
        chain.add(juce::var(fo));
    }
    for (int b = 0; b < kBands; ++b) {
        bands.add(bandHz(b));
        tone.add(std::round(m.tone[size_t(b)] * 10) / 10);
        target.add(std::round(s.target[size_t(b)] * 10) / 10);
        after.add(std::round(s.after[size_t(b)] * 10) / 10);
    }
    o->setProperty("advice", adv);
    o->setProperty("chain", chain);
    o->setProperty("bands", bands);
    o->setProperty("tone", tone);
    o->setProperty("target", target);
    o->setProperty("after", after);
    return juce::var(o);
}

} // namespace jm::voice
