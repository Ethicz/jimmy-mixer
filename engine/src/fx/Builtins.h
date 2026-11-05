#pragma once
// Jimmy Mixer's built-in effects: Noise removal, EQ, Gate, De-esser, Compressor, Limiter.
// Their plugin ids start with "builtin:". The engine uses the specs here to validate settings and offer
// presets; the effects host (sandbox process) creates the processors and runs them like any other plugin,
// so they slot into a chain next to VST3 effects.
//
// Settings are stored as a small JSON object of parameter id -> number (PluginModel::state holds that JSON).

#include <JuceHeader.h>

#include <atomic>
#include <string>
#include <vector>

namespace jm::fx {

struct ParamSpec {
    std::string id, name, unit;
    float min = 0, max = 1, def = 0, step = 0; // step 0 = continuous
    bool log = false;                          // drawn and dragged on a log scale (frequencies, Q, times)
    std::vector<std::string> choices;          // non-empty: value is an index into this list
    std::string group = {};                    // editor section ("" = the effect's main section)
};

struct PresetSpec {
    std::string name;
    std::vector<std::pair<std::string, float>> values; // anything not listed uses the default
};

struct EffectSpec {
    std::string id, name, category, blurb;
    std::vector<ParamSpec> params;
    std::vector<PresetSpec> presets;
    std::string hint = {};  // one line of how-to for the editor
    bool reduction = false; // the editor shows a gain-reduction meter
    int index(const std::string& paramId) const;
};

/** Voice FX voices: {id, name}; index = the voice changer's "voice" setting (0 = off). */
const std::vector<std::pair<std::string, std::string>>& voices();

/** The vocal effects library (Vocal.cpp). */
const std::vector<EffectSpec>& vocalEffects();
class BuiltinProcessor;
std::unique_ptr<BuiltinProcessor> createVocal(const juce::String& pluginId);

const std::vector<EffectSpec>& effects();
const EffectSpec* find(const juce::String& pluginId);
inline bool isBuiltin(const juce::String& pluginId) { return pluginId.startsWith("builtin:"); }

/** Clamp / snap every value, fill in defaults for anything missing. Unknown keys are dropped. */
juce::var sanitize(const EffectSpec& spec, const juce::var& params);
juce::var defaults(const EffectSpec& spec);
/** Everything the UI needs: specs, ranges, presets (with full parameter sets). */
juce::var describe();
/** Rows for the plugin picker, same shape as PluginHost::listVar(). */
juce::Array<juce::var> pickerRows();

// ---- telemetry: what the editors draw (peaks are max-held until read) -----------------------
namespace tele {
constexpr int kIn = 0, kOut = 1, kGr = 2, kGate = 3, kLevel = 4, kSpec = 8, kSize = 72;
}

/** Base for the built-in processors (lives in the effects host). */
class BuiltinProcessor : public juce::AudioPluginInstance {
public:
    explicit BuiltinProcessor(const EffectSpec& s);

    const EffectSpec& spec;
    void setParams(const juce::var& params); // message thread
    juce::var getParams() const;
    /** Where this slot's telemetry goes (shared memory row), set by the host while the audio thread is idle. */
    std::atomic<float>* teleOut = nullptr;
    virtual bool hasSpectrum() const { return false; }
    virtual void computeSpectrum(float* /*bands64*/) {}

    // ---- AudioProcessor ----
    const juce::String getName() const override { return spec.name; }
    void prepareToPlay(double sampleRate, int) override;
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override;
    bool isBusesLayoutSupported(const BusesLayout& l) const override;
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& mb) override;
    void setStateInformation(const void* data, int size) override;
    void fillInPluginDescription(juce::PluginDescription& d) const override;

protected:
    virtual void prepare(double fs) = 0;
    virtual void apply(const std::vector<float>& values) = 0; // audio thread, when settings changed
    virtual void process(float* L, float* R, int n) = 0;
    virtual double reductionDb() const { return 0; }
    virtual double detectorDb() const { return -120; }
    virtual double gateGain() const { return 1; }
    float v(const std::vector<float>& vals, const char* id) const { return vals[size_t(spec.index(id))]; }
    double sampleRate = 48000;

private:
    std::vector<std::atomic<float>> values;
    std::atomic<uint32_t> version{1};
    uint32_t applied = 0;
    std::vector<float> snapshot;
};

/** Effects host: make a built-in processor (null if the id is unknown). */
std::unique_ptr<BuiltinProcessor> create(const juce::String& pluginId);

} // namespace jm::fx
