# Built-in effects

32 effects ship with Jimmy Mixer: the core six (Noise removal, EQ, Gate, De-esser, Compressor, Limiter) described first, then the 25-effect vocal library, then the Voice FX voice changer. They run inside the per-channel effects sandbox like any VST3 plugin, so they can sit anywhere in a chain. Their editors open inline in the effects panel.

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

## Vocal effects library

25 more built-ins, all written from their standard designs. They share one editor (presets, a live level history, In, Cut and Out meters, grouped knobs and a tip). Each has a behaviour test in `tests/vocal_checks.h`, plus three tests that run on every one of them: Mix at 0 % passes the voice through bit for bit, silence stays silent, and every preset stays in range and processes cleanly.

| Effect | Design | Tested |
|---|---|---|
| Expander | Downward expander: each dB under the threshold becomes Ratio dB under, down to Range | 15 dB under at 2:1 comes out 15 dB lower; above the threshold untouched |
| Multiband compressor | 3 bands from Linkwitz-Riley 4th-order crossovers; the low band also passes the high crossover's all-pass so the bands add back flat; one Giannoulis compressor per band | Flat within 0.001 dB at 1:1; squeezing the lows leaves 1 kHz alone |
| Auto level | Slow AGC: 200 ms RMS level slews the gain toward Target at Speed dB/s, within Max boost and Max cut; a 5 ms detector holds the gain the moment you stop talking | A -30 dB voice settles at -18 dB; gain holds through silence |
| De-plosive | LR4 split at Below; the low band's envelope (0.3 ms attack) pulls only that band down at 8:1 | A 300 Hz or 2 kHz voice keeps its level within 0.1 dB; a 50 Hz thump drops 14 dB |
| Dynamic EQ | Bell whose gain follows the level in its own band (band-pass detector, 4:1), cut or boost | Loud 400 Hz cut by its range; quiet 400 Hz and loud 4 kHz untouched |
| Tone | Low shelf 100 Hz, bell 250 Hz, bell 3.5 kHz, high shelf 10 kHz (Simper SVF) | Presence +6 measures +6.00 dB; all at 0 is bit-transparent |
| Exciter | High-pass, biased tanh with anti-aliasing (adds even and odd harmonics), high-pass again, mixed in | 200 Hz changes by less than -45 dB; 4 kHz gains 8 and 12 kHz harmonics |
| Saturation | Tape (tanh), tube (biased tanh, DC removed) or soft clip, with first-order antiderivative anti-aliasing (Parker et al., DAFx 2016); unity small-signal gain | Third harmonic -102 dB clean, -10 dB at 24 dB drive |
| Lo-fi | Band limit, drive, bit depth, sample-and-hold rate reduction, hiss | 4 bits leaves 13 levels; telephone bandwidth cuts 80 Hz by 30 dB and keeps 1 kHz |
| Chorus, Flanger, Vibrato, Doubler | Modulated fractional delay lines (Hermite interpolation); vibrato depth set from the pitch ratio of a sinusoidal delay | Bounded, silent on silence, dry at Mix 0 |
| Phaser | 4 to 12 first-order all-passes swept exponentially, with feedback | Same |
| Tremolo, Ring mod | Amplitude LFO / multiplication by a carrier | Full depth swings from silence to full level; ring mod replaces 1 kHz with its 900 and 1100 Hz sidebands |
| Widener | Haas delay on the right side, plus mid / side width | The right side is delayed by exactly its time |
| Delay | Filtered feedback delay, ping-pong, ducking from the voice's envelope, tape-style glide on time changes | The echo lands within one sample of its time |
| Reverb | Schroeder / Moorer network in the public-domain Freeverb layout: 8 damped combs and 4 all-passes per side, pre-delay, low and high cut | The tail falls more than 60 dB in 5 s and stays finite |
| Pitch shifter, Harmonizer | Two read heads through a delay line at the pitch ratio. Each splice is placed by cross-correlation so the waveforms line up, then crossfaded over 10 ms (pitch-synchronous, after Lent 1989). About 20 ms of latency | +12 turns 220 Hz into 440 Hz at full level; -12 gives 110 Hz |
| Vocoder | 16 band-passes (100 Hz to 8 kHz) on the voice set the level of the same bands of a PolyBLEP saw synth (one note or a chord); hiss above 5 kHz passes through; level matched to the input | Output level within 6 dB of the input; silent when the voice stops |
| Pitch correction | YIN pitch tracking on a 12 kHz copy every 5.3 ms, nearest note in the key and scale, a speed control, then the pitch shifter above | Tracks 196 Hz to 0.1 Hz; a 225 Hz note comes out at 220 Hz (A3) |
| Hum remover | Notches (Simper SVF) at 50 or 60 Hz and up to 8 harmonics | 60 and 180 Hz drop by over 100 dB; 1 kHz untouched |
| Utility | Gain, pan, width, mono, swap, polarity | +6 dB doubles the level; full left silences the right |

CPU, measured on 10 s of audio in an optimized build: the heaviest is Pitch correction at about 3 % of one core, then Multiband (1.6 %) and Vocoder (1.1 %). Everything else is under 1 %.

## Voice FX (voice changer)

One effect that holds 21 voices, so switching voices is a setting change rather than a chain rebuild. It sits at the end of a mic's chain (added the first time you pick a voice) and leaves your other effects alone. Pick voices from the Voice FX button at the top of the mixer, or put them on Stream Deck keys (Voice FX action: tap to toggle, or on while held).

| | |
|---|---|
| Voices | Robot, Chipmunk, Helium, Deep voice, Monster, Demon, Alien, Dalek, Telephone, AM radio, Walkie-talkie, Megaphone, Cave, Cathedral, Echo, Underwater, Drunk, Stadium announcer, Hard auto-tune, Robot choir, Ghost |
| Design | Each voice is a tuned combination of the library's effects (pitch shifter, pitch correction, vocoder, ring mod, saturation, lo-fi, EQ, vibrato, chorus, flanger, delay, reverb). Everything is set up when the effect loads; nothing is created while audio runs |
| Switching | The voice fades to your normal voice over 20 ms, the old voice's echoes and tails are cleared, the new one is set up and fades in over 20 ms. Off passes your voice through untouched |
| On air | While a voice is on, the mic strip shows a badge and the Voice FX button glows with the voice's name, so you don't forget it's on |
| Tested | Off is bit-transparent; every voice stays finite, comes out within -15 to +8 dB of your voice and is silent when you are (apart from the radio voices' hiss); Chipmunk lands 7 semitones up; switching mid-word never steps more than a smooth waveform would. Through the engine: a Stream Deck key switches voices, the first voice adds one voice changer and later ones don't add more, pressing the lit key goes back to your voice |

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
- Linkwitz-Riley crossovers: S. Linkwitz, "Active Crossover Networks for Noncoincident Drivers", JAES 24(1), 1976
- Antiderivative anti-aliasing: J. Parker, V. Zavalishin, E. Le Bivic, "Reducing the Aliasing of Nonlinear Waveshaping Using Continuous-Time Convolution", DAFx 2016
- Reverb: M. Schroeder, "Natural Sounding Artificial Reverberation", JAES 10(3), 1962; J. Moorer, "About This Reverberation Business", CMJ 3(2), 1979; Freeverb by Jezar at Dreampoint (public domain), used here for its comb and all-pass tunings
- Pitch shifting: K. Lent, "An Efficient Method for Pitch Shifting Digitally Sampled Sounds", CMJ 13(4), 1989
- Band-limited oscillators (PolyBLEP): V. Valimaki and A. Huovilainen, "Antialiasing Oscillators in Subtractive Synthesis", IEEE Signal Processing Magazine, 2007
