// Checks the voice assistant (engine/src/fx/Voice.cpp) on signals whose answers are known:
//  - loudness against ITU-R BS.1770's own calibration (a 0 dBFS 997 Hz sine in both channels = 0 LUFS)
//  - pitch on a band-limited sawtooth
//  - a synthetic voice: syllables with a 120 Hz pitch and falling harmonics, pauses with room hiss at
//    -60 dBFS, and sharp S bursts. Its measurements, gain staging and suggested chain are checked, and the
//    chain is run to confirm it really lands on the vibe's loudness target without going over -1 dBFS.
#pragma once

#include <random>

#include "fx/Voice.h"

namespace voicecheck {
using namespace jm::voice;

inline Clip sineClip(double f, double db, double seconds, double silentShare = 0) {
    Clip c;
    const int n = int(seconds * kFs);
    c.l.resize(size_t(n));
    const double a = std::pow(10.0, db / 20.0);
    for (int i = 0; i < n; ++i) c.l[size_t(i)] = i < n * silentShare ? 0.0f : float(a * std::sin(2 * 3.14159265358979 * f * i / kFs));
    c.r = c.l;
    return c;
}

/** Something that measures like a person talking. `gainDb` moves the whole thing. */
inline Clip fakeVoice(double seconds, double gainDb, double noiseDb = -60, double f0 = 120) {
    std::mt19937 rng(7);
    std::normal_distribution<double> gauss(0, 1);
    std::uniform_real_distribution<double> u(0, 1);
    Clip c;
    const int n = int(seconds * kFs);
    c.l.assign(size_t(n), 0.0f);
    const double noiseAmp = std::pow(10.0, noiseDb / 20.0);
    double phase = 0, hp = 0, prev = 0;
    int syl = 0;
    for (int start = int(1.5 * kFs); start < n - int(0.5 * kFs); ++syl) {
        const bool s = syl % 5 == 3;
        const int len = int((s ? 0.14 : 0.22 + 0.1 * u(rng)) * kFs);
        const double amp = std::pow(10.0, (s ? -22.0 : -16.0 - 8.0 * u(rng)) / 20.0);
        for (int i = 0; i < len && start + i < n; ++i) {
            const double env = std::sin(3.14159265358979 * i / len); // smooth syllable shape
            double x;
            if (s) { // S: white noise through a one-pole high-pass, mostly above 5 kHz
                const double w = gauss(rng);
                hp = 0.55 * (hp + w - prev);
                prev = w;
                x = hp * 1.6;
            } else { // voiced: harmonics up to 5 kHz falling 6 dB per octave, pitch wobbling +-5 %
                const double f = f0 * (1.0 + 0.05 * std::sin(2 * 3.14159265358979 * 3.0 * (start + i) / kFs));
                phase += 2 * 3.14159265358979 * f / kFs;
                x = 0;
                for (int k = 1; k * f < 5000; ++k) x += std::sin(k * phase) / k;
                x *= 0.5;
            }
            c.l[size_t(start + i)] = float(amp * env * x);
        }
        start += len + int((0.08 + 0.12 * u(rng)) * kFs);
    }
    const double g = std::pow(10.0, gainDb / 20.0);
    for (auto& x : c.l) x = float(std::clamp((x + noiseAmp * gauss(rng)) * g, -1.0, 1.0));
    c.r = c.l;
    return c;
}

inline bool has(const Suggestion& s, const char* id) {
    return std::any_of(s.chain.begin(), s.chain.end(), [&](const Fx& f) { return f.id == id; });
}
inline int at(const Suggestion& s, const char* id) {
    for (size_t i = 0; i < s.chain.size(); ++i)
        if (s.chain[i].id == id) return int(i);
    return -1;
}
inline float param(const Suggestion& s, const char* id, const char* key) {
    for (auto& f : s.chain)
        if (f.id == id)
            for (auto& [k, v] : f.params)
                if (k == key) return v;
    return -999;
}
inline bool hasAdvice(const Suggestion& s, const char* code) {
    return std::any_of(s.advice.begin(), s.advice.end(), [&](const Advice& a) { return a.code == code; });
}

inline void runAll(int& failures) {
    std::puts("voice assistant: loudness and pitch");
    {
        const Clip a = sineClip(997, -20, 4);
        const double l = lufs(a.l.data(), a.r.data(), a.size());
        std::printf("       -20 dBFS 997 Hz sine in both channels -> %.2f LUFS\n", l);
        CHECK(std::abs(l + 20) < 0.1, "loudness matches the BS.1770 calibration");
        const Clip b = sineClip(997, -20, 8, 0.5);
        CHECK(std::abs(lufs(b.l.data(), b.r.data(), b.size()) - l) < 0.2, "silence is gated out of the loudness");
        std::vector<float> saw(size_t(kFs * 2));
        for (size_t i = 0; i < saw.size(); ++i) {
            double x = 0;
            for (int k = 1; k * 150 < 4000; ++k) x += std::sin(2 * 3.14159265358979 * 150 * k * double(i) / kFs) / k;
            saw[i] = float(0.2 * x);
        }
        const double p = pitchHz(saw);
        std::printf("       150 Hz sawtooth -> pitch %.1f Hz\n", p);
        CHECK(std::abs(p - 150) < 2, "pitch tracking finds the fundamental, not a harmonic");
    }

    std::puts("voice assistant: measuring a voice");
    const Clip v = fakeVoice(16, 0);
    const Measure m = measure(v);
    std::printf("       speech %.1f dBFS, noise %.1f dBFS, pitch %.0f Hz (low %.0f), %.0f %% voice, spread %.1f dB\n", m.speechDb, m.noiseDb, m.f0Hz, m.f0LowHz,
                m.speechShare * 100, m.spreadDb);
    CHECK(m.ok, "a voice recording is accepted");
    CHECK(std::abs(m.noiseDb + 60) < 3, "room noise between words is measured (-60 dBFS)");
    CHECK(m.f0Hz > 110 && m.f0Hz < 130 && m.f0LowHz > 100 && m.f0LowHz <= m.f0Hz, "pitch of the voice is found (about 120 Hz)");
    CHECK(m.speechDb > -30 && m.speechDb < -16, "talking level is measured");
    CHECK(measure(sineClip(440, -20, 12)).problem.find("talking") != std::string::npos, "a steady tone is not mistaken for talking");
    CHECK(!measure(fakeVoice(5, 0)).ok, "a recording under 8 seconds is refused");

    std::puts("voice assistant: suggesting a chain");
    const Suggestion pod = suggest(v, m, Vibe::Podcast, Mic::Dynamic);
    std::printf("       trim %+.1f dB -> %d effects, out %.1f LUFS, peak %.2f dBFS\n", pod.trimDb, int(pod.chain.size()), pod.outLufs, pod.outPeakDb);
    for (auto& f : pod.chain) std::printf("         %-14s %s\n", f.name.c_str(), f.why.c_str());
    CHECK(std::abs(m.speechDb + pod.trimDb + 18) < 1.0, "gain staging puts talking at about -18 dBFS before the effects");
    CHECK(has(pod, "builtin:eq") && has(pod, "builtin:comp") && has(pod, "builtin:limiter") && has(pod, "builtin:deess"), "EQ, de-esser, compressor and limiter are suggested");
    CHECK(at(pod, "builtin:eq") < at(pod, "builtin:deess") && at(pod, "builtin:deess") < at(pod, "builtin:comp") && at(pod, "builtin:comp") < at(pod, "builtin:limiter"),
          "in the usual order: EQ, de-esser, compressor, limiter");
    CHECK(param(pod, "builtin:eq", "b1freq") >= 60 && param(pod, "builtin:eq", "b1freq") <= 100, "the low cut sits below the voice's lowest notes");
    CHECK(std::abs(pod.outLufs - pod.targetLufs) < 1.0, "the chain really comes out at the vibe's loudness target");
    CHECK(pod.outPeakDb <= -0.9, "and never goes over the -1 dBFS ceiling");
    CHECK(pod.before.size() == v.size() && pod.processed.size() == v.size(), "before and after previews are the whole recording");
    {
        const double bl = lufs(pod.before.l.data(), pod.before.r.data(), pod.before.size());
        float bp = 0;
        for (int i = 0; i < pod.before.size(); ++i) bp = std::max(bp, std::abs(pod.before.l[size_t(i)]));
        std::printf("       before preview %.1f LUFS, peak %.2f dBFS\n", bl, 20 * std::log10(std::max(bp, 1e-9f)));
        CHECK(bl < pod.outLufs + 0.5 && bl > pod.outLufs - 8 && bp <= 0.892f, "the before preview is matched in loudness as far as it can go without clipping");
    }
    bool sane = true;
    for (auto& f : pod.chain) {
        const juce::var p = paramsVar(f);
        sane = sane && p.isObject() && p.getDynamicObject()->getProperties().size() > 0;
    }
    CHECK(sane, "every suggested setting is a valid setting of its effect");

    const Suggestion music = suggest(v, m, Vibe::Music, Mic::Condenser);
    CHECK(!has(music, "builtin:gate") && std::abs(music.outLufs + 18) < 1.0, "music vocals: no gate, and more headroom (-18 LUFS)");
    CHECK(param(music, "builtin:comp", "ratio") < param(pod, "builtin:comp", "ratio") || param(music, "builtin:comp", "attack") > param(pod, "builtin:comp", "attack"),
          "music vocals get gentler compression than a podcast");

    std::puts("voice assistant: level advice");
    const Clip quietClip = fakeVoice(16, -30);
    const Suggestion quiet = suggest(quietClip, measure(quietClip), Vibe::Podcast, Mic::Unknown);
    CHECK(hasAdvice(quiet, "quiet") && quiet.trimDb <= 24, "a very quiet mic gets advice to turn the Duo up, and the trim stays in range");
    const Clip hotClip = fakeVoice(16, 22);
    const Suggestion hot = suggest(hotClip, measure(hotClip), Vibe::Podcast, Mic::Unknown);
    CHECK(hasAdvice(hot, "clipping") && hot.trimDb < 0, "a clipping mic gets advice to turn the Duo down, and the trim turns it down");
    CHECK(!hasAdvice(pod, "clipping") && !hasAdvice(pod, "quiet"), "a well set mic gets no level advice");
    const Clip noisyClip = fakeVoice(16, 0, -46);
    const Suggestion noisy = suggest(noisyClip, measure(noisyClip), Vibe::Stream, Mic::Unknown);
    CHECK(hasAdvice(noisy, "noisy"), "a loud room gets advice to move closer to the mic");
#if JM_HAVE_RNNOISE
    CHECK(has(noisy, "builtin:denoise") && at(noisy, "builtin:denoise") < at(noisy, "builtin:eq"), "a loud room gets Noise removal, early in the chain");
#endif
}

} // namespace voicecheck
