#pragma once
// The mixer's settings: what you see in the window, what gets saved, and what presets capture.
// Everything that comes in from outside (saved files, the UI, Stream Deck) passes through the
// validating fromVar() functions here, so the rest of the engine can trust these values.

#include <JuceHeader.h>

namespace jm {

// Mixes: 0 is "Me" (what you hear; its device is the master clock), 1 is "Stream", and up to three more
// can be added (a Chat mix for Discord, a VOD mix without music...). Arrays are sized for the maximum;
// Model::mixCount says how many are in use.
enum MixId { Monitor = 0, Stream = 1 };
constexpr int kMaxMixes = 5;
constexpr int MixCount = kMaxMixes; // array size (only the first Model::mixCount slots are live)
constexpr int kAllMixes = 100;      // "all" / "both" in commands
constexpr int kMaxOutputsPerMix = 3;
inline const char* mixName(int m) { return m == Monitor ? "monitor" : "stream"; }
int mixFromName(const juce::String& s); // monitor/stream/both only; -1 = unknown. Prefer Model::mixIndex.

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
    int inFirst = -1;     // input devices with more than 2 channels: first hardware channel (0-based), -1 = all mixed
    int inCount = 2;      // 1 or 2 hardware channels from inFirst
    Level mix[MixCount];
    std::vector<PluginModel> plugins;
    bool muted(int mixCount) const; // muted in every live mix ("mute everywhere")
};

/** A mix beyond the first two (and the extra outputs of the first two). */
struct MixDef {
    juce::String id;          // "monitor", "stream", or mix-xxxxxxxx
    juce::String name;        // shown in the UI and on Stream Deck keys
    juce::String icon = "broadcast";
    juce::StringArray outputs; // mix 0/1: extra devices besides Model::monitor/stream; others: all devices
};

/** A hardware control (MIDI, e.g. a RØDECaster button or fader) bound to a mixer action. */
struct MidiMap {
    juce::String device;    // MIDI input name ("" = any)
    int type = 0;           // 0 CC, 1 note, 2 RODECaster USB fader, 3 its mute, 4 joystick axis, 5 joystick button, 6 OSC, 7 serial
    int channel = 1;        // 1-16
    int number = 0;         // CC or note number 0-127 (RODECaster USB: the channel's id on the device)
    juce::String address;   // OSC address or serial control name (types 6 and 7)
    juce::String action;    // level | mute | preset | fx | switch
    juce::String target;    // channel id ("__master" for a mix output), or preset id; a comma-separated list moves several
    juce::String mix;       // mix id, or "all" for every mix; a comma-separated list for several
};

struct Model {
    juce::String sink;    // playback device apps play into (silent, the engine captures from it)
    juce::String monitor; // what you hear (headphones / speakers)
    juce::String stream;  // where the stream mix goes (a virtual cable, picked as "mic" in OBS/Discord)
    Level master[MixCount];
    int mixCount = 2;
    MixDef mixes[kMaxMixes];
    juce::String monitorAlt; // second "Me" device for the output switch (headphones <-> speakers)
    bool clipGuard = true;
    int latency = 1;      // 0 low, 1 normal, 2 safe
    std::vector<ChannelModel> channels;
    juce::StringArray pluginFolders;
    juce::String activePreset;
    bool setupDone = false;
    bool askNewApps = true;         // offer to route apps we haven't seen before
    juce::StringArray knownApps;    // apps already answered for (never asked about again)
    std::vector<MidiMap> midiMaps;
    int oscPort = 0;                // 0: OSC off
    bool oscLan = false;            // also accept phones/tablets on the home network
    juce::StringArray serialPorts;  // COM ports to read controls from (only ever these)
    int serialBaud = 115200;

    ChannelModel* find(const juce::String& id);
    const ChannelModel* find(const juce::String& id) const;
    ChannelModel* system();
    /** Which channel an app's audio goes to (its apps channel, or the system channel). */
    juce::String channelForApp(const juce::String& exe) const;
    /** "monitor", "stream", a mix id, or "both"/"all"/"" (kAllMixes). -1 = unknown. */
    int mixIndex(const juce::String& s) const;
    juce::StringArray mixIds() const;
    /** Every output device in use by any mix (primary Me device included unless it's "default"). */
    juce::StringArray allOutputs() const;
};

struct Preset {
    juce::String id, name;
    std::vector<ChannelModel> channels;
    Level master[MixCount];
};

// ---- conversion & validation ----------------------------------------------------------------
juce::var toVar(const Model& m, bool includePluginState);
Model modelFromVar(const juce::var& v); // always returns a usable model (defaults fill gaps)
juce::var toVar(const ChannelModel& c, bool includePluginState, const juce::StringArray& mixIds = {});
bool channelFromVar(const juce::var& v, ChannelModel& out, const juce::StringArray& mixIds = {});
juce::var toVar(const Preset& p, bool includePluginState, const juce::StringArray& mixIds = {});
bool presetFromVar(const juce::var& v, Preset& out, const juce::StringArray& mixIds = {});
Model defaultModel();

bool midiMapFromVar(const juce::var& v, MidiMap& out);
bool parseInputs(const juce::String& s, int& first, int& count); // "", "3" or "3-4"
juce::var toVar(const MidiMap& m);
juce::String cleanName(const juce::String& s);      // letters, numbers, simple punctuation, trimmed
juce::String cleanExe(const juce::String& s);       // "Discord.exe" -> "discord.exe", "" if invalid
bool validId(const juce::String& s);                // [a-z0-9-]{1,24}
bool validSerialPort(const juce::String& s);        // COM1 - COM256
bool validBaud(int b);                              // the usual Arduino speeds
bool validColor(const juce::String& s);             // #rrggbb
juce::String newId(const juce::String& prefix);
float clampDb(float db);

} // namespace jm
