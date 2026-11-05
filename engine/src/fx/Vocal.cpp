// The vocal effects library: specs (controls, presets, tips) and the processors that wrap the DSP in
// VocalDsp.h. They run in the effects sandbox exactly like the original six built-ins.
#include "Builtins.h"
#include "VocalDsp.h"

namespace jm::fx {

namespace {

using PV = std::vector<std::pair<std::string, float>>;
const std::vector<std::string> kOffOn{"Off", "On"};

ParamSpec P(const char* id, const char* name, const char* unit, float mn, float mx, float def, float step, bool log, const char* group,
            std::vector<std::string> choices = {}) {
    ParamSpec p;
    p.id = id;
    p.name = name;
    p.unit = unit;
    p.min = mn;
    p.max = mx;
    p.def = def;
    p.step = step;
    p.log = log;
    p.group = group;
    p.choices = std::move(choices);
    return p;
}
EffectSpec E(const char* id, const char* name, const char* cat, const char* blurb, const char* hint, bool reduction, std::vector<ParamSpec> params,
             std::vector<PresetSpec> presets) {
    EffectSpec s{id, name, cat, blurb, std::move(params), std::move(presets)};
    s.hint = hint;
    s.reduction = reduction;
    return s;
}
ParamSpec Mix(float def = 100, const char* group = "Output") { return P("mix", "Mix", "%", 0, 100, def, 1, false, group); }

std::vector<std::string> notes() { // C2 .. B4 for the vocoder's synth
    static const char* n[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    std::vector<std::string> v;
    for (int o = 2; o <= 4; ++o)
        for (auto* x : n) v.push_back(std::string(x) + std::to_string(o));
    return v;
}
const std::vector<std::string> kKeys{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const std::vector<std::string> kIntervals{"Off", "Octave down", "Fifth down", "Fourth down", "Third down", "Minor third up", "Third up", "Fourth up", "Fifth up", "Octave up"};
const int kIntervalSemis[] = {0, -12, -7, -5, -4, 3, 4, 5, 7, 12};

std::vector<std::string> voiceNames() {
    std::vector<std::string> v;
    for (auto& [id, name] : voices()) v.push_back(name);
    return v;
}

std::vector<EffectSpec> build() {
    std::vector<EffectSpec> v;
    // ---- dynamics ------------------------------------------------------------------------------
    v.push_back(E("builtin:expander", "Expander", "Fx|Dynamics", "A gentle gate: turns quiet sounds down smoothly instead of cutting them",
                  "Set Threshold just above your room noise. A 2:1 ratio sounds natural; higher gets closer to a gate.", true,
                  {P("thresh", "Threshold", "dB", -80, 0, -45, 0.5f, false, "Detection"), P("ratio", "Ratio", ":1", 1, 8, 2, 0, true, "Detection"),
                   P("range", "Range", "dB", 0, 60, 20, 0.5f, false, "Detection"), P("attack", "Attack", "ms", 0.1f, 50, 2, 0, true, "Timing"),
                   P("release", "Release", "ms", 10, 1000, 150, 0, true, "Timing")},
                  {{"Voice: natural", {{"thresh", -45}, {"ratio", 2}, {"range", 15}}}, {"Voice: tighter", {{"thresh", -40}, {"ratio", 3}, {"range", 25}}},
                   {"Noisy room", {{"thresh", -36}, {"ratio", 4}, {"range", 30}, {"release", 100}}}}));
    v.push_back(E("builtin:multiband", "Multiband compressor", "Fx|Dynamics", "Three compressors for lows, mids and highs, so a boomy word doesn't dull the rest",
                  "Lower one band's Threshold to tame just that range. With every Ratio at 1:1 it's perfectly flat.", true,
                  {P("xlow", "Low / mid", "Hz", 60, 1000, 200, 0, true, "Crossovers"), P("xhigh", "Mid / high", "Hz", 1000, 12000, 3000, 0, true, "Crossovers"),
                   P("lthresh", "Threshold", "dB", -60, 0, -24, 0.5f, false, "Low"), P("lratio", "Ratio", ":1", 1, 10, 2, 0, true, "Low"), P("lgain", "Gain", "dB", -12, 12, 0, 0.1f, false, "Low"),
                   P("mthresh", "Threshold", "dB", -60, 0, -24, 0.5f, false, "Mid"), P("mratio", "Ratio", ":1", 1, 10, 2, 0, true, "Mid"), P("mgain", "Gain", "dB", -12, 12, 0, 0.1f, false, "Mid"),
                   P("hthresh", "Threshold", "dB", -60, 0, -24, 0.5f, false, "High"), P("hratio", "Ratio", ":1", 1, 10, 2, 0, true, "High"), P("hgain", "Gain", "dB", -12, 12, 0, 0.1f, false, "High"),
                   P("attack", "Attack", "ms", 0.5f, 100, 10, 0, true, "Timing"), P("release", "Release", "ms", 10, 1000, 120, 0, true, "Timing")},
                  {{"Flat (off)", {{"lratio", 1}, {"mratio", 1}, {"hratio", 1}}},
                   {"Voice: even", {{"lthresh", -28}, {"lratio", 3}, {"mthresh", -24}, {"mratio", 2}, {"hthresh", -30}, {"hratio", 2.5f}}},
                   {"Tame boom", {{"lthresh", -32}, {"lratio", 4}, {"mratio", 1}, {"hratio", 1}}},
                   {"Broadcast", {{"lthresh", -30}, {"lratio", 4}, {"mthresh", -28}, {"mratio", 3}, {"mgain", 1}, {"hthresh", -30}, {"hratio", 3}, {"hgain", 1.5f}, {"attack", 5}}}}));
    v.push_back(E("builtin:autolevel", "Auto level", "Fx|Dynamics", "Rides your volume like a broadcast leveler, so quiet and loud stretches even out",
                  "It works slowly (seconds, not words), so it sits well before a Compressor. Floor stops it boosting the room when you're quiet.", false,
                  {P("target", "Target", "dB", -36, -6, -18, 0.5f, false, "Level"), P("speed", "Speed", "dB/s", 0.5f, 30, 6, 0, true, "Level"),
                   P("boost", "Max boost", "dB", 0, 24, 12, 0.5f, false, "Limits"), P("cut", "Max cut", "dB", 0, 24, 12, 0.5f, false, "Limits"),
                   P("floor", "Floor", "dB", -80, -20, -50, 0.5f, false, "Limits")},
                  {{"Gentle", {{"speed", 3}, {"boost", 6}, {"cut", 6}}}, {"Normal", {}}, {"Fast (chat, calls)", {{"speed", 15}}},
                   {"Quiet talker", {{"boost", 18}, {"floor", -55}}}}));
    v.push_back(E("builtin:deplosive", "De-plosive", "Fx|Dynamics", "Catches P and B pops and turns down just the low thump",
                  "Lower Threshold until the Cut meter moves on pops but not on normal words.", true,
                  {P("freq", "Below", "Hz", 60, 300, 150, 0, true, "Pops"), P("thresh", "Threshold", "dB", -60, 0, -30, 0.5f, false, "Pops"),
                   P("range", "Max cut", "dB", 0, 30, 15, 0.5f, false, "Pops")},
                  {{"Normal", {}}, {"Close to the mic", {{"thresh", -36}, {"range", 20}}}, {"Deep voice", {{"freq", 110}, {"thresh", -28}}}}));
    v.push_back(E("builtin:dyneq", "Dynamic EQ", "Fx|EQ", "One EQ band that only moves when that range gets loud",
                  "Great for a boxy or harsh note that only shows up on some words. Negative Range cuts, positive boosts.", true,
                  {P("freq", "Frequency", "Hz", 40, 16000, 400, 0, true, "Band"), P("q", "Q", "", 0.3f, 10, 1.5f, 0, true, "Band"),
                   P("thresh", "Threshold", "dB", -60, 0, -30, 0.5f, false, "Detection"), P("range", "Range", "dB", -18, 18, -6, 0.1f, false, "Detection"),
                   P("attack", "Attack", "ms", 0.5f, 100, 5, 0, true, "Timing"), P("release", "Release", "ms", 10, 1000, 120, 0, true, "Timing")},
                  {{"Tame boxiness (400 Hz)", {}}, {"Tame harshness (3.5 kHz)", {{"freq", 3500}, {"q", 2.5f}, {"thresh", -34}, {"range", -5}}},
                   {"Tame boom (150 Hz)", {{"freq", 150}, {"q", 1}, {"range", -6}}}, {"Bright when loud", {{"freq", 8000}, {"q", 0.7f}, {"range", 3}, {"thresh", -36}}}}));
    // ---- tone ----------------------------------------------------------------------------------
    v.push_back(E("builtin:tone", "Tone", "Fx|EQ", "Four simple knobs: bass, warmth, presence and air",
                  "The quick way to shape a voice. Use the EQ for anything more precise.", false,
                  {P("bass", "Bass", "dB", -12, 12, 0, 0.1f, false, "Tone"), P("warmth", "Warmth", "dB", -12, 12, 0, 0.1f, false, "Tone"),
                   P("presence", "Presence", "dB", -12, 12, 0, 0.1f, false, "Tone"), P("air", "Air", "dB", -12, 12, 0, 0.1f, false, "Tone"),
                   P("output", "Output", "dB", -24, 24, 0, 0.1f, false, "Output")},
                  {{"Flat", {}}, {"Fuller voice", {{"bass", 2}, {"warmth", 2}}}, {"Clearer voice", {{"warmth", -2}, {"presence", 3}, {"air", 2}}},
                   {"Less harsh", {{"presence", -3}, {"air", -1}}}}));
    v.push_back(E("builtin:exciter", "Exciter", "Fx|Distortion", "Adds sparkle by creating fresh harmonics above a frequency",
                  "A little goes a long way: 15 to 30 % is usually plenty. Use after the EQ.", false,
                  {P("freq", "Above", "Hz", 1000, 12000, 3000, 0, true, "Exciter"), P("drive", "Drive", "dB", 0, 24, 12, 0.1f, false, "Exciter"),
                   P("amount", "Amount", "%", 0, 100, 25, 1, false, "Exciter")},
                  {{"Subtle sparkle", {{"amount", 15}}}, {"Bright and forward", {{"freq", 2500}, {"amount", 35}}}, {"Air only", {{"freq", 8000}, {"amount", 30}}}}));
    v.push_back(E("builtin:saturation", "Saturation", "Fx|Distortion", "Tape, tube or soft-clip warmth, from a touch of glue to full grit",
                  "Quiet parts keep their level; Drive shapes the peaks. Lower Mix for parallel saturation.", false,
                  {P("drive", "Drive", "dB", 0, 36, 6, 0.1f, false, "Drive"), P("type", "Type", "", 0, 2, 0, 1, false, "Drive", {"Tape", "Tube", "Soft clip"}),
                   P("tone", "Tone", "Hz", 1000, 20000, 20000, 0, true, "Tone"), Mix(100), P("output", "Output", "dB", -24, 12, 0, 0.1f, false, "Output")},
                  {{"Tape warmth", {{"drive", 6}, {"type", 0}}}, {"Tube glow", {{"drive", 9}, {"type", 1}, {"tone", 14000}}},
                   {"Parallel grit", {{"drive", 24}, {"type", 2}, {"mix", 30}}}, {"Rap aggression", {{"drive", 18}, {"type", 1}, {"mix", 60}, {"tone", 12000}}}}));
    v.push_back(E("builtin:lofi", "Lo-fi", "Fx|Distortion", "Telephone, radio, megaphone and 8-bit voices",
                  "Low cut and High cut set the bandwidth; Bits and Rate crush it. 16 bits and 48 kHz are off.", false,
                  {P("lowcut", "Low cut", "Hz", 20, 2000, 20, 0, true, "Bandwidth"), P("highcut", "High cut", "Hz", 1000, 20000, 20000, 0, true, "Bandwidth"),
                   P("drive", "Drive", "dB", 0, 24, 0, 0.1f, false, "Crush"), P("bits", "Bits", "", 2, 16, 16, 1, false, "Crush"),
                   P("rate", "Rate", "Hz", 1000, 48000, 48000, 0, true, "Crush"), P("noise", "Hiss", "dB", -90, -20, -90, 0.5f, false, "Crush"), Mix(100)},
                  {{"Telephone", {{"lowcut", 300}, {"highcut", 3400}, {"drive", 6}}}, {"AM radio", {{"lowcut", 200}, {"highcut", 4500}, {"drive", 4}, {"noise", -52}}},
                   {"Walkie-talkie", {{"lowcut", 500}, {"highcut", 2800}, {"drive", 16}, {"rate", 11025}, {"noise", -45}}},
                   {"Megaphone", {{"lowcut", 600}, {"highcut", 4000}, {"drive", 20}}}, {"8-bit game", {{"bits", 6}, {"rate", 11025}}}}));
    // ---- modulation ----------------------------------------------------------------------------
    v.push_back(E("builtin:chorus", "Chorus", "Fx|Modulation", "Thickens a voice with slightly shifting copies",
                  "Keep Mix around 25 to 40 % for a voice; Width spreads it left and right.", false,
                  {P("rate", "Rate", "Hz", 0.05f, 5, 0.8f, 0, true, "Movement"), P("depth", "Depth", "ms", 0, 10, 3, 0.1f, false, "Movement"),
                   P("delay", "Delay", "ms", 5, 30, 12, 0.1f, false, "Movement"), P("width", "Width", "%", 0, 100, 100, 1, false, "Output"), Mix(35)},
                  {{"Subtle thickening", {{"depth", 2}, {"mix", 25}}}, {"Wide chorus", {{"rate", 0.6f}, {"depth", 4}, {"mix", 45}}},
                   {"Wobbly (80s)", {{"rate", 2.2f}, {"depth", 6}, {"mix", 50}}}}));
    v.push_back(E("builtin:flanger", "Flanger", "Fx|Modulation", "The jet-plane swoosh from a short, sweeping delay with feedback",
                  "Feedback sets how metallic it gets; negative feedback sounds hollower.", false,
                  {P("rate", "Rate", "Hz", 0.02f, 5, 0.25f, 0, true, "Movement"), P("depth", "Depth", "ms", 0, 5, 2, 0.05f, false, "Movement"),
                   P("delay", "Delay", "ms", 0.3f, 10, 1, 0, true, "Movement"), P("feedback", "Feedback", "%", -90, 90, 50, 1, false, "Movement"), Mix(50)},
                  {{"Classic jet", {}}, {"Slow sweep", {{"rate", 0.08f}, {"feedback", 70}}}, {"Metallic", {{"rate", 0.5f}, {"depth", 1}, {"feedback", -80}}}}));
    v.push_back(E("builtin:phaser", "Phaser", "Fx|Modulation", "Sweeping notches for a swirling, psychedelic voice",
                  "More stages makes deeper, more noticeable notches.", false,
                  {P("stages", "Stages", "", 0, 3, 1, 1, false, "Phaser", {"4", "6", "8", "12"}), P("rate", "Rate", "Hz", 0.02f, 5, 0.4f, 0, true, "Movement"),
                   P("depth", "Depth", "%", 0, 100, 70, 1, false, "Movement"), P("center", "Centre", "Hz", 200, 4000, 800, 0, true, "Phaser"),
                   P("feedback", "Feedback", "%", -90, 90, 30, 1, false, "Phaser"), Mix(100)},
                  {{"Gentle swirl", {{"stages", 0}, {"depth", 50}}}, {"Classic", {}}, {"Deep and slow", {{"stages", 3}, {"rate", 0.15f}, {"feedback", 60}}}}));
    v.push_back(E("builtin:tremolo", "Tremolo", "Fx|Modulation", "Pulses the volume, or bounces the voice left and right",
                  "Turn on Auto-pan to move side to side instead of up and down.", false,
                  {P("rate", "Rate", "Hz", 0.1f, 20, 5, 0, true, "Movement"), P("depth", "Depth", "%", 0, 100, 50, 1, false, "Movement"),
                   P("shape", "Shape", "", 0, 2, 0, 1, false, "Movement", {"Smooth", "Choppy", "Triangle"}), P("pan", "Auto-pan", "", 0, 1, 0, 1, false, "Movement", kOffOn)},
                  {{"Gentle pulse", {}}, {"Helicopter", {{"rate", 12}, {"depth", 90}, {"shape", 1}}}, {"Slow auto-pan", {{"rate", 0.5f}, {"depth", 80}, {"pan", 1}}}}));
    v.push_back(E("builtin:vibrato", "Vibrato", "Fx|Modulation", "Wobbles the pitch, from a gentle singer's vibrato to a seasick warble",
                  "Depth is in cents (100 cents is a semitone).", false,
                  {P("rate", "Rate", "Hz", 0.1f, 10, 5, 0, true, "Movement"), P("depth", "Depth", "cents", 0, 200, 30, 1, false, "Movement")},
                  {{"Singer", {{"rate", 5.5f}, {"depth", 25}}}, {"Warped tape", {{"rate", 0.8f}, {"depth", 40}}}, {"Seasick", {{"rate", 2}, {"depth", 120}}}}));
    v.push_back(E("builtin:ringmod", "Ring mod", "Fx|Modulation", "Multiplies your voice by a tone: robots, daleks and sci-fi radios",
                  "Low frequencies (30 to 150 Hz) sound robotic; higher ones sound alien and bell-like.", false,
                  {P("freq", "Frequency", "Hz", 20, 2000, 120, 0, true, "Carrier"), P("shape", "Shape", "", 0, 1, 0, 1, false, "Carrier", {"Sine", "Square"}), Mix(100)},
                  {{"Robot", {{"freq", 60}, {"shape", 1}, {"mix", 80}}}, {"Dalek", {{"freq", 30}, {"mix", 100}}}, {"Alien", {{"freq", 440}, {"mix", 70}}}}));
    // ---- space ---------------------------------------------------------------------------------
    v.push_back(E("builtin:doubler", "Doubler", "Fx|Spatial", "Sounds like two takes of you, spread left and right",
                  "Detune adds the tiny pitch and timing drift of a real second take.", false,
                  {P("delay", "Delay", "ms", 5, 40, 14, 0.1f, false, "Doubles"), P("detune", "Detune", "%", 0, 100, 50, 1, false, "Doubles"),
                   P("width", "Width", "%", 0, 100, 100, 1, false, "Output"), Mix(50)},
                  {{"Natural double", {}}, {"Tight", {{"delay", 8}, {"detune", 30}}}, {"Huge", {{"delay", 22}, {"detune", 80}, {"mix", 70}}}}));
    v.push_back(E("builtin:widener", "Widener", "Fx|Spatial", "Makes the voice wider in stereo",
                  "Haas delays one side a few milliseconds, which widens even a mono mic. Keep it under 20 ms.", false,
                  {P("haas", "Haas", "ms", 0, 30, 0, 0.1f, false, "Width"), P("width", "Width", "%", 0, 200, 100, 1, false, "Width")},
                  {{"Off", {}}, {"A little wider", {{"haas", 6}, {"width", 120}}}, {"Very wide", {{"haas", 15}, {"width", 160}}}}));
    v.push_back(E("builtin:delay", "Delay", "Fx|Delay", "Echoes, with filters on the repeats and ducking while you talk",
                  "Ducking keeps echoes quiet while you speak and lets them bloom in the pauses.", false,
                  {P("time", "Time", "ms", 1, 2000, 350, 0, true, "Echo"), P("feedback", "Feedback", "%", 0, 95, 35, 1, false, "Echo"),
                   P("pingpong", "Ping-pong", "", 0, 1, 0, 1, false, "Echo", kOffOn), P("lowcut", "Low cut", "Hz", 20, 2000, 200, 0, true, "Tone"),
                   P("highcut", "High cut", "Hz", 1000, 20000, 6000, 0, true, "Tone"), P("duck", "Ducking", "%", 0, 100, 0, 1, false, "Output"), Mix(25)},
                  {{"Slapback", {{"time", 110}, {"feedback", 10}, {"mix", 25}}}, {"Vocal echo", {{"time", 350}, {"feedback", 30}, {"duck", 60}}},
                   {"Ping-pong", {{"time", 300}, {"feedback", 45}, {"pingpong", 1}, {"mix", 30}}},
                   {"Big canyon", {{"time", 700}, {"feedback", 55}, {"highcut", 4000}, {"duck", 40}, {"mix", 30}}}}));
    v.push_back(E("builtin:reverb", "Reverb", "Fx|Reverb", "Puts your voice in a room, a plate or a hall",
                  "Pre-delay keeps words clear before the space blooms. Low cut stops the reverb getting muddy.", false,
                  {P("size", "Size", "%", 0, 100, 60, 1, false, "Space"), P("damp", "Damping", "%", 0, 100, 50, 1, false, "Space"),
                   P("predelay", "Pre-delay", "ms", 0, 200, 20, 1, false, "Space"), P("lowcut", "Low cut", "Hz", 20, 2000, 150, 0, true, "Tone"),
                   P("highcut", "High cut", "Hz", 1000, 20000, 8000, 0, true, "Tone"), P("width", "Width", "%", 0, 100, 100, 1, false, "Output"), Mix(20)},
                  {{"Small room", {{"size", 30}, {"damp", 60}, {"predelay", 5}, {"mix", 15}}}, {"Vocal plate", {{"size", 60}, {"damp", 35}, {"predelay", 25}, {"mix", 20}}},
                   {"Hall", {{"size", 85}, {"damp", 45}, {"predelay", 35}, {"mix", 25}}}, {"Cathedral", {{"size", 97}, {"damp", 30}, {"predelay", 60}, {"mix", 35}}}}));
    // ---- pitch and voice -----------------------------------------------------------------------
    v.push_back(E("builtin:pitch", "Pitch shifter", "Fx|Pitch Shift", "Moves your voice up or down: chipmunk, deep voice, monster",
                  "About 20 ms late. Longer grains sound smoother on low voices, shorter on fast talk.", false,
                  {P("semis", "Semitones", "st", -12, 12, 0, 1, false, "Pitch"), P("cents", "Fine", "cents", -100, 100, 0, 1, false, "Pitch"),
                   P("grain", "Grain", "ms", 20, 100, 40, 1, false, "Quality"), Mix(100)},
                  {{"Chipmunk", {{"semis", 7}}}, {"Deep voice", {{"semis", -4}}}, {"Monster", {{"semis", -12}, {"grain", 60}}}, {"Tiny", {{"semis", 12}, {"grain", 25}}}}));
    v.push_back(E("builtin:harmonizer", "Harmonizer", "Fx|Pitch Shift", "Adds harmony voices above or below you",
                  "Pan the two voices apart for a choir-like spread.", false,
                  {P("aint", "Interval", "", 0, 9, 6, 1, false, "Voice 1", kIntervals), P("alevel", "Level", "dB", -24, 0, -6, 0.5f, false, "Voice 1"),
                   P("apan", "Pan", "%", -100, 100, -50, 1, false, "Voice 1"), P("bint", "Interval", "", 0, 9, 8, 1, false, "Voice 2", kIntervals),
                   P("blevel", "Level", "dB", -24, 0, -9, 0.5f, false, "Voice 2"), P("bpan", "Pan", "%", -100, 100, 50, 1, false, "Voice 2"),
                   P("dry", "Your voice", "dB", -24, 0, 0, 0.5f, false, "Output")},
                  {{"Major (third and fifth)", {}}, {"Octaves", {{"aint", 1}, {"bint", 9}, {"alevel", -8}, {"blevel", -10}}},
                   {"Power fifth", {{"aint", 2}, {"bint", 8}, {"alevel", -6}, {"blevel", -6}}}, {"Minor feel", {{"aint", 5}, {"bint", 8}}}}));
    v.push_back(E("builtin:vocoder", "Vocoder", "Fx|Pitch Shift", "Your words played by a built-in synth: the classic robot voice",
                  "Pick the synth's note (and a chord). Hiss lets S and T sounds through so words stay clear.", false,
                  {P("note", "Note", "", 0, 35, 9, 1, false, "Synth", notes()), P("chord", "Chord", "", 0, 3, 0, 1, false, "Synth", {"Single note", "Major", "Minor", "Fifth"}),
                   P("release", "Release", "ms", 5, 300, 60, 0, true, "Voice"), P("hiss", "Hiss", "%", 0, 100, 30, 1, false, "Voice"), Mix(100)},
                  {{"Robot (A2)", {}}, {"Robot choir (major)", {{"chord", 1}, {"note", 12}}}, {"Dark minor", {{"chord", 2}, {"note", 2}}}, {"Daft", {{"note", 16}, {"chord", 3}, {"release", 30}}}}));
    v.push_back(E("builtin:pitchcorrect", "Pitch correction", "Fx|Pitch Shift", "Pulls your singing to the nearest note, from gentle tuning to the hard robotic effect",
                  "Speed 0 ms gives the famous hard-tuned sound; 50 to 150 ms sounds natural. Set the song's key and scale.", false,
                  {P("key", "Key", "", 0, 11, 0, 1, false, "Scale", kKeys), P("scale", "Scale", "", 0, 3, 0, 1, false, "Scale", {"Chromatic", "Major", "Minor", "Pentatonic"}),
                   P("speed", "Speed", "ms", 0, 500, 40, 1, false, "Correction"), P("amount", "Amount", "%", 0, 100, 100, 1, false, "Correction"), Mix(100)},
                  {{"Natural", {{"speed", 80}}}, {"Hard tune (robotic)", {{"speed", 0}}}, {"Gentle", {{"speed", 150}, {"amount", 70}}}}));
    // ---- voice changer --------------------------------------------------------------------------
    v.push_back(E("builtin:voicefx", "Voice changer", "Fx|Voice changer", "Robot, chipmunk, monster, radio and more, switched instantly (Voice FX)",
                  "Pick voices from the Voice FX button at the top, or put them on Stream Deck keys. Off passes your voice through untouched.", false,
                  {P("voice", "Voice", "", 0, float(voices().size() - 1), 0, 1, false, "Voice", voiceNames()), Mix(100), P("output", "Output", "dB", -12, 12, 0, 0.1f, false, "Output")},
                  {{"Off", {}}, {"Robot", {{"voice", 1}}}, {"Chipmunk", {{"voice", 2}}}, {"Monster", {{"voice", 5}}}, {"Telephone", {{"voice", 9}}}, {"Cathedral", {{"voice", 14}}}}));
    // ---- utility -------------------------------------------------------------------------------
    v.push_back(E("builtin:hum", "Hum remover", "Fx|Restoration", "Removes mains hum and its buzz (50 or 60 Hz and harmonics)",
                  "The US and Canada use 60 Hz; most of the world uses 50 Hz. Add harmonics until the buzz is gone.", false,
                  {P("base", "Mains", "", 0, 1, 1, 1, false, "Hum", {"50 Hz", "60 Hz"}), P("harmonics", "Harmonics", "", 1, 8, 4, 1, false, "Hum"),
                   P("q", "Narrowness", "", 2, 100, 20, 0, true, "Hum")},
                  {{"60 Hz hum", {}}, {"60 Hz buzz", {{"harmonics", 8}}}, {"50 Hz hum", {{"base", 0}}}, {"50 Hz buzz", {{"base", 0}, {"harmonics", 8}}}}));
    v.push_back(E("builtin:utility", "Utility", "Fx|Tools", "Gain, pan, stereo width, mono and polarity in one place",
                  "Use Mono and Invert to fix a mic wired to only one side or out of phase.", false,
                  {P("gain", "Gain", "dB", -24, 24, 0, 0.1f, false, "Level"), P("pan", "Pan", "%", -100, 100, 0, 1, false, "Level"),
                   P("width", "Width", "%", 0, 200, 100, 1, false, "Stereo"), P("mono", "Mono", "", 0, 1, 0, 1, false, "Stereo", kOffOn),
                   P("swap", "Swap sides", "", 0, 1, 0, 1, false, "Stereo", kOffOn), P("invl", "Invert left", "", 0, 1, 0, 1, false, "Polarity", kOffOn),
                   P("invr", "Invert right", "", 0, 1, 0, 1, false, "Polarity", kOffOn)},
                  {{"Neutral", {}}, {"Mono", {{"mono", 1}}}, {"+6 dB", {{"gain", 6}}}}));
    return v;
}

// =============================================================================================
// processors: one small adapter per effect, no allocation on the audio thread
// =============================================================================================
struct Vals {
    const EffectSpec& spec;
    const std::vector<float>& vals;
    float operator()(const char* id) const { return vals[size_t(spec.index(id))]; }
    bool on(const char* id) const { return (*this)(id) > 0.5f; }
    int choice(const char* id) const { return int(std::lround((*this)(id))); }
};

template <class D>
class Proc final : public BuiltinProcessor {
public:
    using Apply = void (*)(D&, const Vals&);
    using Reduction = double (*)(const D&);
    Proc(const EffectSpec& s, Apply a, Reduction r = nullptr, int latency = 0) : BuiltinProcessor(s), applyFn(a), redFn(r) { setLatencySamples(latency); }

protected:
    void prepare(double fs) override { d.prepare(fs); }
    void apply(const std::vector<float>& vals) override { applyFn(d, Vals{spec, vals}); }
    void process(float* L, float* R, int n) override { d.process(L, R, n); }
    double reductionDb() const override { return redFn ? redFn(d) : 0.0; }

private:
    D d;
    Apply applyFn;
    Reduction redFn;
};

/** Effects that need more than one DSP block. */
struct HarmonizerDsp {
    dsp::PitchShifter sh[2];
    double gA = 0, gB = 0, dry = 1, panA = 0, panB = 0;
    bool onA = false, onB = false;
    void prepare(double fs) { for (auto& s : sh) { s.prepare(fs, 60); s.setGrainMs(40); } }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            const float m = 0.5f * (L[i] + R[i]);
            const double a = onA ? sh[0].tick(m) * gA : 0, b = onB ? sh[1].tick(m) * gB : 0;
            const auto pan = [](double x, double p, double& l, double& r) { const double t = (p + 1) * 0.25 * dsp::kPi; l += x * std::cos(t) * 1.41421356; r += x * std::sin(t) * 1.41421356; };
            double l = L[i] * dry, r = R[i] * dry;
            pan(a, panA, l, r);
            pan(b, panB, l, r);
            L[i] = float(l);
            R[i] = float(r);
        }
    }
};

struct PitchDsp {
    dsp::PitchShifter sh[2];
    double mix = 1;
    void prepare(double fs) { for (auto& s : sh) { s.prepare(fs, 110); s.setGrainMs(40); } }
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            const float l = sh[0].tick(L[i]), r = sh[1].tick(R[i]);
            L[i] = float(L[i] + (l - L[i]) * mix);
            R[i] = float(R[i] + (r - R[i]) * mix);
        }
    }
};

struct ToneDsp {
    std::array<dsp::EqBand, 4> b;
    float out = 1, cur = 1;
    void prepare(double fs) { for (auto& x : b) x.prepare(fs); cur = out; }
    void set(int i, dsp::FilterType t, double f, double g, double q) {
        dsp::EqBandParams p;
        p.on = std::abs(g) > 0.01;
        p.type = t;
        p.freq = f;
        p.gain = g;
        p.q = q;
        b[size_t(i)].setTarget(p);
    }
    void process(float* L, float* R, int n) {
        for (int s = 0; s < n; s += 32) {
            const int len = std::min(32, n - s);
            for (auto& x : b) { x.smooth(len); x.process(L + s, R + s, len); }
        }
        const float from = cur;
        cur = out;
        for (int i = 0; i < n; ++i) { const float g = from + (out - from) * float(i + 1) / float(n); L[i] *= g; R[i] *= g; }
    }
};

const EffectSpec& S(const char* id) { return *find(id); }

} // namespace

const std::vector<std::pair<std::string, std::string>>& voices() {
    static const std::vector<std::pair<std::string, std::string>> v{
        {"off", "Off"}, {"robot", "Robot"}, {"chipmunk", "Chipmunk"}, {"helium", "Helium"}, {"deep", "Deep voice"}, {"monster", "Monster"},
        {"demon", "Demon"}, {"alien", "Alien"}, {"dalek", "Dalek"}, {"telephone", "Telephone"}, {"radio", "AM radio"}, {"walkie", "Walkie-talkie"},
        {"megaphone", "Megaphone"}, {"cave", "Cave"}, {"cathedral", "Cathedral"}, {"echo", "Echo"}, {"underwater", "Underwater"}, {"drunk", "Drunk"},
        {"stadium", "Stadium announcer"}, {"autotune", "Hard auto-tune"}, {"choir", "Robot choir"}, {"ghost", "Ghost"}};
    static_assert(dsp::VoiceChanger::kVoices == 22, "voice list and VoiceChanger must match");
    return v;
}

const std::vector<EffectSpec>& vocalEffects() {
    static const std::vector<EffectSpec> all = build();
    return all;
}

std::unique_ptr<BuiltinProcessor> createVocal(const juce::String& id) {
    using namespace dsp;
    if (id == "builtin:expander")
        return std::make_unique<Proc<Expander>>(S("builtin:expander"), [](Expander& d, const Vals& v) { d.set({v("thresh"), v("ratio"), v("range"), v("attack"), v("release")}); },
                                                [](const Expander& d) { return d.reductionDb(); });
    if (id == "builtin:multiband")
        return std::make_unique<Proc<Multiband>>(S("builtin:multiband"), [](Multiband& d, const Vals& v) {
            MultibandParams p;
            p.xLow = v("xlow"); p.xHigh = v("xhigh"); p.attackMs = v("attack"); p.releaseMs = v("release");
            p.thresh = {v("lthresh"), v("mthresh"), v("hthresh")};
            p.ratio = {v("lratio"), v("mratio"), v("hratio")};
            p.gain = {v("lgain"), v("mgain"), v("hgain")};
            d.set(p);
        }, [](const Multiband& d) { return d.reductionDb(); });
    if (id == "builtin:autolevel")
        return std::make_unique<Proc<AutoLevel>>(S("builtin:autolevel"), [](AutoLevel& d, const Vals& v) { d.set({v("target"), v("speed"), v("boost"), v("cut"), v("floor")}); },
                                                 [](const AutoLevel& d) { return -d.gainDb(); });
    if (id == "builtin:deplosive")
        return std::make_unique<Proc<DePlosive>>(S("builtin:deplosive"), [](DePlosive& d, const Vals& v) { d.set({v("freq"), v("thresh"), v("range")}); },
                                                 [](const DePlosive& d) { return d.reductionDb(); });
    if (id == "builtin:dyneq")
        return std::make_unique<Proc<DynEq>>(S("builtin:dyneq"), [](DynEq& d, const Vals& v) { d.set({v("freq"), v("q"), v("thresh"), v("range"), v("attack"), v("release")}); },
                                             [](const DynEq& d) { return d.reductionDb(); });
    if (id == "builtin:tone")
        return std::make_unique<Proc<ToneDsp>>(S("builtin:tone"), [](ToneDsp& d, const Vals& v) {
            d.set(0, FilterType::LowShelf, 100, v("bass"), 0.707);
            d.set(1, FilterType::Bell, 250, v("warmth"), 0.8);
            d.set(2, FilterType::Bell, 3500, v("presence"), 0.8);
            d.set(3, FilterType::HighShelf, 10000, v("air"), 0.707);
            d.out = float(dbToLin(v("output")));
        });
    if (id == "builtin:exciter")
        return std::make_unique<Proc<Exciter>>(S("builtin:exciter"), [](Exciter& d, const Vals& v) { d.set({v("freq"), v("drive"), v("amount") / 100.0}); });
    if (id == "builtin:saturation")
        return std::make_unique<Proc<Saturation>>(S("builtin:saturation"), [](Saturation& d, const Vals& v) { d.set({v("drive"), v.choice("type"), v("tone"), v("mix") / 100.0, v("output")}); });
    if (id == "builtin:lofi")
        return std::make_unique<Proc<LoFi>>(S("builtin:lofi"), [](LoFi& d, const Vals& v) { d.set({v("lowcut"), v("highcut"), v("drive"), v("bits"), v("rate"), v("noise"), v("mix") / 100.0}); });
    if (id == "builtin:chorus")
        return std::make_unique<Proc<Chorus>>(S("builtin:chorus"), [](Chorus& d, const Vals& v) { d.set({v("rate"), v("depth"), v("delay"), v("mix") / 100.0, v("width") / 100.0, 0}); });
    if (id == "builtin:flanger")
        return std::make_unique<Proc<Flanger>>(S("builtin:flanger"), [](Flanger& d, const Vals& v) { d.set({v("rate"), v("depth"), v("delay"), v("feedback") / 100.0, v("mix") / 100.0}); });
    if (id == "builtin:phaser")
        return std::make_unique<Proc<Phaser>>(S("builtin:phaser"), [](Phaser& d, const Vals& v) {
            static const int st[4] = {4, 6, 8, 12};
            d.set({st[std::clamp(v.choice("stages"), 0, 3)], v("rate"), v("depth") / 100.0, v("center"), v("feedback") / 100.0, v("mix") / 100.0});
        });
    if (id == "builtin:tremolo")
        return std::make_unique<Proc<Tremolo>>(S("builtin:tremolo"), [](Tremolo& d, const Vals& v) { d.set({v("rate"), v("depth") / 100.0, v.choice("shape"), v.on("pan")}); });
    if (id == "builtin:vibrato")
        return std::make_unique<Proc<Vibrato>>(S("builtin:vibrato"), [](Vibrato& d, const Vals& v) { d.set({v("rate"), v("depth")}); });
    if (id == "builtin:ringmod")
        return std::make_unique<Proc<RingMod>>(S("builtin:ringmod"), [](RingMod& d, const Vals& v) { d.set({v("freq"), v("mix") / 100.0, v.choice("shape")}); });
    if (id == "builtin:doubler")
        return std::make_unique<Proc<Doubler>>(S("builtin:doubler"), [](Doubler& d, const Vals& v) { d.set({v("delay"), v("detune") / 100.0, v("width") / 100.0, v("mix") / 100.0}); });
    if (id == "builtin:widener")
        return std::make_unique<Proc<Widener>>(S("builtin:widener"), [](Widener& d, const Vals& v) { d.set({v("haas"), v("width") / 100.0}); });
    if (id == "builtin:delay")
        return std::make_unique<Proc<Delay>>(S("builtin:delay"), [](Delay& d, const Vals& v) {
            d.set({v("time"), v("feedback") / 100.0, v("mix") / 100.0, v("lowcut"), v("highcut"), v("duck") / 100.0, v.on("pingpong")});
        });
    if (id == "builtin:reverb")
        return std::make_unique<Proc<Reverb>>(S("builtin:reverb"), [](Reverb& d, const Vals& v) {
            d.set({v("size") / 100.0, v("damp") / 100.0, v("predelay"), v("lowcut"), v("highcut"), v("width") / 100.0, v("mix") / 100.0});
        });
    if (id == "builtin:pitch")
        return std::make_unique<Proc<PitchDsp>>(S("builtin:pitch"), [](PitchDsp& d, const Vals& v) {
            const double r = std::pow(2.0, (v("semis") + v("cents") / 100.0) / 12.0);
            for (auto& s : d.sh) { s.setRatio(r); s.setGrainMs(v("grain")); }
            d.mix = v("mix") / 100.0;
        }, nullptr, 960);
    if (id == "builtin:harmonizer")
        return std::make_unique<Proc<HarmonizerDsp>>(S("builtin:harmonizer"), [](HarmonizerDsp& d, const Vals& v) {
            const int a = std::clamp(v.choice("aint"), 0, 9), b = std::clamp(v.choice("bint"), 0, 9);
            d.onA = a != 0;
            d.onB = b != 0;
            d.sh[0].setRatio(std::pow(2.0, kIntervalSemis[a] / 12.0));
            d.sh[1].setRatio(std::pow(2.0, kIntervalSemis[b] / 12.0));
            d.gA = dbToLin(v("alevel"));
            d.gB = dbToLin(v("blevel"));
            d.panA = v("apan") / 100.0;
            d.panB = v("bpan") / 100.0;
            d.dry = dbToLin(v("dry"));
        });
    if (id == "builtin:vocoder")
        return std::make_unique<Proc<Vocoder>>(S("builtin:vocoder"), [](Vocoder& d, const Vals& v) {
            d.set({36 + std::clamp(v.choice("note"), 0, 35), v.choice("chord"), v("release"), v("hiss") / 100.0, v("mix") / 100.0}); // note 0 = C2 (MIDI 36)
        });
    if (id == "builtin:pitchcorrect")
        return std::make_unique<Proc<PitchCorrect>>(S("builtin:pitchcorrect"), [](PitchCorrect& d, const Vals& v) {
            d.set({v.choice("key"), v.choice("scale"), v("speed"), v("amount") / 100.0, v("mix") / 100.0});
        }, nullptr, 720);
    if (id == "builtin:voicefx")
        return std::make_unique<Proc<VoiceChanger>>(S("builtin:voicefx"), [](VoiceChanger& d, const Vals& v) { d.set(v.choice("voice"), v("mix") / 100.0, v("output")); });
    if (id == "builtin:hum")
        return std::make_unique<Proc<HumRemover>>(S("builtin:hum"), [](HumRemover& d, const Vals& v) { d.set({v.choice("base"), v.choice("harmonics"), v("q")}); });
    if (id == "builtin:utility")
        return std::make_unique<Proc<Utility>>(S("builtin:utility"), [](Utility& d, const Vals& v) {
            d.set({v("gain"), v("pan") / 100.0, v("width") / 100.0, v.on("mono"), v.on("invl"), v.on("invr"), v.on("swap")});
        });
    return nullptr;
}

} // namespace jm::fx
