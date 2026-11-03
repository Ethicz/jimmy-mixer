// Deliberately broken VST3 effects for the sandbox tests. Pass audio through untouched for ~1 second,
// then JM_FAULT_MODE 1 crashes the process and JM_FAULT_MODE 2 hangs forever inside processBlock.
#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdlib>
#include <thread>

class TestFault final : public juce::AudioProcessor {
public:
    TestFault() : AudioProcessor(BusesProperties().withInput("In", juce::AudioChannelSet::stereo()).withOutput("Out", juce::AudioChannelSet::stereo())) {}

    const juce::String getName() const override { return JM_FAULT_NAME; }
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        return l.getMainInputChannelSet() == l.getMainOutputChannelSet() && l.getMainInputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override {
        if (++blocks < 200) return;
#if JM_FAULT_MODE == 1
        std::abort();
#else
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
#endif
    }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

private:
    int blocks = 0;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestFault(); }
