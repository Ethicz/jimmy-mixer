// Checks the vocal effects library (engine/src/fx/VocalDsp.h, Vocal.cpp) on signals with known answers.
// Included by engine_test.cpp after dsp_checks.h (uses its CHECK macro and helpers).
#pragma once

#include "fx/Builtins.h"
#include "fx/VocalDsp.h"

namespace vocalcheck {
using namespace jm::dsp;
using dspcheck::fs;

/** Amplitude (dBFS) of the f component over the last n samples (exact-frequency DFT). */
inline double ampAt(const std::vector<float>& x, double f, size_t n) {
    const size_t from = x.size() - n;
    std::complex<double> acc(0);
    for (size_t i = 0; i < n; ++i) acc += double(x[from + i]) * std::polar(1.0, -2 * kPi * f * double(i) / fs);
    return linToDb(2.0 * std::abs(acc) / double(n));
}
inline double rmsDb(const std::vector<float>& x, size_t from, size_t to) {
    double s = 0;
    for (size_t i = from; i < to; ++i) s += double(x[i]) * x[i];
    return 10 * std::log10(std::max(s / double(std::max<size_t>(1, to - from)), 1e-20));
}
template <class D>
std::vector<float> runMono(D& d, std::vector<float> x) {
    std::vector<float> r = x;
    for (size_t i = 0; i < x.size(); i += 240) {
        const int n = int(std::min<size_t>(240, x.size() - i));
        d.process(x.data() + i, r.data() + i, n);
    }
    return x;
}
template <class D>
std::pair<std::vector<float>, std::vector<float>> runStereo(D& d, std::vector<float> l, std::vector<float> r) {
    for (size_t i = 0; i < l.size(); i += 240) {
        const int n = int(std::min<size_t>(240, l.size() - i));
        d.process(l.data() + i, r.data() + i, n);
    }
    return {l, r};
}
inline std::vector<float> tone(double f, double db, double secs) { return dspcheck::sine(f, db, secs); }
inline std::vector<float> mixOf(const std::vector<float>& a, const std::vector<float>& b) {
    std::vector<float> o(a);
    for (size_t i = 0; i < o.size() && i < b.size(); ++i) o[i] += b[i];
    return o;
}
inline double maxErr(const std::vector<float>& a, const std::vector<float>& b, size_t shift = 0) {
    double e = 0;
    for (size_t i = shift; i < a.size(); ++i) e = std::max(e, double(std::abs(a[i] - b[i - shift])));
    return e;
}

/** Runs a built-in through its real processor (the path the app uses). */
inline std::vector<float> runFx(const char* id, const juce::var& params, const std::vector<float>& in) {
    auto p = jm::fx::create(id);
    if (!p) return {};
    auto* o = new juce::DynamicObject();
    if (auto* src = params.getDynamicObject())
        for (auto& kv : src->getProperties()) o->setProperty(kv.name, kv.value);
    p->setParams(jm::fx::sanitize(*jm::fx::find(id), juce::var(o)));
    p->setRateAndBufferSizeDetails(fs, 240);
    p->prepareToPlay(fs, 240);
    juce::AudioBuffer<float> buf(2, 240);
    juce::MidiBuffer midi;
    std::vector<float> out(in.size());
    for (size_t i = 0; i < in.size(); i += 240) {
        const int n = int(std::min<size_t>(240, in.size() - i));
        buf.setSize(2, n, false, false, true);
        buf.copyFrom(0, 0, in.data() + i, n);
        buf.copyFrom(1, 0, in.data() + i, n);
        p->processBlock(buf, midi);
        std::copy_n(buf.getReadPointer(0), n, out.begin() + long(i));
    }
    return out;
}
inline juce::var obj(std::initializer_list<std::pair<const char*, double>> kv) {
    auto* o = new juce::DynamicObject();
    for (auto& [k, v] : kv) o->setProperty(k, v);
    return juce::var(o);
}

inline void runAll(int& failures) {
    std::puts("vocal effects: every effect");
    {
        std::mt19937 rng(5);
        std::uniform_real_distribution<float> u(-0.3f, 0.3f);
        std::vector<float> noise(static_cast<size_t>(fs));
        for (auto& x : noise) x = u(rng);
        int count = 0, dryOk = 0, mixes = 0, silentOk = 0;
        std::string loud;
        for (auto& e : jm::fx::vocalEffects()) {
            ++count;
            const bool hasMix = std::any_of(e.params.begin(), e.params.end(), [](const jm::fx::ParamSpec& p) { return p.id == "mix"; });
            if (hasMix) {
                ++mixes;
                const auto out = runFx(e.id.c_str(), obj({{"mix", 0}}), noise);
                if (maxErr(out, noise) < 1e-5) ++dryOk;
                else loud += e.name + " ";
            }
            const auto quiet = runFx(e.id.c_str(), juce::var(), std::vector<float>(size_t(fs), 0.0f));
            if (std::all_of(quiet.begin(), quiet.end(), [](float x) { return std::abs(x) < 1e-5f; })) ++silentOk;
            else loud += "(" + e.name + " not silent) ";
        }
        std::printf("       %d vocal effects, %d with a Mix control %s\n", count, mixes, loud.c_str());
        CHECK(count >= 25, "at least 25 vocal effects are offered");
        CHECK(dryOk == mixes, "Mix at 0 % passes the voice through untouched, on every effect that has Mix");
        CHECK(silentOk == count, "silence stays silent on every effect (nothing rings, hums or drifts on its own)");
    }

    std::puts("vocal effects: dynamics");
    {
        Expander ex;
        ex.set({-45, 2, 20, 2, 150});
        ex.prepare(fs);
        const auto q = runMono(ex, tone(1000, -60, 1.5)), l = [&] { Expander e2; e2.set({-45, 2, 20, 2, 150}); e2.prepare(fs); return runMono(e2, tone(1000, -30, 1.5)); }();
        std::printf("       expander: -60 dB in -> %.1f dB, -30 dB in -> %.1f dB\n", ampAt(q, 1000, 24000), ampAt(l, 1000, 24000));
        CHECK(std::abs(ampAt(q, 1000, 24000) + 75) < 1.0, "expander: 15 dB under the threshold at 2:1 comes out 15 dB lower");
        CHECK(std::abs(ampAt(l, 1000, 24000) + 30) < 0.1, "expander: above the threshold it's untouched");

        // multiband: with every ratio at 1:1 the bands add back flat (measured from the impulse response)
        Multiband mb;
        MultibandParams mp;
        mp.ratio = {1, 1, 1};
        mb.set(mp);
        mb.prepare(fs);
        std::vector<float> imp(static_cast<size_t>(1 << 16), 0.0f);
        imp[0] = 1;
        const auto ir = runMono(mb, imp);
        double worst = 0;
        for (double f : {50.0, 200.0, 1000.0, 3000.0, 8000.0, 15000.0}) {
            std::complex<double> acc(0);
            for (size_t i = 0; i < ir.size(); ++i) acc += double(ir[i]) * std::polar(1.0, -2 * kPi * f * double(i) / fs);
            worst = std::max(worst, std::abs(linToDb(std::abs(acc))));
        }
        std::printf("       multiband at 1:1: flat within %.3f dB\n", worst);
        CHECK(worst < 0.1, "multiband: with no compression the three bands add back flat");
        auto mbLow = [&](double f) { Multiband m2; MultibandParams q2; q2.thresh = {-40, 0, 0}; q2.ratio = {10, 1, 1}; m2.set(q2); m2.prepare(fs); return ampAt(runMono(m2, tone(f, -6, 1.5)), f, 24000); };
        const double b80 = mbLow(80), b1k = mbLow(1000);
        std::printf("       multiband squeezing the lows: 80 Hz %.1f dB, 1 kHz %.1f dB\n", b80, b1k);
        CHECK(b80 < -20 && std::abs(b1k + 6) < 0.5, "multiband: compressing the low band leaves the mids alone");

        AutoLevel al;
        al.set({-18, 15, 24, 12, -50});
        al.prepare(fs);
        auto sig = tone(1000, -27, 5);
        sig.resize(size_t(fs * 8), 0.0f); // then 3 s of silence
        const auto out = runMono(al, sig);
        const double settled = rmsDb(out, size_t(fs * 4), size_t(fs * 5));
        std::printf("       auto level: -30 dB talking -> %.1f dB, gain after silence %.1f dB\n", settled, al.gainDb());
        CHECK(std::abs(settled + 18) < 1.0, "auto level brings a quiet voice up to its target");
        CHECK(al.gainDb() < 13 && al.gainDb() > 11, "...and holds its gain through silence instead of boosting the room");

        auto dp = [&](std::vector<float> x) { DePlosive d; d.set({150, -30, 15}); d.prepare(fs); return runMono(d, std::move(x)); };
        const double v300 = ampAt(dp(tone(300, -12, 1.0)), 300, 24000), v2k = ampAt(dp(tone(2000, -12, 1.0)), 2000, 24000);
        CHECK(std::abs(v300 + 12) < 0.1 && std::abs(v2k + 12) < 0.1, "de-plosive: a voice without pops keeps its level");
        const double pop = ampAt(dp(tone(50, -6, 1.0)), 50, 24000);
        std::printf("       de-plosive: a 50 Hz thump at -6 dB -> %.1f dB\n", pop);
        CHECK(pop < -14, "de-plosive: a low thump is pulled down");

        auto de = [&](double f, double db) { DynEq d; d.set({400, 1.5, -30, -6, 5, 120}); d.prepare(fs); return ampAt(runMono(d, tone(f, db, 1.5)), f, 24000); };
        const double loudBox = de(400, -10), quietBox = de(400, -50), other = de(4000, -10);
        std::printf("       dynamic EQ: loud 400 Hz -> %.1f, quiet 400 Hz -> %.1f, loud 4 kHz -> %.1f dB\n", loudBox, quietBox, other);
        CHECK(std::abs(loudBox + 16) < 1.0 && std::abs(quietBox + 50) < 0.2 && std::abs(other + 10) < 0.5, "dynamic EQ: cuts its band only when that band is loud");
    }

    std::puts("vocal effects: tone and colour");
    {
        std::vector<float> imp(static_cast<size_t>(1 << 15), 0.0f);
        imp[0] = 1;
        const auto ir = runFx("builtin:tone", obj({{"presence", 6}}), imp);
        std::complex<double> acc(0);
        for (size_t i = 0; i < ir.size(); ++i) acc += double(ir[i]) * std::polar(1.0, -2 * kPi * 3500 * double(i) / fs);
        std::printf("       tone: presence +6 -> %.2f dB at 3.5 kHz\n", linToDb(std::abs(acc)));
        CHECK(std::abs(linToDb(std::abs(acc)) - 6) < 0.3, "tone: presence +6 dB measures +6 dB at 3.5 kHz");
        const auto flat = tone(700, -12, 0.5);
        CHECK(maxErr(runFx("builtin:tone", juce::var(), flat), flat) < 1e-6, "tone: all knobs at 0 is bit-transparent");

        auto exc = [&](double f) { Exciter e; e.set({3000, 12, 0.3}); e.prepare(fs); return runMono(e, tone(f, -12, 1.0)); };
        const auto low = tone(200, -12, 1.0);
        const double lowErr = linToDb(maxErr(exc(200), low));
        const auto hi = exc(4000);
        std::printf("       exciter: change on 200 Hz %.0f dB; 4 kHz makes 8 kHz at %.0f dB, 12 kHz at %.0f dB\n", lowErr, ampAt(hi, 8000, 24000), ampAt(hi, 12000, 24000));
        CHECK(lowErr < -45, "exciter: leaves the body of the voice alone");
        CHECK(ampAt(hi, 8000, 24000) > -70 && ampAt(hi, 12000, 24000) > -70, "exciter: adds harmonics above its frequency");

        auto sat = [&](double drive, double db) { Saturation s; SaturationParams p; p.driveDb = drive; s.set(p); s.prepare(fs); return runMono(s, tone(1000, db, 1.0)); };
        const auto clean = sat(0, -40), hard = sat(24, -6);
        const double thdClean = ampAt(clean, 3000, 24000) - ampAt(clean, 1000, 24000), thdHard = ampAt(hard, 3000, 24000) - ampAt(hard, 1000, 24000);
        std::printf("       saturation: 3rd harmonic %.0f dB (quiet, no drive), %.0f dB (24 dB drive)\n", thdClean, thdHard);
        CHECK(thdClean < -60 && thdHard > -30, "saturation: clean when quiet, rich when driven");

        LoFi lf;
        LoFiParams lp;
        lp.bits = 4;
        lf.set(lp);
        lf.prepare(fs);
        const auto crushed = runMono(lf, tone(440, -3, 0.5));
        std::vector<float> levels(crushed);
        std::sort(levels.begin(), levels.end());
        levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
        std::printf("       lo-fi at 4 bits: %d distinct levels\n", int(levels.size()));
        CHECK(levels.size() <= 17, "lo-fi: 4 bits leaves at most 17 levels");
        auto tel = [&](double f) { return ampAt(runFx("builtin:lofi", obj({{"lowcut", 300}, {"highcut", 3400}}), tone(f, -12, 1.0)), f, 24000); };
        CHECK(tel(80) < -30 && std::abs(tel(1000) + 12) < 1.0, "lo-fi: telephone bandwidth cuts the lows and keeps 1 kHz");
    }

    std::puts("vocal effects: time and space");
    {
        std::vector<float> imp(static_cast<size_t>(fs), 0.0f);
        imp[0] = 1;
        const auto echo = runFx("builtin:delay", obj({{"time", 100}, {"feedback", 0}, {"mix", 100}, {"lowcut", 20}, {"highcut", 20000}}), imp);
        size_t at = 1;
        for (size_t i = 1; i < echo.size(); ++i)
            if (std::abs(echo[i]) > std::abs(echo[at])) at = i;
        std::printf("       delay: 100 ms echo lands at %.2f ms\n", at / fs * 1000);
        CHECK(std::abs(double(at) - 4800) <= 2, "delay: the echo arrives exactly on time");

        std::vector<float> ri(static_cast<size_t>(fs * 6), 0.0f);
        ri[0] = 0.5f;
        const auto tail = runFx("builtin:reverb", obj({{"size", 60}, {"mix", 100}}), ri);
        const double early = rmsDb(tail, 0, size_t(fs / 2)), late = rmsDb(tail, size_t(fs * 5.5), tail.size());
        const bool fin = std::all_of(tail.begin(), tail.end(), [](float x) { return std::isfinite(x) && std::abs(x) < 4; });
        std::printf("       reverb: tail %.0f dB below its start after 5 s\n", early - late);
        CHECK(fin && early - late > 60, "reverb: a tail that dies away cleanly");

        Widener w;
        w.set({10, 1});
        w.prepare(fs);
        const auto x = tone(500, -12, 0.3);
        const auto [l, r] = runStereo(w, x, x);
        CHECK(maxErr(l, x) < 1e-6 && maxErr(r, x, 480) < 1e-6, "widener: Haas delays one side by exactly its time");

        Tremolo t;
        TremoloParams tp;
        tp.depth = 1;
        t.set(tp);
        t.prepare(fs);
        const auto tr = runMono(t, std::vector<float>(size_t(fs), 0.5f));
        CHECK(*std::min_element(tr.begin(), tr.end()) < 0.01f && *std::max_element(tr.begin(), tr.end()) > 0.49f, "tremolo: full depth swings from silence to full level");

        RingMod rm;
        rm.set({100, 1, 0});
        rm.prepare(fs);
        const auto ring = runMono(rm, tone(1000, -6, 1.0));
        CHECK(ampAt(ring, 1000, 24000) < -40 && ampAt(ring, 900, 24000) > -15 && ampAt(ring, 1100, 24000) > -15, "ring mod: replaces the tone with its sidebands");
    }

    std::puts("vocal effects: pitch and voice");
    {
        auto shift = [&](double semis) { return runFx("builtin:pitch", obj({{"semis", semis}}), tone(220, -12, 1.5)); };
        const auto up = shift(12), down = shift(-12);
        std::printf("       pitch +12: 440 Hz %.0f dB vs 220 Hz %.0f dB; -12: 110 Hz %.0f dB vs 220 Hz %.0f dB\n", ampAt(up, 440, 48000), ampAt(up, 220, 48000), ampAt(down, 110, 48000), ampAt(down, 220, 48000));
        CHECK(ampAt(up, 440, 48000) > ampAt(up, 220, 48000) + 12, "pitch shifter: +12 moves a note up an octave");
        CHECK(ampAt(down, 110, 48000) > ampAt(down, 220, 48000) + 12, "pitch shifter: -12 moves it down an octave");

        PitchTracker trk;
        trk.prepare(fs);
        const auto a3 = tone(196, -12, 0.5);
        for (float s : a3) trk.push(s);
        std::printf("       pitch tracker: 196 Hz -> %.1f Hz\n", trk.pitch());
        CHECK(std::abs(trk.pitch() - 196) < 2, "pitch correction hears the note it's given");
        CHECK(std::abs(nearestNoteHz(225, 0, 0) - 220) < 0.01 && std::abs(nearestNoteHz(225, 0, 1) - 220) < 0.01 && std::abs(nearestNoteHz(240, 0, 1) - 246.94) < 0.05,
              "pitch correction picks the nearest note in the key and scale");
        const auto tuned = runFx("builtin:pitchcorrect", obj({{"speed", 0}}), tone(225, -12, 2.0));
        std::printf("       pitch correction: 225 Hz in -> 220 Hz %.0f dB vs 225 Hz %.0f dB\n", ampAt(tuned, 220, 48000), ampAt(tuned, 225, 48000));
        CHECK(ampAt(tuned, 220, 48000) > ampAt(tuned, 225, 48000) + 10, "pitch correction pulls a slightly sharp note onto A3");

        std::vector<float> saw(static_cast<size_t>(fs * 2));
        for (size_t i = 0; i < saw.size(); ++i) {
            double s = 0;
            for (int k = 1; k * 140 < 6000; ++k) s += std::sin(2 * kPi * 140 * k * double(i) / fs) / k;
            saw[i] = float(0.15 * s * (i < saw.size() / 2 ? 1 : 0));
        }
        const auto voc = runFx("builtin:vocoder", juce::var(), saw);
        const double talk = rmsDb(voc, size_t(fs * 0.5), size_t(fs)), in = rmsDb(saw, size_t(fs * 0.5), size_t(fs)), after = rmsDb(voc, size_t(fs * 1.7), saw.size());
        std::printf("       vocoder: %.1f dB out for %.1f dB in, %.0f dB once the voice stops\n", talk, in, after);
        CHECK(std::abs(talk - in) < 6 && after < -70, "vocoder: plays the synth while you talk, silent when you stop");

        auto hum = [&](double f) { return ampAt(runFx("builtin:hum", juce::var(), tone(f, -12, 2.0)), f, 48000); };
        std::printf("       hum remover: 60 Hz -> %.0f dB, 180 Hz -> %.0f dB, 1 kHz -> %.2f dB\n", hum(60), hum(180), hum(1000));
        CHECK(hum(60) < -42 && hum(180) < -42 && std::abs(hum(1000) + 12) < 0.1, "hum remover: notches 60 Hz and its harmonics, leaves the voice");

        Utility u;
        UtilityParams up2;
        up2.gainDb = 6.0206;
        up2.pan = -1;
        u.set(up2);
        u.prepare(fs);
        const auto x = tone(440, -12, 0.1);
        const auto [l, r] = runStereo(u, x, x);
        CHECK(maxErr(l, [&] { auto y = x; for (auto& v : y) v *= 2; return y; }()) < 1e-5 && *std::max_element(r.begin(), r.end()) < 1e-6f, "utility: +6 dB doubles the level; full left silences the right");
    }

    std::puts("voice FX (voice changer)");
    {
        // a voice-like test signal: a 150 Hz buzz with harmonics, in syllables
        std::vector<float> talk(static_cast<size_t>(fs * 2));
        for (size_t i = 0; i < talk.size(); ++i) {
            double s = 0;
            for (int k = 1; k * 150 < 5000; ++k) s += std::sin(2 * kPi * 150 * k * double(i) / fs) / k;
            const double env = 0.5 - 0.5 * std::cos(2 * kPi * 3.0 * double(i) / fs);
            talk[i] = float(0.12 * s * env);
        }
        const double inRms = rmsDb(talk, 0, talk.size());
        auto runVoice = [&](int v, const std::vector<float>& x) { VoiceChanger vc; vc.prepare(fs); vc.set(v, 1, 0); return runMono(vc, x); };
        CHECK(maxErr(runVoice(0, talk), talk) == 0.0, "Off passes your voice through untouched");
        int sound = 0, silent = 0, finite = 0;
        std::string odd;
        const int n = VoiceChanger::kVoices;
        for (int v = 1; v < n; ++v) {
            const auto y = runVoice(v, talk);
            const double outRms = rmsDb(y, static_cast<size_t>(fs * 0.5), y.size());
            if (std::all_of(y.begin(), y.end(), [](float s) { return std::isfinite(s) && std::abs(s) < 4; })) ++finite;
            if (outRms > inRms - 15 && outRms < inRms + 8) ++sound;
            else odd += jm::fx::voices()[size_t(v)].second + " (" + std::to_string(int(outRms - inRms)) + " dB) ";
            const auto q = runVoice(v, std::vector<float>(static_cast<size_t>(fs), 0.0f));
            if (VoiceChanger::hisses(v) || std::all_of(q.begin(), q.end(), [](float s) { return std::abs(s) < 1e-5f; })) ++silent;
            else odd += "(" + jm::fx::voices()[size_t(v)].second + " not silent) ";
        }
        std::printf("       %d voices %s\n", n - 1, odd.c_str());
        CHECK(int(jm::fx::voices().size()) == n, "every voice has a name");
        CHECK(finite == n - 1, "every voice stays finite and in range");
        CHECK(sound == n - 1, "every voice comes out at a sensible level (within -15 to +8 dB of your voice)");
        CHECK(silent == n - 1, "every voice is silent when you are (except the radio voices' hiss)");
        const auto chip = runVoice(2, tone(220, -12, 1.5));
        std::printf("       chipmunk: 220 Hz in -> 329.6 Hz at %.0f dB\n", ampAt(chip, 329.63, 48000));
        CHECK(ampAt(chip, 329.63, 48000) > ampAt(chip, 220, 48000) + 12, "chipmunk is 7 semitones up");
        // switch voices mid-word: no clicks (the sample-to-sample step never jumps)
        VoiceChanger vc;
        vc.prepare(fs);
        vc.set(2, 1, 0);
        auto x = tone(220, -12, 2.0);
        double worst = 0;
        float prev = 0;
        for (size_t i = 0; i < x.size(); i += 240) {
            if (i == static_cast<size_t>(fs * 0.7)) vc.set(5, 1, 0); // chipmunk -> monster
            if (i == static_cast<size_t>(fs * 1.4)) vc.set(0, 1, 0); // -> off
            std::vector<float> r(240);
            vc.process(x.data() + i, r.data(), int(std::min<size_t>(240, x.size() - i)));
            for (size_t j = i; j < i + 240 && j < x.size(); ++j) {
                if (j > static_cast<size_t>(fs * 0.1)) worst = std::max(worst, double(std::abs(x[j] - prev)));
                prev = x[j];
            }
        }
        std::printf("       biggest sample step while switching: %.4f (a 220 Hz tone's own step is 0.0072)\n", worst);
        CHECK(worst < 0.03, "switching voices mid-word is click-free");
    }
}

} // namespace vocalcheck
