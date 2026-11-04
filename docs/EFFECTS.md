# Built-in effects

Six effects ship with Jimmy Mixer: Noise removal, EQ, Gate, De-esser, Compressor and Limiter. They run inside the per-channel effects sandbox like any VST3 plugin, so they can sit anywhere in a chain. Their editors open inline in the effects panel.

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

## De-esser

| | |
|---|---|
| Design | Split-band dynamic shelf. A detector hears only the S range (a 2-pole high-pass at Frequency, stereo-linked peak, 0.5 ms attack, 60 ms release). How far it goes over Threshold sets the cut at a fixed 5:1, never more than Max cut. Split mode applies the cut with a high shelf at the same frequency, so only the S range moves; Wide mode turns the whole voice down instead. The shelf is redesigned every 16 samples from the smoothed gain, so it never clicks |
| Listen | Listen to S sounds plays only what the detector hears, for finding the right frequency |
| Latency | None |
| Tested | With a 300 Hz voice tone and a 9 kHz S at the same level, split mode leaves the voice within 0.2 dB and cuts the S by its max cut. An S below the threshold is untouched. A loud low voice with no S passes bit for bit. Wide mode turns both down. The cut follows 5:1 and stops at Max cut |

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
| De-esser | Voice: gentle. Voice: lower voice. Voice: higher voice. Bright mic (condenser). Strong (very sharp S) |
| Gate | Voice: gentle. Voice: home studio. Voice: noisy room. Keyboard and desk noise. Hard gate (silence) |
| Compressor | Voice: gentle leveler. Voice: podcast. Voice: radio. Chat leveler. Game: tame explosions. Music: glue. Parallel punch |
| Limiter | Streaming safe (-1 dB). Loud material (-2 dB). Louder voice. Gentle (slow release). Protect your ears (-6 dB) |

A good voice chain: Noise removal, then EQ, then De-esser, then Compressor, then Limiter (Streaming safe). With Noise removal on you usually don't need the Gate. The voice assistant (below) builds this for you.

## Voice assistant

Record about 30 seconds on a mic channel (effects panel, Voice assistant). It sets the channel's Trim and builds a chain from the effects above for the sound you pick. It's measurement plus mixing rules, with no AI service, and nothing leaves the PC. The recording is kept in memory only and is deleted when the window closes. Only the app's own window can start a recording: Stream Deck keys and other local tools can't.

| Step | What it does |
|---|---|
| Measure | Room noise from the quiet start and the gaps between words (10 ms frames). Talking level, peaks and clipping. Loudness by ITU-R BS.1770-4 (K-weighting with the standard's 48 kHz coefficients, 400 ms blocks, -70 LUFS and -10 LU gates). Pitch with YIN (de Cheveigne and Kawahara 2002). Tone as a third-octave long-term spectrum of the talking parts. S sounds from the energy above about 6 kHz |
| Gain staging | Trim puts average talking at about -18 dBFS before the effects, keeping peaks under -1 dBFS. It never touches the Duo: if the Duo is clipping, very quiet or very hot, it says so and asks you to turn the Duo's mic gain |
| Tone | The EQ moves your voice 60 % of the way toward a target: an average voice (the shape of the long-term average speech spectrum in Byrne et al. 1994, approximate values) plus the vibe's warmth, presence and air. Low cut sits below your lowest notes. Every move is capped, and the air boost is held back in a noisy room |
| Closed loop | It runs your recording through each stage before picking the next. The De-esser threshold comes from your S sounds measured after the EQ. The Compressor threshold is searched until it turns talking down by the vibe's amount. The Compressor's output level is then adjusted until the whole chain measures the vibe's loudness |
| Preview | Before and After play on the Me (Monitor) output only, never on Stream. Before is matched in loudness to After, so you compare sound rather than volume. Switching keeps your place |
| Apply | Replaces the channel's effects and sets its Trim. Undo puts back exactly what was there |

| Vibe | Loudness | Leveling | Character |
|---|---|---|---|
| Podcast | -16 LUFS | about 5 dB at 3:1 | a little warmth, presence and air |
| Streaming and chat | -16 LUFS | about 6 dB at 4:1, fast | more presence, firmer gate for keyboards |
| Warm radio | -16 LUFS | about 7 dB at 4:1, slower | more low warmth, softer top |
| Bright and clear | -16 LUFS | about 5 dB at 3:1 | less low end, more air, stronger de-essing |
| Music vocal | -18 LUFS | about 4 dB at 2.5:1, slow | no gate, more headroom for a mix |

-16 LUFS with peaks under -1 dBFS is Apple's podcast recommendation and a common target for voice online.

Tested on every build (`tests/voice_checks.h` and the engine test): loudness matches the BS.1770 calibration to 0.1 LU, pitch tracking finds a 150 Hz fundamental, and on a synthetic voice with known noise, pitch and S sounds it measures each, puts talking at -18 dBFS, builds the chain in order, and lands within 1 LU of the target without going over -1 dBFS. Quiet, clipping and noisy recordings get the right advice. Through the engine: outside tools can't record, a short recording is refused, previews play and keep their place, apply and undo restore exactly.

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
- Loudness measurement: ITU-R BS.1770-4, https://www.itu.int/rec/R-REC-BS.1770 and EBU R 128, https://tech.ebu.ch/publications/r128
- Podcast loudness (-16 LUFS, -1 dBFS peak): https://podcasters.apple.com/support/audio-requirements
- YIN pitch tracking: A. de Cheveigne and H. Kawahara, "YIN, a fundamental frequency estimator for speech and music", JASA 111(4), 2002
- Long-term average speech spectrum: D. Byrne et al., "An international comparison of long-term average speech spectra", JASA 96(4), 1994
