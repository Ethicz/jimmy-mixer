#pragma once
// VST3 hosting: finding plugins, loading them, saving/restoring their settings, and their windows.
// Plugins are only ever loaded inside sandbox host processes (see Sandbox.h), never in the mixer itself.
//
// Safety:
//  - plugins are only loaded from the system VST3 folder (admin-only to write) plus folders you add
//  - scanning happens in a separate copy of this program (--scan-plugin), so a broken plugin that
//    crashes while being inspected can't take the mixer down; it just gets skipped
//  - the mixer only ever loads plugins that a scan found; nothing loads from an arbitrary path

#include <JuceHeader.h>

#include "AudioCore.h"

namespace jm {

class PluginHost {
public:
    explicit PluginHost(juce::File dataDir);

    juce::KnownPluginList known;

    /** System VST3 folder + extra folders. */
    juce::FileSearchPath searchPath(const juce::StringArray& extra) const;

    /** Background scan of every .vst3 bundle; calls `done` on the message thread. */
    void scan(const juce::StringArray& extraFolders, std::function<void(int found, int failed)> done);
    bool isScanning() const { return scanning.load(); }
    juce::String scanProgress() const;

    /** Message thread of the sandbox host. Loads a plugin and sets it up for our format (48 kHz, stereo or mono). */
    static std::shared_ptr<PluginSlot> instantiate(juce::AudioPluginFormatManager& formats, const juce::PluginDescription& desc, juce::String& error);

    static juce::String saveState(juce::AudioPluginInstance& p);
    static void loadState(juce::AudioPluginInstance& p, const juce::String& base64);

    juce::var listVar() const;

    /** Child-process mode: inspect one bundle and print its plugin descriptions as XML. */
    static int runScanner(const juce::String& file);

private:
    void save();
    juce::File listFile;
    juce::AudioPluginFormatManager formats;
    std::atomic<bool> scanning{false};
    mutable juce::CriticalSection progressLock;
    juce::String progress;
    std::unique_ptr<juce::Thread> scanThread;
};

/** A plugin's own editor in a normal window. Closing it just hides it. */
class PluginWindow : public juce::DocumentWindow {
public:
    PluginWindow(juce::AudioPluginInstance& p, const juce::String& title);
    ~PluginWindow() override;
    void closeButtonPressed() override { setVisible(false); }
};

} // namespace jm
