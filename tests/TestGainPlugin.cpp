// Minimal VST3 effect used only by the engine test: multiplies audio by its "gain" parameter (default 0.5).
#include <juce_audio_processors/juce_audio_processors.h>

class TestGain final : public juce::AudioProcessor {
public:
    TestGain()
        : AudioProcessor(BusesProperties().withInput("In", juce::AudioChannelSet::stereo()).withOutput("Out", juce::AudioChannelSet::stereo())),
          params(*this, nullptr, "P", {std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"gain", 1}, "Gain", 0.0f, 1.0f, 0.5f)}) {}

    const juce::String getName() const override { return "Test Gain"; }
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        const auto& in = l.getMainInputChannelSet();
        return in == l.getMainOutputChannelSet() && (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
    }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { b.applyGain(params.getRawParameterValue("gain")->load()); }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor(*this); }
    bool hasEditor() const override { return true; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& mb) override {
        if (auto x = params.copyState().createXml()) copyXmlToBinary(*x, mb);
    }
    void setStateInformation(const void* d, int n) override {
        if (auto x = getXmlFromBinary(d, n)) params.replaceState(juce::ValueTree::fromXml(*x));
    }
    juce::AudioProcessorValueTreeState params;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestGain(); }
