#pragma once
// Voice assistant: measures a short recording of someone talking or singing, then builds a chain of
// Jimmy Mixer's own effects for the sound they want (the "vibe"), and sets the input level (gain staging).
//
// It is measurement plus mixing rules, no machine learning and nothing leaves the PC:
//  1. measure(): room noise, peaks, speech level and loudness (ITU-R BS.1770 / EBU R128), pitch (YIN),
//     long-term tone in third-octave bands, and how strong the S sounds are.
//  2. suggest(): picks the trim, then builds the chain one stage at a time, running the recording through
//     each stage and measuring the result before choosing the next one (closed loop). The compressor's
//     threshold is searched until it turns speech down by the vibe's target amount, and the output level
//     is trimmed until the whole chain hits the vibe's loudness target.
// See docs/EFFECTS.md for the references and the numbers used.

#include <JuceHeader.h>

#include <array>
#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace jm::voice {

constexpr double kFs = 48000.0;
constexpr int kBands = 31; // third octaves, 20 Hz .. 20 kHz
double bandHz(int i);      // centre frequency of band i

struct Clip {
    std::vector<float> l, r;
    int size() const { return int(l.size()); }
};

struct Measure {
    bool ok = false;
    std::string problem;      // set when ok is false: why nothing can be suggested
    double seconds = 0;
    double peakDb = -120;     // loudest sample
    double clipPct = 0;       // share of samples at the very top (-0.1 dBFS or more)
    double noiseDb = -120;    // room noise (RMS) between words
    double noisePeakDb = -120;
    double speechDb = -120;   // average RMS while talking
    double quietPeakDb = -120; // the quiet end of talking (10th percentile of 10 ms peaks)
    double speechLufs = -70;  // integrated loudness (BS.1770, gated)
    double spreadDb = 0;      // loud minus quiet (95th - 10th percentile of 400 ms levels)
    double f0Hz = 0, f0LowHz = 0; // median and 10th percentile pitch (0 = not found)
    double speechShare = 0;   // share of the recording that is voice
    std::array<double, kBands> tone{}; // long-term spectrum of the voice, dB, mid band (500 Hz-2 kHz) = 0
};

enum class Vibe { Podcast, Stream, Warm, Bright, Music };
enum class Mic { Unknown, Dynamic, Condenser, Headset };
Vibe vibeFrom(const juce::String& s);
Mic micFrom(const juce::String& s);

struct Advice {
    std::string code; // clipping, quiet, hot, noisy, short
    std::string text;
};

struct Fx {
    std::string id, name, why;
    std::vector<std::pair<std::string, float>> params;
};

struct Suggestion {
    Measure m;
    double trimDb = 0;
    std::vector<Advice> advice;
    std::vector<Fx> chain;
    double outLufs = -70, outPeakDb = -120, targetLufs = -16;
    std::array<double, kBands> target{}; // the tone the EQ aims for (same scale as Measure::tone)
    std::array<double, kBands> after{};  // the voice's tone after the chain
    Clip before, processed;              // for the before/after preview (before is loudness-matched)
};

/** Measures a recording made before the channel's trim and effects. */
Measure measure(const Clip& c);
/** Builds the trim, advice and chain. Runs the recording through the chain (our own effects only). */
/** `cancel` (optional) is checked often; when it turns true this returns early with an empty chain. */
Suggestion suggest(const Clip& c, const Measure& m, Vibe vibe, Mic mic, const std::atomic<bool>* cancel = nullptr);

// ---- building blocks (also used by the tests) ---------------------------------------------------
/** Integrated loudness (LUFS) of a stereo clip, BS.1770-4 with the absolute and relative gates. */
double lufs(const float* l, const float* r, int n);
/** Median pitch (Hz) of a mono signal using YIN, 0 if no pitch is found. */
double pitchHz(const std::vector<float>& mono, double* low10 = nullptr);
/** Runs `chain` (built-in effect ids and settings) over the clip after `trimDb`. */
Clip render(const Clip& in, double trimDb, const std::vector<Fx>& chain, const std::atomic<bool>* cancel = nullptr);
/** The settings of one effect in `chain` as JSON, sanitized to the effect's ranges. */
juce::var paramsVar(const Fx& f);
juce::var toVar(const Suggestion& s);

} // namespace jm::voice
