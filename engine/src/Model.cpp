#include "Model.h"

namespace jm {

using juce::String;
using juce::var;

int mixFromName(const String& s) {
    if (s == "monitor") return Monitor;
    if (s == "stream") return Stream;
    if (s == "both" || s == "all" || s.isEmpty()) return kAllMixes;
    return -1;
}

bool parseInputs(const String& s, int& first, int& count) {
    // "" = all channels mixed; "3" = hardware channel 3; "3-4" = channels 3 and 4 as a stereo pair
    first = -1;
    count = 2;
    if (s.isEmpty()) return true;
    const int a = s.upToFirstOccurrenceOf("-", false, false).getIntValue();
    const int b = s.contains("-") ? s.fromFirstOccurrenceOf("-", false, false).getIntValue() : a;
    if (a < 1 || a > 32 || (b != a && b != a + 1) || !s.containsOnly("0123456789-")) return false;
    first = a - 1;
    count = b == a ? 1 : 2;
    return true;
}

bool ChannelModel::muted(int mixCount) const {
    for (int m = 0; m < mixCount && m < kMaxMixes; ++m)
        if (!mix[m].mute) return false;
    return true;
}

int Model::mixIndex(const String& s) const {
    const int basic = mixFromName(s);
    if (basic >= 0) return basic;
    for (int m = 2; m < mixCount; ++m)
        if (mixes[m].id == s || mixes[m].name.equalsIgnoreCase(s)) return m;
    return -1;
}

juce::StringArray Model::mixIds() const {
    juce::StringArray ids;
    for (int m = 0; m < mixCount; ++m) ids.add(mixes[m].id);
    return ids;
}

juce::StringArray Model::allOutputs() const {
    juce::StringArray out;
    if (monitor.isNotEmpty()) out.add(monitor);
    if (stream.isNotEmpty()) out.addIfNotAlreadyThere(stream);
    for (int m = 0; m < mixCount; ++m)
        for (auto& d : mixes[m].outputs) out.addIfNotAlreadyThere(d);
    return out;
}

String kindName(Kind k) {
    switch (k) {
        case Kind::Input: return "input";
        case Kind::Loopback: return "loopback";
        case Kind::Apps: return "apps";
        case Kind::System: return "system";
    }
    return "apps";
}

bool kindFromName(const String& s, Kind& out) {
    if (s == "input") out = Kind::Input;
    else if (s == "loopback") out = Kind::Loopback;
    else if (s == "apps") out = Kind::Apps;
    else if (s == "system") out = Kind::System;
    else return false;
    return true;
}

float clampDb(float db) {
    if (!std::isfinite(db)) return 0.0f;
    return juce::jlimit(limits::minDb, limits::maxDb, std::round(db * 2.0f) / 2.0f);
}

String cleanName(const String& s) {
    String out;
    for (auto c : s.trim()) {
        if (juce::CharacterFunctions::isLetterOrDigit(c) || String(" -_.'&()+!#/").containsChar(c)) out += c;
    }
    return out.trim().substring(0, limits::maxName);
}

String cleanExe(const String& s) {
    const String e = s.trim().toLowerCase();
    if (e.length() < 5 || e.length() > 100 || !e.endsWith(".exe")) return {};
    // Any file name Windows allows (games use all sorts: apostrophes, &, brackets), but never a path.
    for (auto c : e)
        if (c < 32 || String("\\/:*?\"<>|").containsChar(c)) return {};
    return e;
}

bool validSerialPort(const String& s) {
    return s.length() >= 4 && s.length() <= 6 && s.startsWith("COM") && s.substring(3).containsOnly("0123456789") && s.substring(3).getIntValue() >= 1 && s.substring(3).getIntValue() <= 256;
}
bool validBaud(int b) { return b == 9600 || b == 19200 || b == 38400 || b == 57600 || b == 115200 || b == 230400; }

bool validId(const String& s) {
    if (s.isEmpty() || s.length() > 24) return false;
    for (auto c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    return true;
}

bool validColor(const String& s) {
    return s.length() == 7 && s[0] == '#' && s.substring(1).containsOnly("0123456789abcdefABCDEF");
}

String newId(const String& prefix) {
    return prefix + "-" + String::toHexString(juce::Random::getSystemRandom().nextInt64()).substring(0, 8).toLowerCase();
}

static bool validDeviceId(const String& s) {
    // Endpoint ids look like {0.0.1.00000000}.{guid}; refuse anything odd rather than pass it to Windows.
    return s.length() <= 200 && s.containsOnly("{}.-0123456789abcdefABCDEF");
}

static bool validIcon(const String& s) {
    static const juce::StringArray icons{"mic", "app", "game", "music", "chat", "browser", "system", "video", "speaker", "fx", "headphones", "broadcast",
                                         "headset", "playlist", "vinyl", "movie", "tv", "radio", "wave", "guitar", "piano", "bell", "sparkles"};
    return icons.contains(s);
}

ChannelModel* Model::find(const String& id) {
    for (auto& c : channels)
        if (c.id == id) return &c;
    return nullptr;
}
const ChannelModel* Model::find(const String& id) const {
    for (auto& c : channels)
        if (c.id == id) return &c;
    return nullptr;
}
ChannelModel* Model::system() {
    for (auto& c : channels)
        if (c.kind == Kind::System) return &c;
    return nullptr;
}
String Model::channelForApp(const String& exe) const {
    String sys;
    for (auto& c : channels) {
        if (c.kind == Kind::Apps && c.apps.contains(exe)) return c.id;
        if (c.kind == Kind::System) sys = c.id;
    }
    return sys;
}

// ---- to/from var -----------------------------------------------------------------------------
static var levelVar(const Level& l) {
    auto* o = new juce::DynamicObject();
    o->setProperty("db", l.db);
    o->setProperty("mute", l.mute);
    return var(o);
}

static Level levelFrom(const var& v, Level def = {}) {
    Level l = def;
    if (v.hasProperty("db")) l.db = clampDb(float(double(v["db"])));
    if (v.hasProperty("mute")) l.mute = bool(v["mute"]);
    return l;
}

var toVar(const ChannelModel& c, bool withState, const juce::StringArray& mixIds) {
    auto* o = new juce::DynamicObject();
    o->setProperty("id", c.id);
    o->setProperty("name", c.name);
    o->setProperty("kind", kindName(c.kind));
    o->setProperty("device", c.device);
    o->setProperty("color", c.color);
    o->setProperty("icon", c.icon);
    o->setProperty("trim", c.trim);
    o->setProperty("invert", c.invert);
    static const char* modes[] = {"stereo", "mono", "left", "right"};
    o->setProperty("channels", modes[juce::jlimit(0, 3, c.chanMode)]);
    o->setProperty("inputs", c.inFirst < 0 ? String() : c.inCount == 1 ? String(c.inFirst + 1) : String(c.inFirst + 1) + "-" + String(c.inFirst + 2));
    juce::Array<var> apps;
    for (auto& a : c.apps) apps.add(a);
    o->setProperty("apps", apps);
    o->setProperty("monitor", levelVar(c.mix[Monitor]));
    o->setProperty("stream", levelVar(c.mix[Stream]));
    if (mixIds.size() > 2) { // extra mixes, keyed by mix id
        auto* lv = new juce::DynamicObject();
        for (int m = 2; m < mixIds.size() && m < kMaxMixes; ++m) lv->setProperty(juce::Identifier(mixIds[m]), levelVar(c.mix[m]));
        o->setProperty("levels", var(lv));
    }
    juce::Array<var> plugins;
    for (auto& p : c.plugins) {
        auto* po = new juce::DynamicObject();
        po->setProperty("uid", p.uid);
        po->setProperty("pluginId", p.pluginId);
        po->setProperty("name", p.name);
        po->setProperty("bypass", p.bypass);
        if (withState) po->setProperty("state", p.state);
        plugins.add(var(po));
    }
    o->setProperty("plugins", plugins);
    return var(o);
}

bool channelFromVar(const var& v, ChannelModel& c, const juce::StringArray& mixIds) {
    if (!v.isObject()) return false;
    c.id = v["id"].toString();
    if (!validId(c.id)) return false;
    if (!kindFromName(v["kind"].toString(), c.kind)) return false;
    c.name = cleanName(v["name"].toString());
    if (c.name.isEmpty()) c.name = "Channel";
    const String dev = v["device"].toString();
    c.device = validDeviceId(dev) ? dev : String();
    const String col = v["color"].toString();
    if (validColor(col)) c.color = col.toLowerCase();
    const String icon = v["icon"].toString();
    if (validIcon(icon)) c.icon = icon;
    if (v.hasProperty("trim")) c.trim = juce::jlimit(limits::minTrim, limits::maxTrim, std::round(float(double(v["trim"])) * 2.0f) / 2.0f);
    c.invert = bool(v["invert"]);
    {
        const String m = v["channels"].toString();
        c.chanMode = m == "mono" ? 1 : m == "left" ? 2 : m == "right" ? 3 : 0;
    }
    parseInputs(v["inputs"].toString(), c.inFirst, c.inCount);
    c.apps.clear();
    if (auto* arr = v["apps"].getArray())
        for (auto& a : *arr) {
            const String e = cleanExe(a.toString());
            if (e.isNotEmpty() && c.apps.size() < limits::maxApps) c.apps.addIfNotAlreadyThere(e);
        }
    c.mix[Monitor] = levelFrom(v["monitor"]);
    c.mix[Stream] = levelFrom(v["stream"]);
    for (int m = 2; m < kMaxMixes; ++m) c.mix[m] = c.mix[Stream]; // a mix this channel hasn't seen starts like Stream
    for (int m = 2; m < mixIds.size() && m < kMaxMixes; ++m)
        if (v["levels"].hasProperty(juce::Identifier(mixIds[m]))) c.mix[m] = levelFrom(v["levels"][juce::Identifier(mixIds[m])]);
    c.plugins.clear();
    if (auto* arr = v["plugins"].getArray())
        for (auto& p : *arr) {
            if (int(c.plugins.size()) >= limits::maxPlugins) break;
            PluginModel pm;
            pm.uid = p["uid"].toString();
            if (!validId(pm.uid)) pm.uid = newId("fx");
            pm.pluginId = p["pluginId"].toString().substring(0, 512);
            pm.name = cleanName(p["name"].toString());
            pm.bypass = bool(p["bypass"]);
            pm.state = p["state"].toString();
            if (pm.state.length() > 8 * 1024 * 1024) pm.state = {}; // refuse absurd blobs
            if (pm.pluginId.isNotEmpty()) c.plugins.push_back(std::move(pm));
        }
    return true;
}

var toVar(const MidiMap& mm) {
    auto* o = new juce::DynamicObject();
    o->setProperty("device", mm.device);
    static const char* const types[] = {"cc", "note", "usb", "usbmute", "axis", "button", "osc", "serial"};
    o->setProperty("type", types[juce::jlimit(0, 7, mm.type)]);
    if (mm.address.isNotEmpty()) o->setProperty("address", mm.address);
    o->setProperty("channel", mm.channel);
    o->setProperty("number", mm.number);
    o->setProperty("action", mm.action);
    o->setProperty("target", mm.target);
    o->setProperty("mix", mm.mix);
    return var(o);
}

bool midiMapFromVar(const var& v, MidiMap& mm) {
    if (!v.isObject()) return false;
    static const juce::StringArray actions{"level", "mute", "preset", "fx", "switch"};
    mm.device = v["device"].toString().substring(0, 64).removeCharacters("\r\n\t");
    const juce::String t = v["type"].toString();
    static const juce::StringArray types{"cc", "note", "usb", "usbmute", "axis", "button", "osc", "serial"};
    mm.type = juce::jmax(0, types.indexOf(t));
    mm.channel = juce::jlimit(1, 16, int(v["channel"]));
    mm.number = juce::jlimit(0, mm.type >= 2 ? 65535 : 127, int(v["number"])); // RODECaster/joystick ids go higher
    mm.address = {};
    if (mm.type == 6 || mm.type == 7) { // OSC address or serial name: a short, plain name
        mm.address = v["address"].toString();
        if (mm.address.isEmpty() || mm.address.length() > 128 || !mm.address.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-.")) return false;
    }
    mm.action = v["action"].toString();
    if (!actions.contains(mm.action)) return false;
    // target and mix can each be a comma-separated list: one control can move several channels in several mixes.
    juce::StringArray targets, mixes;
    targets.addTokens(v["target"].toString(), ",", "");
    mixes.addTokens(v["mix"].toString(), ",", "");
    targets.trim();
    targets.removeEmptyStrings();
    targets.removeDuplicates(false);
    mixes.trim();
    mixes.removeEmptyStrings();
    mixes.removeDuplicates(false);
    if (targets.size() > 16 || mixes.size() > 8) return false;
    for (auto& t : targets)
        if (t != "__master" && !validId(t)) return false;
    for (auto& x : mixes)
        if (x != "all" && x != "monitor" && x != "stream" && !validId(x)) return false;
    if (mixes.contains("all")) mixes = juce::StringArray("all");
    mm.target = targets.joinIntoString(",");
    mm.mix = mixes.joinIntoString(",");
    return true;
}

var toVar(const Model& m, bool withState) {
    auto* o = new juce::DynamicObject();
    o->setProperty("version", 1);
    o->setProperty("sink", m.sink);
    o->setProperty("monitorDevice", m.monitor);
    o->setProperty("streamDevice", m.stream);
    o->setProperty("monitor", levelVar(m.master[Monitor]));
    o->setProperty("stream", levelVar(m.master[Stream]));
    juce::Array<var> mixes;
    for (int k = 0; k < m.mixCount; ++k) {
        auto* mo = new juce::DynamicObject();
        mo->setProperty("id", m.mixes[k].id);
        mo->setProperty("name", m.mixes[k].name);
        mo->setProperty("icon", m.mixes[k].icon);
        juce::Array<var> outs;
        for (auto& d : m.mixes[k].outputs) outs.add(d);
        mo->setProperty("outputs", outs);
        mo->setProperty("level", levelVar(m.master[k]));
        mixes.add(var(mo));
    }
    o->setProperty("mixes", mixes);
    o->setProperty("monitorAlt", m.monitorAlt);
    o->setProperty("clipGuard", m.clipGuard);
    o->setProperty("latency", m.latency);
    o->setProperty("activePreset", m.activePreset);
    o->setProperty("setupDone", m.setupDone);
    o->setProperty("askNewApps", m.askNewApps);
    o->setProperty("oscPort", m.oscPort);
    o->setProperty("oscLan", m.oscLan);
    juce::Array<var> sp;
    for (auto& p : m.serialPorts) sp.add(p);
    o->setProperty("serialPorts", sp);
    o->setProperty("serialBaud", m.serialBaud);
    juce::Array<var> known;
    for (auto& a : m.knownApps) known.add(a);
    o->setProperty("knownApps", known);
    juce::Array<var> maps;
    for (auto& mm : m.midiMaps) maps.add(toVar(mm));
    o->setProperty("midiMaps", maps);
    juce::Array<var> folders;
    for (auto& f : m.pluginFolders) folders.add(f);
    o->setProperty("pluginFolders", folders);
    juce::Array<var> chans;
    const juce::StringArray ids = m.mixIds();
    for (auto& c : m.channels) chans.add(toVar(c, withState, ids));
    o->setProperty("channels", chans);
    return var(o);
}

static void initMixes(Model& m) {
    m.mixes[0].id = "monitor";
    m.mixes[0].name = "Me";
    m.mixes[0].icon = "headphones";
    m.mixes[1].id = "stream";
    m.mixes[1].name = "Stream";
    m.mixes[1].icon = "broadcast";
}

Model defaultModel() {
    Model m;
    initMixes(m);
    auto add = [&](const char* id, const char* name, Kind k, const char* color, const char* icon, juce::StringArray apps = {}) {
        ChannelModel c;
        c.id = id;
        c.name = name;
        c.kind = k;
        c.color = color;
        c.icon = icon;
        c.apps = apps;
        m.channels.push_back(c);
        return &m.channels.back();
    };
    auto* mic = add("mic", "Mic", Kind::Input, "#ff5c7a", "mic");
    mic->mix[Monitor].mute = true; // don't hear yourself unless you turn it on
    add("system", "System", Kind::System, "#7c5cff", "system");
    add("music", "Music", Kind::Apps, "#2ec4b6", "music", {"spotify.exe"});
    add("game", "Game", Kind::Apps, "#ffb020", "game");
    add("chat", "Chat", Kind::Apps, "#4d9fff", "chat", {"discord.exe"});
    add("browser", "Browser", Kind::Apps, "#e05cff", "browser", {"brave.exe", "chrome.exe", "msedge.exe", "firefox.exe"});
    return m;
}

Model modelFromVar(const var& v) {
    if (!v.isObject()) return defaultModel();
    Model m;
    initMixes(m);
    auto dev = [](const var& x) { const String s = x.toString(); return validDeviceId(s) ? s : String(); };
    m.sink = dev(v["sink"]);
    m.monitor = dev(v["monitorDevice"]);
    m.stream = dev(v["streamDevice"]);
    m.monitorAlt = dev(v["monitorAlt"]);
    m.master[Monitor] = levelFrom(v["monitor"]);
    m.master[Stream] = levelFrom(v["stream"]);
    if (auto* arr = v["mixes"].getArray()) {
        juce::StringArray used{m.sink, m.monitor, m.stream};
        for (int k = 0; k < arr->size() && k < kMaxMixes; ++k) {
            const var& mv = (*arr)[k];
            MixDef d;
            d.id = mv["id"].toString();
            if (k >= 2) {
                if (!validId(d.id) || !d.id.startsWith("mix-") || m.mixIndex(d.id) >= 0) continue;
                d.name = cleanName(mv["name"].toString());
                if (d.name.isEmpty() || m.mixIndex(d.name) >= 0) d.name = "Mix " + String(m.mixCount + 1);
                const String icon = mv["icon"].toString();
                if (validIcon(icon)) d.icon = icon;
            } else {
                d = m.mixes[k]; // the first two keep their ids, names and icons
            }
            if (auto* outs = mv["outputs"].getArray())
                for (auto& o : *outs) {
                    const String id = dev(o);
                    if (id.isNotEmpty() && !used.contains(id) && d.outputs.size() < kMaxOutputsPerMix) { d.outputs.add(id); used.add(id); }
                }
            if (k >= 2) {
                m.master[m.mixCount] = levelFrom(mv["level"]);
                m.mixes[m.mixCount++] = d;
            } else {
                m.mixes[k].outputs = d.outputs;
            }
        }
    }
    m.clipGuard = v.hasProperty("clipGuard") ? bool(v["clipGuard"]) : true;
    m.latency = juce::jlimit(0, 2, int(v["latency"]));
    m.activePreset = validId(v["activePreset"].toString()) ? v["activePreset"].toString() : String();
    m.setupDone = bool(v["setupDone"]);
    m.askNewApps = v.hasProperty("askNewApps") ? bool(v["askNewApps"]) : true;
    m.oscPort = int(v["oscPort"]);
    if (m.oscPort < 1024 || m.oscPort > 65535) m.oscPort = 0;
    m.oscLan = bool(v["oscLan"]);
    if (auto* arr = v["serialPorts"].getArray())
        for (auto& p : *arr)
            if (validSerialPort(p.toString()) && m.serialPorts.size() < 8) m.serialPorts.addIfNotAlreadyThere(p.toString());
    m.serialBaud = validBaud(int(v["serialBaud"])) ? int(v["serialBaud"]) : 115200;
    if (auto* arr = v["knownApps"].getArray())
        for (auto& a : *arr) {
            const String e = cleanExe(a.toString());
            if (e.isNotEmpty() && m.knownApps.size() < limits::maxKnownApps) m.knownApps.addIfNotAlreadyThere(e);
        }
    if (auto* arr = v["midiMaps"].getArray())
        for (auto& mv : *arr) {
            MidiMap mm;
            if (midiMapFromVar(mv, mm) && m.midiMaps.size() < 64) m.midiMaps.push_back(mm);
        }
    if (auto* arr = v["pluginFolders"].getArray())
        for (auto& f : *arr)
            if (juce::File::isAbsolutePath(f.toString()) && m.pluginFolders.size() < 16) m.pluginFolders.addIfNotAlreadyThere(f.toString());
    juce::StringArray seenApps;
    const juce::StringArray ids = m.mixIds();
    if (auto* arr = v["channels"].getArray())
        for (auto& cv : *arr) {
            ChannelModel c;
            if (!channelFromVar(cv, c, ids) || m.find(c.id) || int(m.channels.size()) >= limits::maxChannels) continue;
            if (c.kind == Kind::System && m.system()) continue; // only one
            for (int i = c.apps.size(); --i >= 0;) // an app belongs to one channel
                if (seenApps.contains(c.apps[i])) c.apps.remove(i);
                else seenApps.add(c.apps[i]);
            m.channels.push_back(std::move(c));
        }
    if (m.channels.empty()) return defaultModel();
    if (!m.system()) {
        ChannelModel s;
        s.id = "system";
        while (m.find(s.id)) s.id = newId("system");
        s.name = "System";
        s.kind = Kind::System;
        s.icon = "system";
        m.channels.push_back(s);
    }
    return m;
}

var toVar(const Preset& p, bool withState, const juce::StringArray& mixIds) {
    auto* o = new juce::DynamicObject();
    o->setProperty("id", p.id);
    o->setProperty("name", p.name);
    o->setProperty("monitor", levelVar(p.master[Monitor]));
    o->setProperty("stream", levelVar(p.master[Stream]));
    if (mixIds.size() > 2) {
        auto* lv = new juce::DynamicObject();
        for (int m = 2; m < mixIds.size() && m < kMaxMixes; ++m) lv->setProperty(juce::Identifier(mixIds[m]), levelVar(p.master[m]));
        o->setProperty("levels", var(lv));
    }
    juce::Array<var> chans;
    for (auto& c : p.channels) chans.add(toVar(c, withState, mixIds));
    o->setProperty("channels", chans);
    return var(o);
}

bool presetFromVar(const var& v, Preset& p, const juce::StringArray& mixIds) {
    if (!v.isObject() || !validId(v["id"].toString())) return false;
    p.id = v["id"].toString();
    p.name = cleanName(v["name"].toString());
    if (p.name.isEmpty()) return false;
    p.master[Monitor] = levelFrom(v["monitor"]);
    p.master[Stream] = levelFrom(v["stream"]);
    for (int m = 2; m < kMaxMixes; ++m) p.master[m] = {};
    for (int m = 2; m < mixIds.size() && m < kMaxMixes; ++m)
        if (v["levels"].hasProperty(juce::Identifier(mixIds[m]))) p.master[m] = levelFrom(v["levels"][juce::Identifier(mixIds[m])]);
    p.channels.clear();
    if (auto* arr = v["channels"].getArray())
        for (auto& cv : *arr) {
            ChannelModel c;
            if (channelFromVar(cv, c, mixIds) && int(p.channels.size()) < limits::maxChannels) p.channels.push_back(std::move(c));
        }
    return !p.channels.empty();
}

} // namespace jm
