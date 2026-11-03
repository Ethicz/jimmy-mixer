# Built-in effects

Five effects ship with Jimmy Mixer: Noise removal, EQ, Gate, Compressor and Limiter. They run inside the per-channel effects sandbox like any VST3 plugin, so they can sit anywhere in a chain. Their editors open inline in the effects panel.

Every design below comes from a published reference. Automated tests (`tests/dsp_checks.h`, `tests/eq_curve_test.mjs`) check the real audio against that reference on every build.

## Noise removal

| | |
|---|---|
| Design | RNNoise v0.2 by Jean-Marc Valin / Xiph.Org (BSD): a small recurrent neural network that estimates, for 22 frequency bands, how much of each 10 ms frame is voice, then turns the rest down. Model trained only on public datasets |
| Supply chain | Source pinned to the v0.2 git commit; model file pinned by SHA-256 (matches the hash nixpkgs pins independently). Built on GitHub's machines; a changed download fails the build |
| Controls | Strength blends the cleaned and original sound (time-aligned). Voice gate uses RNNoise's voice-activity estimate to pull non-voice down a further 20 dB, with a 150 ms hold so word endings survive |
| Latency | 30 ms (RNNoise's 20 ms plus one 10 ms frame of buffering), reported to the mixer |
| Tested | At 0 % strength the output is the input bit for bit, delayed by exactly the reported latency. Measured delay equals reported latency. Steady noise drops by more than 15 dB, and a voice-like signal is cut far less than the noise. CPU is measured on every build |

## EQ (8 bands)

| | |
|---|---|
| Filter | Andrew Simper (Cytomic), "Solving the continuous SVF equations using trapezoidal integration and equivalent currents" (SvfLinearTrapOptimised2, 2013). Used by many open-source projects (chowdsp_utils, simper-filter, Elementary Audio). |
| Band types | Bell, low shelf, high shelf, low cut, high cut (12, 24 or 48 dB/oct Butterworth cascades), notch |
| Why this filter | Same curves as the RBJ Audio EQ Cookbook biquads, but it stays stable and click-free while you drag a band (biquads can pop or blow up when coefficients change fast) |
| Smoothing | Frequency and Q glide on a log scale, gain in dB, about 20 ms. Coefficients update every 32 samples |
| Analyzer | 4096-point Hann FFT of the EQ's input, folded into 64 log-spaced bands, with parabolic peak interpolation so tones read their true level |
| Tested | All 6 types match the RBJ cookbook to 0.0000 dB. The filter's measured impulse response matches the curve the UI draws to 0.0002 dB (JS check in CI). Butterworth cuts are -3.01 dB at cutoff. Sweeping every knob fast on loud noise stays stable |

## Compressor

| | |
|---|---|
| Design | D. Giannoulis, M. Massberg, J. D. Reiss, "Digital Dynamic Range Compressor Design: A Tutorial and Analysis", JAES 60(6), 2012 |
| Details | Feed-forward, stereo-linked, log-domain soft-knee gain computer (eq. 4 of the paper), smooth decoupled peak detector. Optional key filter (high-pass on the detector only), parallel mix |
| Auto make-up | Sets the gain so a -18 dBFS signal, a typical speech level, comes out at -18 dBFS. That's gentler than the paper's "0 dB in = 0 dB out", which over-boosts voice |
| Tested | Steady-state output follows the static curve within 0.3 dB (hard and soft knee). Attack time constant gives about 63 % of the change in one tau |

## Gate

| | |
|---|---|
| Design | Standard noise gate (see Wikipedia "Noise gate" and MathWorks `noiseGate`). Opens above the threshold and closes below threshold minus hysteresis, so it doesn't chatter. Hold bridges short pauses between words. Range sets how quiet it gets when closed |
| Timing | Attack and release use the 10 to 90 % convention. The detector has instant attack and 10 ms decay, so it doesn't flutter on low notes |
| Tested | Passes audio untouched when open, closes exactly to its range, hysteresis keeps either state between the thresholds, hold delays the close |

## Limiter

| | |
|---|---|
| Design | Look-ahead peak limiter. The gain each sample needs goes through a sliding-window minimum (peak hold) over 2 ms, then an exponential release, then a box filter (moving average) of the same 2 ms, while the audio is delayed to match. Every value inside the average is at or below what the peak needs, so the average is too, and the output can't exceed the ceiling. Same idea as the Signalsmith and LazyLimiter look-ahead limiters |
| Latency | 95 samples (2 ms), reported to the mixer and shown in the effects panel |
| Tested | Bursts of +12 dB peaks into a -1 dB ceiling come out at -1.0001 dB at most. Below the ceiling it's bit-transparent apart from the delay |
| Ceiling advice | -1 dB for streaming. Lossy encoders (Opus, AAC) create peaks between samples, so material near 0 dBFS can clip after encoding. Spotify's guidance is -1 dBTP, or -2 dBTP for loud material |

## Presets

They're starting points, so tweak by ear. EQ and compressor values follow common vocal and podcast guidance: high-pass around 80 Hz, mud at 200 to 500 Hz, presence at 1 to 4 kHz, air above 10 kHz; compression around 4:1, 3 to 5 ms attack, 100 ms release.

| Effect | Presets |
|---|---|
| Noise removal | Light (fan hum). Normal. Strong (keyboard and room). Very noisy room |
| EQ | Flat. Voice: clean and clear. Voice: warm broadcast. Voice: dynamic mic (PodMic, SM7B). Voice: tame harshness. Remove rumble. Phone / radio effect. Music: loudness smile. Game: hear footsteps. Chat: voices forward |
| Gate | Voice: gentle. Voice: home studio. Voice: noisy room. Keyboard and desk noise. Hard gate (silence) |
| Compressor | Voice: gentle leveler. Voice: podcast. Voice: radio. Chat leveler. Game: tame explosions. Music: glue. Parallel punch |
| Limiter | Streaming safe (-1 dB). Loud material (-2 dB). Louder voice. Gentle (slow release). Protect your ears (-6 dB) |

A good voice chain: Noise removal, then EQ, then Compressor, then Limiter (Streaming safe). With Noise removal on you usually don't need the Gate.

## Sources

- RNNoise: https://github.com/xiph/rnnoise and https://jmvalin.ca/demo/rnnoise/

- Simper SVF: https://cytomic.com/files/dsp/SvfLinearTrapOptimised2.pdf (via https://docs.rs/simper-filter)
- RBJ Audio EQ Cookbook (W3C): https://w3.org/2011/audio/audio-eq-cookbook.html
- Giannoulis et al. 2012: https://www.academia.edu/31481096/Digital_Dynamic_Range_Compressor_Design_A_Tutorial_and_Analysis
- MathWorks compressor / limiter / noise gate equations: https://www.mathworks.com/help/audio/ref/compressor.html, https://uk.mathworks.com/help/audio/ref/limiter.html, https://www.mathworks.com/help/audio/ref/noisegate.html
- Noise gate parameters: https://en.wikipedia.org/wiki/Noise_gate
- Look-ahead limiter references: https://github.com/magnetophon/LazyLimiter
- Vocal EQ ranges: https://audient.com/tutorial/how-to-eq-vocals/
- Podcast compression starting points: https://www.acast.com/en/blog/a-guide-to-vocal-compression-for-podcasters
- True peak ceilings: https://productionadvice.co.uk/spotify-upload-true-peak/
