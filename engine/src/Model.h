#pragma once
// The mixer's settings: what you see in the window, what gets saved, and what presets capture.
// Everything that comes in from outside (saved files, the UI, Stream Deck) passes through the
// validating fromVar() functions here, so the rest of the engine can trust these values.

#include <JuceHeader.h>

namespace jm {

enum MixId { Monitor = 0, Stream = 1, MixCount = 2 };
inline const char* mixName(int m) { return m == Monitor ? "monitor" : "stream"; }
int mixFromName(const juce::String& s); // -1 = unknown, 2 = both

namespace limits {
constexpr float minDb = -60.0f, maxDb = 12.0f;  // faders
constexpr float minTrim = -24.0f, maxTrim = 24.0f;
constexpr int maxChannels = 16, maxPlugins = 8, maxApps = 32, maxPresets = 64;
constexpr int maxName = 32;
constexpr int maxKnownApps = 1000;
} // namespace limits

/** Channel kinds:
 *  input    a recording device (mic, interface input, virtual cable output)
 *  loopback everything playing on some playback device
 *  apps     the apps you drag onto it (captured one by one, no driver needed)
 *  system   every app that isn't on another channel (there is always exactly one) */
enum class Kind { Input, Loopback, Apps, System };
juce::String kindName(Kind k);
bool kindFromName(const juce::String& s, Kind& out);

struct Level {
    float db = 0.0f;
    bool mute = false;
};

struct PluginModel {
    juce::String uid;      // our id for this slot
    juce::String pluginId; // JUCE identifier string of the plugin type
    juce::String name;
    bool bypass = false;
    juce::String state;    // base64 plugin state
};

struct ChannelModel {
    juce::String id, name;
    Kind kind = Kind::Apps;
    juce::String device;   // input/loopback: endpoint id
    juce::String color = "#7c5cff";
    juce::String icon = "app";
    juce::StringArray apps; // apps kind: lower-case exe names
    float trim = 0.0f;
    bool invert = false;  // flip polarity (phase)
    int chanMode = 0;     // 0 stereo, 1 mono (L+R), 2 left only, 3 right only (both feed both sides)
    Level mix[MixCount];
    std::vector<PluginModel> plugins;
};

struct Model {
    juce::String sink;    // playback device apps play into (silent, the engine captures from it)
    juce::String monitor; // what you hear (headphones / speakers)
    juce::String stream;  // where the stream mix goes (a virtual cable, picked as "mic" in OBS/Discord)
    Level master[MixCount];
    bool clipGuard = true;
    int latency = 1;      // 0 low, 1 normal, 2 safe
    std::vector<ChannelModel> channels;
    juce::StringArray pluginFolders;
    juce::String activePreset;
    bool setupDone = false;
    bool askNewApps = true;         // offer to route apps we haven't seen before
    juce::StringArray knownApps;    // apps already answered for (never asked about again)

    ChannelModel* find(const juce::String& id);
    const ChannelModel* find(const juce::String& id) const;
    ChannelModel* system();
    /** Which channel an app's audio goes to (its apps channel, or the system channel). */
    juce::String channelForApp(const juce::String& exe) const;
};

struct Preset {
    juce::String id, name;
    std::vector<ChannelModel> channels;
    Level master[MixCount];
};

// ---- conversion & validation ----------------------------------------------------------------
juce::var toVar(const Model& m, bool includePluginState);
Model modelFromVar(const juce::var& v); // always returns a usable model (defaults fill gaps)
juce::var toVar(const ChannelModel& c, bool includePluginState);
bool channelFromVar(const juce::var& v, ChannelModel& out);
juce::var toVar(const Preset& p, bool includePluginState);
bool presetFromVar(const juce::var& v, Preset& out);
Model defaultModel();

juce::String cleanName(const juce::String& s);      // letters, numbers, simple punctuation, trimmed
juce::String cleanExe(const juce::String& s);       // "Discord.exe" -> "discord.exe", "" if invalid
bool validId(const juce::String& s);                // [a-z0-9-]{1,24}
bool validColor(const juce::String& s);             // #rrggbb
juce::String newId(const juce::String& prefix);
float clampDb(float db);

} // namespace jm
