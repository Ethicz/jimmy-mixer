#include "Builtins.h"

#include "Dsp.h"

#if JM_HAVE_RNNOISE
extern "C" {
#include <rnnoise.h>
}
#endif

namespace jm::fx {

using PV = std::vector<std::pair<std::string, float>>;
using dsp::FilterType;

namespace {

const std::vector<std::string> kTypes{"Bell", "Low shelf", "High shelf", "Low cut", "High cut", "Notch"};
const std::vector<std::string> kSlopes{"12 dB/oct", "24 dB/oct", "48 dB/oct"};
const std::vector<std::string> kOffOn{"Off", "On"};
constexpr int kBands = 8;

std::string b(int i, const char* what) { return "b" + std::to_string(i) + what; }

/** One EQ band for a preset. slope: 0 = 12, 1 = 24, 2 = 48 dB/oct. */
PV band(int i, FilterType t, float freq, float gain = 0, float q = 1, int slope = 1) {
    return {{b(i, "on"), 1}, {b(i, "type"), float(int(t))}, {b(i, "freq"), freq}, {b(i, "gain"), gain}, {b(i, "q"), q}, {b(i, "slope"), float(slope)}};
}
PV join(std::initializer_list<PV> parts) {
    PV out;
    for (auto& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

EffectSpec makeEq() {
    EffectSpec s{"builtin:eq", "EQ", "Fx|EQ", "8-band parametric EQ with a live analyzer", {}, {}};
    const FilterType types[kBands] = {FilterType::LowCut, FilterType::LowShelf, FilterType::Bell, FilterType::Bell,
                                      FilterType::Bell, FilterType::Bell, FilterType::HighShelf, FilterType::HighCut};
    const float freqs[kBands] = {80, 120, 300, 1000, 3000, 6000, 10000, 18000};
    for (int i = 1; i <= kBands; ++i) {
        const FilterType t = types[i - 1];
        const bool bell = t == FilterType::Bell;
        s.params.push_back({b(i, "on"), "Band " + std::to_string(i), "", 0, 1, 0, 1, false, kOffOn});
        s.params.push_back({b(i, "type"), "Type", "", 0, 5, float(int(t)), 1, false, kTypes});
        s.params.push_back({b(i, "freq"), "Frequency", "Hz", 20, 20000, freqs[i - 1], 0, true, {}});
        s.params.push_back({b(i, "gain"), "Gain", "dB", -24, 24, 0, 0.1f, false, {}});
        s.params.push_back({b(i, "q"), "Q", "", 0.1f, 18, bell ? 1.0f : 0.707f, 0, true, {}});
        s.params.push_back({b(i, "slope"), "Slope", "", 0, 2, 1, 1, false, kSlopes});
    }
    s.params.push_back({"output", "Output", "dB", -24, 24, 0, 0.1f, false, {}});

    // Starting points from common vocal / broadcast EQ guidance (see docs/EFFECTS.md). Tweak by ear.
    s.presets = {
        {"Flat", {}},
        {"Voice: clean and clear", join({band(1, FilterType::LowCut, 80, 0, 0.707f, 1), band(3, FilterType::Bell, 300, -3, 1),
                                          band(5, FilterType::Bell, 3000, 2.5f, 0.9f), band(7, FilterType::HighShelf, 10000, 2, 0.707f)})},
        {"Voice: warm broadcast", join({band(1, FilterType::LowCut, 70, 0, 0.707f, 0), band(2, FilterType::LowShelf, 150, 2, 0.707f),
                                         band(3, FilterType::Bell, 400, -2.5f, 1.2f), band(5, FilterType::Bell, 5000, 1.5f, 1)})},
        {"Voice: dynamic mic (PodMic, SM7B)", join({band(1, FilterType::LowCut, 80, 0, 0.707f, 1), band(3, FilterType::Bell, 250, -2, 1),
                                                     band(5, FilterType::Bell, 4000, 3, 0.8f), band(7, FilterType::HighShelf, 10000, 2.5f, 0.707f)})},
        {"Voice: tame harshness", join({band(1, FilterType::LowCut, 80, 0, 0.707f, 1), band(5, FilterType::Bell, 3500, -3, 2),
                                         band(6, FilterType::Bell, 7000, -2.5f, 3)})},
        {"Remove rumble", band(1, FilterType::LowCut, 100, 0, 0.707f, 1)},
        {"Phone / radio effect", join({band(1, FilterType::LowCut, 300, 0, 0.707f, 1), band(4, FilterType::Bell, 1500, 4, 1),
                                        band(8, FilterType::HighCut, 3400, 0, 0.707f, 1)})},
        {"Music: loudness smile", join({band(2, FilterType::LowShelf, 80, 3, 0.707f), band(4, FilterType::Bell, 2500, -1, 0.8f),
                                         band(7, FilterType::HighShelf, 10000, 2.5f, 0.707f)})},
        {"Game: hear footsteps", join({band(2, FilterType::LowShelf, 150, -4, 0.707f), band(5, FilterType::Bell, 2500, 4, 1),
                                        band(7, FilterType::HighShelf, 8000, 1, 0.707f)})},
        {"Chat: voices forward", join({band(1, FilterType::LowCut, 120, 0, 0.707f, 1), band(5, FilterType::Bell, 2500, 3, 1),
                                        band(8, FilterType::HighCut, 12000, 0, 0.707f, 0)})},
    };
    return s;
}

EffectSpec makeGate() {
    EffectSpec s{"builtin:gate", "Gate", "Fx|Dynamics", "Mutes background noise between words", {}, {}};
    s.params = {
        {"thresh", "Threshold", "dB", -80, 0, -45, 0.5f, false, {}},
        {"hyst", "Hysteresis", "dB", 0, 20, 6, 0.5f, false, {}},
        {"attack", "Attack", "ms", 0.1f, 50, 1, 0, true, {}},
        {"hold", "Hold", "ms", 0, 1000, 120, 1, false, {}},
        {"release", "Release", "ms", 5, 2000, 150, 0, true, {}},
        {"range", "Range", "dB", -80, 0, -40, 0.5f, false, {}},
        {"schpf", "Key filter", "Hz", 20, 500, 80, 0, true, {}},
    };
    auto g = [](float th, float hy, float at, float ho, float re, float ra, float sc) {
        return PV{{"thresh", th}, {"hyst", hy}, {"attack", at}, {"hold", ho}, {"release", re}, {"range", ra}, {"schpf", sc}};
    };
    s.presets = {
        {"Voice: gentle", g(-50, 6, 2, 150, 200, -15, 80)},
        {"Voice: home studio", g(-45, 6, 1, 120, 150, -40, 100)},
        {"Voice: noisy room", g(-38, 4, 1, 80, 120, -60, 150)},
        {"Keyboard and desk noise", g(-42, 8, 0.5f, 200, 250, -30, 200)},
        {"Hard gate (silence)", g(-40, 6, 0.5f, 50, 80, -80, 100)},
    };
    return s;
}

EffectSpec makeComp() {
    EffectSpec s{"builtin:comp", "Compressor", "Fx|Dynamics", "Evens out loud and quiet parts", {}, {}};
    s.params = {
        {"thresh", "Threshold", "dB", -60, 0, -24, 0.5f, false, {}},
        {"ratio", "Ratio", ":1", 1, 20, 4, 0, true, {}},
        {"knee", "Knee", "dB", 0, 24, 6, 0.5f, false, {}},
        {"attack", "Attack", "ms", 0.1f, 200, 5, 0, true, {}},
        {"release", "Release", "ms", 10, 2000, 100, 0, true, {}},
        {"makeup", "Make-up", "dB", -12, 24, 0, 0.1f, false, {}},
        {"auto", "Auto make-up", "", 0, 1, 1, 1, false, kOffOn},
        {"mix", "Mix", "%", 0, 100, 100, 1, false, {}},
        {"schpf", "Key filter", "Hz", 20, 500, 20, 0, true, {}},
    };
    auto c = [](float th, float ra, float kn, float at, float re, float au, float mk = 0, float mix = 100, float sc = 20) {
        return PV{{"thresh", th}, {"ratio", ra}, {"knee", kn}, {"attack", at}, {"release", re}, {"auto", au}, {"makeup", mk}, {"mix", mix}, {"schpf", sc}};
    };
    s.presets = {
        {"Voice: gentle leveler", c(-22, 2, 6, 10, 150, 1)},
        {"Voice: podcast", c(-24, 4, 6, 4, 100, 1, 0, 100, 80)},
        {"Voice: radio", c(-28, 6, 3, 2, 80, 1, 0, 100, 100)},
        {"Chat leveler", c(-30, 3, 10, 8, 300, 1)},
        {"Game: tame explosions", c(-20, 6, 6, 1, 250, 0)},
        {"Music: glue", c(-18, 2, 8, 30, 300, 1)},
        {"Parallel punch", c(-30, 8, 4, 1, 120, 1, 0, 40)},
    };
    return s;
}

EffectSpec makeLimiter() {
    EffectSpec s{"builtin:limiter", "Limiter", "Fx|Dynamics", "Stops peaks going over a ceiling (2 ms look-ahead)", {}, {}};
    s.params = {
        {"ceiling", "Ceiling", "dB", -12, 0, -1, 0.1f, false, {}},
        {"release", "Release", "ms", 1, 1000, 80, 0, true, {}},
        {"drive", "Drive", "dB", 0, 24, 0, 0.1f, false, {}},
    };
    auto l = [](float ce, float re, float dr) { return PV{{"ceiling", ce}, {"release", re}, {"drive", dr}}; };
    s.presets = {
        {"Streaming safe (-1 dB)", l(-1, 80, 0)},
        {"Loud material (-2 dB)", l(-2, 60, 0)},
        {"Louder voice", l(-1, 50, 6)},
        {"Gentle (slow release)", l(-1, 300, 0)},
        {"Protect your ears (-6 dB)", l(-6, 150, 0)},
    };
    return s;
}

EffectSpec makeDeEsser() {
    EffectSpec s{"builtin:deess", "De-esser", "Fx|Dynamics", "Softens harsh S and T sounds without dulling your voice", {}, {}};
    s.params = {
        {"freq", "Frequency", "Hz", 2000, 12000, 6000, 0, true, {}},
        {"thresh", "Threshold", "dB", -60, 0, -30, 0.5f, false, {}},
        {"range", "Max cut", "dB", 0, 20, 8, 0.5f, false, {}},
        {"mode", "Mode", "", 0, 1, 0, 1, false, {"Split (S range only)", "Wide (whole voice)"}},
        {"listen", "Listen to S sounds", "", 0, 1, 0, 1, false, kOffOn},
    };
    auto d = [](float fr, float th, float ra, float mo = 0) { return PV{{"freq", fr}, {"thresh", th}, {"range", ra}, {"mode", mo}}; };
    // Sibilance sits around 5-8 kHz for most men and 6-9 kHz for most women (see docs/EFFECTS.md).
    s.presets = {
        {"Voice: gentle", d(6000, -28, 5)},
        {"Voice: lower voice", d(5000, -30, 8)},
        {"Voice: higher voice", d(7500, -30, 8)},
        {"Bright mic (condenser)", d(6500, -34, 10)},
        {"Strong (very sharp S)", d(6000, -36, 14)},
    };
    return s;
}

#if JM_HAVE_RNNOISE
EffectSpec makeDenoise() {
    EffectSpec s{"builtin:denoise", "Noise removal", "Fx|Restoration", "Removes fans, keyboards and room noise from voice (RNNoise)", {}, {}};
    s.params = {
        {"amount", "Strength", "%", 0, 100, 100, 1, false, {}},
        {"vad", "Voice gate", "%", 0, 95, 0, 1, false, {}},
        {"output", "Output", "dB", -12, 12, 0, 0.1f, false, {}},
    };
    auto d = [](float amount, float vad) { return PV{{"amount", amount}, {"vad", vad}}; };
    s.presets = {
        {"Light (fan hum)", d(70, 0)},
        {"Normal", d(100, 0)},
        {"Strong (keyboard and room)", d(100, 50)},
        {"Very noisy room", d(100, 75)},
    };
    return s;
}
#endif

double clampValue(const ParamSpec& p, double x) {
    if (!std::isfinite(x)) return p.def;
    x = std::clamp(x, double(p.min), double(p.max));
    if (p.step > 0) x = p.min + std::round((x - p.min) / p.step) * p.step;
    return std::clamp(x, double(p.min), double(p.max));
}

} // namespace

int EffectSpec::index(const std::string& paramId) const {
    for (size_t i = 0; i < params.size(); ++i)
        if (params[i].id == paramId) return int(i);
    jassertfalse;
    return 0;
}

const std::vector<EffectSpec>& effects() {
    static const std::vector<EffectSpec> all = [] {
#if JM_HAVE_RNNOISE
        std::vector<EffectSpec> v{makeDenoise(), makeEq(), makeGate(), makeDeEsser(), makeComp(), makeLimiter()};
#else
        std::vector<EffectSpec> v{makeEq(), makeGate(), makeDeEsser(), makeComp(), makeLimiter()};
#endif
        for (auto& e : vocalEffects()) v.push_back(e);
        return v;
    }();
    return all;
}

const EffectSpec* find(const juce::String& pluginId) {
    for (auto& e : effects())
        if (pluginId == juce::String(e.id)) return &e;
    return nullptr;
}

juce::var sanitize(const EffectSpec& spec, const juce::var& in) {
    auto* o = new juce::DynamicObject();
    for (auto& p : spec.params) {
        const juce::Identifier key(p.id);
        const juce::var v = in.isObject() ? in.getProperty(key, {}) : juce::var();
        double x = p.def;
        if (v.isDouble() || v.isInt() || v.isInt64() || v.isBool()) x = double(v);
        o->setProperty(key, clampValue(p, x));
    }
    return juce::var(o);
}

juce::var defaults(const EffectSpec& spec) { return sanitize(spec, juce::var()); }

static juce::var presetVar(const EffectSpec& s, const PresetSpec& p) {
    auto* in = new juce::DynamicObject();
    for (auto& [k, v] : p.values) in->setProperty(juce::Identifier(k), v);
    auto* o = new juce::DynamicObject();
    o->setProperty("name", juce::String(p.name));
    o->setProperty("params", sanitize(s, juce::var(in)));
    return juce::var(o);
}

juce::var describe() {
    juce::Array<juce::var> arr;
    for (auto& e : effects()) {
        auto* o = new juce::DynamicObject();
        o->setProperty("id", juce::String(e.id));
        o->setProperty("name", juce::String(e.name));
        o->setProperty("blurb", juce::String(e.blurb));
        o->setProperty("hint", juce::String(e.hint));
        o->setProperty("reduction", e.reduction);
        o->setProperty("category", juce::String(e.category));
        juce::Array<juce::var> ps;
        for (auto& p : e.params) {
            auto* po = new juce::DynamicObject();
            po->setProperty("id", juce::String(p.id));
            po->setProperty("name", juce::String(p.name));
            po->setProperty("unit", juce::String(p.unit));
            po->setProperty("min", p.min);
            po->setProperty("max", p.max);
            po->setProperty("def", p.def);
            po->setProperty("step", p.step);
            po->setProperty("log", p.log);
            juce::Array<juce::var> ch;
            for (auto& c : p.choices) ch.add(juce::String(c));
            po->setProperty("choices", ch);
            if (!p.group.empty()) po->setProperty("group", juce::String(p.group));
            ps.add(juce::var(po));
        }
        o->setProperty("params", ps);
        juce::Array<juce::var> pr;
        for (auto& p : e.presets) pr.add(presetVar(e, p));
        o->setProperty("presets", pr);
        arr.add(juce::var(o));
    }
    return arr;
}

juce::Array<juce::var> pickerRows() {
    juce::Array<juce::var> arr;
    for (auto& e : effects()) {
        auto* o = new juce::DynamicObject();
        o->setProperty("id", juce::String(e.id));
        o->setProperty("name", juce::String(e.name));
        o->setProperty("vendor", "Jimmy Mixer");
        o->setProperty("category", juce::String(e.category));
        o->setProperty("file", "Built in");
        o->setProperty("builtin", true);
        arr.add(juce::var(o));
    }
    return arr;
}

// =============================================================================================
// Processors
// =============================================================================================
BuiltinProcessor::BuiltinProcessor(const EffectSpec& s)
    : juce::AudioPluginInstance(BusesProperties().withInput("In", juce::AudioChannelSet::stereo()).withOutput("Out", juce::AudioChannelSet::stereo())),
      spec(s), values(s.params.size()) {
    for (size_t i = 0; i < s.params.size(); ++i) values[i].store(s.params[i].def);
    snapshot.resize(s.params.size());
}

bool BuiltinProcessor::isBusesLayoutSupported(const BusesLayout& l) const {
    return l.getMainInputChannelSet() == juce::AudioChannelSet::stereo() && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void BuiltinProcessor::setParams(const juce::var& params) {
    const juce::var clean = sanitize(spec, params);
    for (size_t i = 0; i < spec.params.size(); ++i) values[i].store(float(double(clean[juce::Identifier(spec.params[i].id)])), std::memory_order_relaxed);
    version.fetch_add(1, std::memory_order_release);
}

juce::var BuiltinProcessor::getParams() const {
    auto* o = new juce::DynamicObject();
    for (size_t i = 0; i < spec.params.size(); ++i) o->setProperty(juce::Identifier(spec.params[i].id), values[i].load());
    return juce::var(o);
}

void BuiltinProcessor::getStateInformation(juce::MemoryBlock& mb) {
    const juce::String json = juce::JSON::toString(getParams(), true);
    mb.replaceAll(json.toRawUTF8(), json.getNumBytesAsUTF8());
}

void BuiltinProcessor::setStateInformation(const void* data, int size) {
    if (size <= 0 || size > 64 * 1024) return;
    setParams(juce::JSON::parse(juce::String::fromUTF8(static_cast<const char*>(data), size)));
}

void BuiltinProcessor::fillInPluginDescription(juce::PluginDescription& d) const {
    d.name = spec.name;
    d.descriptiveName = spec.blurb;
    d.pluginFormatName = "Builtin";
    d.category = spec.category;
    d.manufacturerName = "Jimmy Mixer";
    d.fileOrIdentifier = spec.id;
    d.numInputChannels = d.numOutputChannels = 2;
}

void BuiltinProcessor::prepareToPlay(double sr, int) {
    sampleRate = sr;
    applied = 0;
    prepare(sr);
}

static void maxInto(std::atomic<float>& a, float x) {
    float cur = a.load(std::memory_order_relaxed);
    while (x > cur && !a.compare_exchange_weak(cur, x, std::memory_order_relaxed)) {}
}

void BuiltinProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    if (buffer.getNumChannels() < 2) return;
    const uint32_t ver = version.load(std::memory_order_acquire);
    if (ver != applied) {
        for (size_t i = 0; i < snapshot.size(); ++i) snapshot[i] = values[i].load(std::memory_order_relaxed);
        apply(snapshot);
        applied = ver;
    }
    const int n = buffer.getNumSamples();
    float* L = buffer.getWritePointer(0);
    float* R = buffer.getWritePointer(1);
    const float in = std::max(buffer.getMagnitude(0, 0, n), buffer.getMagnitude(1, 0, n));
    process(L, R, n);
    if (auto* t = teleOut) {
        maxInto(t[tele::kIn], in);
        maxInto(t[tele::kOut], std::max(buffer.getMagnitude(0, 0, n), buffer.getMagnitude(1, 0, n)));
        maxInto(t[tele::kGr], float(reductionDb()));
        t[tele::kGate].store(float(gateGain()), std::memory_order_relaxed);
        t[tele::kLevel].store(float(detectorDb()), std::memory_order_relaxed);
    }
}

namespace {

class EqProcessor final : public BuiltinProcessor {
public:
    EqProcessor() : BuiltinProcessor(*find("builtin:eq")) {}
    bool hasSpectrum() const override { return true; }
    void computeSpectrum(float* out) override { analyzer.compute(sampleRate, out); }

protected:
    void prepare(double fs) override {
        for (auto& bd : bands) bd.prepare(fs);
        outGain = target;
    }
    void apply(const std::vector<float>& vals) override {
        static const int slopes[3] = {1, 2, 4};
        for (int i = 0; i < 8; ++i) {
            dsp::EqBandParams p;
            const std::string k = "b" + std::to_string(i + 1);
            p.on = v(vals, (k + "on").c_str()) > 0.5f;
            p.type = FilterType(int(v(vals, (k + "type").c_str())));
            p.freq = v(vals, (k + "freq").c_str());
            p.gain = v(vals, (k + "gain").c_str());
            p.q = v(vals, (k + "q").c_str());
            p.slope = slopes[std::clamp(int(v(vals, (k + "slope").c_str())), 0, 2)];
            bands[size_t(i)].setTarget(p);
        }
        target = float(dsp::dbToLin(v(vals, "output")));
    }
    void process(float* L, float* R, int n) override {
        analyzer.push(L, R, n);
        for (int start = 0; start < n; start += 32) {
            const int len = std::min(32, n - start);
            for (auto& bd : bands) {
                bd.smooth(len);
                bd.process(L + start, R + start, len);
            }
        }
        const float from = outGain;
        outGain = target;
        for (int i = 0; i < n; ++i) {
            const float g = from + (target - from) * float(i + 1) / float(n);
            L[i] *= g;
            R[i] *= g;
        }
    }

private:
    std::array<dsp::EqBand, 8> bands;
    dsp::Spectrum analyzer;
    float outGain = 1, target = 1;
};

class GateProcessor final : public BuiltinProcessor {
public:
    GateProcessor() : BuiltinProcessor(*find("builtin:gate")) {}

protected:
    void prepare(double fs) override { gate.prepare(fs); }
    void apply(const std::vector<float>& vals) override {
        dsp::GateParams p;
        p.threshDb = v(vals, "thresh");
        p.hystDb = v(vals, "hyst");
        p.attackMs = v(vals, "attack");
        p.holdMs = v(vals, "hold");
        p.releaseMs = v(vals, "release");
        p.rangeDb = v(vals, "range");
        p.scHz = v(vals, "schpf");
        gate.set(p);
    }
    void process(float* L, float* R, int n) override { gate.process(L, R, n); }
    double reductionDb() const override { return gate.reductionDb(); }
    double detectorDb() const override { return gate.detectorDb(); }
    double gateGain() const override { return gate.isOpen() ? 1.0 : 0.0; }

private:
    dsp::Gate gate;
};

class CompProcessor final : public BuiltinProcessor {
public:
    CompProcessor() : BuiltinProcessor(*find("builtin:comp")) {}

protected:
    void prepare(double fs) override { comp.prepare(fs); }
    void apply(const std::vector<float>& vals) override {
        dsp::CompParams p;
        p.threshDb = v(vals, "thresh");
        p.ratio = v(vals, "ratio");
        p.kneeDb = v(vals, "knee");
        p.attackMs = v(vals, "attack");
        p.releaseMs = v(vals, "release");
        p.makeupDb = v(vals, "makeup");
        p.autoMakeup = v(vals, "auto") > 0.5f;
        p.mix = v(vals, "mix") / 100.0;
        p.scHz = v(vals, "schpf");
        comp.set(p);
    }
    void process(float* L, float* R, int n) override { comp.process(L, R, n); }
    double reductionDb() const override { return comp.reductionDb(); }
    double detectorDb() const override { return comp.detectorDb(); }

private:
    dsp::Compressor comp;
};

class DeEsserProcessor final : public BuiltinProcessor {
public:
    DeEsserProcessor() : BuiltinProcessor(*find("builtin:deess")) {}

protected:
    void prepare(double fs) override { de.prepare(fs); }
    void apply(const std::vector<float>& vals) override {
        dsp::DeEsserParams p;
        p.freqHz = v(vals, "freq");
        p.threshDb = v(vals, "thresh");
        p.rangeDb = v(vals, "range");
        p.wide = v(vals, "mode") > 0.5f;
        p.listen = v(vals, "listen") > 0.5f;
        de.set(p);
    }
    void process(float* L, float* R, int n) override { de.process(L, R, n); }
    double reductionDb() const override { return de.reductionDb(); }
    double detectorDb() const override { return de.detectorDb(); }

private:
    dsp::DeEsser de;
};

class LimiterProcessor final : public BuiltinProcessor {
public:
    LimiterProcessor() : BuiltinProcessor(*find("builtin:limiter")) { setLatencySamples(lim.latency()); }

protected:
    void prepare(double fs) override { lim.prepare(fs); }
    void apply(const std::vector<float>& vals) override {
        dsp::LimiterParams p;
        p.ceilingDb = v(vals, "ceiling");
        p.releaseMs = v(vals, "release");
        p.driveDb = v(vals, "drive");
        lim.set(p);
    }
    void process(float* L, float* R, int n) override { lim.process(L, R, n); }
    double reductionDb() const override { return lim.reductionDb(); }

private:
    dsp::Limiter lim;
};

#if JM_HAVE_RNNOISE
/**
 * RNNoise (Xiph, BSD) works on 10 ms frames of 480 samples at 48 kHz and outputs each frame two frames
 * later (its window overlap plus one frame of look-ahead), so with our frame buffering the effect is
 * 30 ms late; that's reported as latency. Mono sources (L == R, like a mic) run one denoiser; true stereo
 * runs one per side. The voice gate uses RNNoise's own voice-activity estimate to pull non-voice down
 * a further 20 dB. Strength blends the cleaned signal with the (time-aligned) original.
 */
class DenoiseProcessor final : public BuiltinProcessor {
public:
    static constexpr int kN = 480, kDelay = 2 * kN, kLatency = kDelay + kN;
    DenoiseProcessor() : BuiltinProcessor(*find("builtin:denoise")) {
        st[0] = rnnoise_create(nullptr);
        st[1] = rnnoise_create(nullptr);
        setLatencySamples(kLatency);
    }
    ~DenoiseProcessor() override {
        for (auto* d : st)
            if (d) rnnoise_destroy(d);
    }

protected:
    void prepare(double fs) override {
        active = std::abs(fs - 48000.0) < 1 && st[0] && st[1];
        inPos = 0;
        outRead = 0;
        outFill = kN; // the first frame's worth of output is silence while the first frame fills
        for (auto& b : outQ) std::fill(b.begin(), b.end(), 0.0f);
        for (auto& b : dryQ) std::fill(b.begin(), b.end(), 0.0f);
        dryPos = 0;
        vadGain = 1;
        hold = 0;
    }
    void apply(const std::vector<float>& vals) override {
        amount = v(vals, "amount") / 100.0f;
        vadThresh = v(vals, "vad") / 100.0f;
        outGain = float(dsp::dbToLin(v(vals, "output")));
    }
    void process(float* L, float* R, int n) override {
        if (!active) return; // RNNoise is 48 kHz only; the engine always runs at 48 kHz
        for (int i = 0; i < n; ++i) {
            // dry path, delayed to line up with the denoised path
            const float dl = dryQ[0][size_t(dryPos)], dr = dryQ[1][size_t(dryPos)];
            dryQ[0][size_t(dryPos)] = L[i];
            dryQ[1][size_t(dryPos)] = R[i];
            dryPos = (dryPos + 1) % kLatency;

            inQ[0][size_t(inPos)] = L[i] * 32768.0f; // RNNoise works in 16-bit sample units
            inQ[1][size_t(inPos)] = R[i] * 32768.0f;
            if (++inPos == kN) {
                inPos = 0;
                runFrame();
            }
            const float wl = outQ[0][size_t(outRead)], wr = outQ[1][size_t(outRead)];
            outRead = (outRead + 1) % (2 * kN);
            // voice gate: fast open, 150 ms hold, ~120 ms release
            const float target = vadThresh <= 0 || frameVad >= vadThresh ? 1.0f : 0.1f;
            if (target >= vadGain) { vadGain += (target - vadGain) * 0.02f; hold = 7200; }
            else if (hold > 0) --hold;
            else vadGain += (target - vadGain) * 0.0004f;
            const float g = vadGain * outGain;
            L[i] = (dl + (wl - dl) * amount) * g;
            R[i] = (dr + (wr - dr) * amount) * g;
        }
    }
    double gateGain() const override { return frameVad; }
    double reductionDb() const override { return vadGain < 0.999f ? -20.0 * std::log10(std::max(1e-3f, vadGain)) : 0.0; }

private:
    void runFrame() {
        float* dst[2] = {&outQ[0][size_t(outFill % (2 * kN))], &outQ[1][size_t(outFill % (2 * kN))]};
        // outFill always lands on a frame boundary (0 or kN), so each frame is one contiguous run
        bool mono = true;
        for (int i = 0; i < kN && mono; ++i) mono = inQ[0][size_t(i)] == inQ[1][size_t(i)];
        float v0 = rnnoise_process_frame(st[0], dst[0], inQ[0].data());
        float v1 = v0;
        if (mono) std::copy(dst[0], dst[0] + kN, dst[1]);
        else v1 = rnnoise_process_frame(st[1], dst[1], inQ[1].data());
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < kN; ++i) dst[c][i] *= 1.0f / 32768.0f;
        frameVad = std::max(v0, v1);
        outFill = (outFill + kN) % (2 * kN);
    }

    DenoiseState* st[2] = {nullptr, nullptr};
    bool active = false;
    std::array<std::array<float, kN>, 2> inQ{};
    std::array<std::array<float, 2 * kN>, 2> outQ{};
    std::array<std::array<float, kLatency>, 2> dryQ{};
    int inPos = 0, outRead = 0, outFill = kN, dryPos = 0, hold = 0;
    float amount = 1, vadThresh = 0, outGain = 1, vadGain = 1, frameVad = 0;
};
#endif

} // namespace

std::unique_ptr<BuiltinProcessor> create(const juce::String& pluginId) {
#if JM_HAVE_RNNOISE
    if (pluginId == "builtin:denoise") return std::make_unique<DenoiseProcessor>();
#endif
    if (pluginId == "builtin:eq") return std::make_unique<EqProcessor>();
    if (pluginId == "builtin:gate") return std::make_unique<GateProcessor>();
    if (pluginId == "builtin:deess") return std::make_unique<DeEsserProcessor>();
    if (pluginId == "builtin:comp") return std::make_unique<CompProcessor>();
    if (pluginId == "builtin:limiter") return std::make_unique<LimiterProcessor>();
    return createVocal(pluginId);
}

} // namespace jm::fx
