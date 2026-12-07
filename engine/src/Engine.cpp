#include "Engine.h"
#include "win/Cable.h"
#include "win/SysInput.h"
#include "win/ProcMem.h"
#include "BuildInfo.h"

#if JUCE_WINDOWS
#include <juce_gui_basics/detail/juce_WindowingHelpers.h> // createIconForFile (JUCE 8 internal, pinned version)
#endif

#include "fx/Builtins.h"

#include <chrono>
#include <set>
#include <unordered_map>

namespace jm {

using juce::String;
using juce::var;

namespace {

uint32_t nowMs() { return juce::Time::getMillisecondCounter(); }

var ok(var extra = {}) {
    auto* o = extra.getDynamicObject();
    if (!o) {
        o = new juce::DynamicObject();
        extra = var(o);
    }
    o->setProperty("ok", true);
    return extra;
}

var okLabel(const String& label) {
    auto* o = new juce::DynamicObject();
    o->setProperty("ok", true);
    o->setProperty("label", label);
    return var(o);
}

var fail(const String& msg) {
    auto* o = new juce::DynamicObject();
    o->setProperty("ok", false);
    o->setProperty("error", msg);
    return var(o);
}

String dbLabel(float db) { return (db > 0 ? "+" : "") + String(db, 1) + " dB"; }

std::wstring w(const String& s) { return win::widen(s.toStdString()); }
String s(const std::wstring& x) { return String(juce::CharPointer_UTF8(win::narrow(x).c_str())); }

/** Optional number field: true if present and finite. */
bool num(const var& r, const char* k, double& out) {
    if (!r.hasProperty(k)) return false;
    const var v = r[k];
    if (!(v.isDouble() || v.isInt() || v.isInt64() || v.isString())) return false;
    out = double(v);
    return std::isfinite(out);
}

bool flag(const var& r, const char* k, bool& out) {
    if (!r.hasProperty(k)) return false;
    const var v = r[k];
    if (v.isBool() || v.isInt()) {
        out = bool(v);
        return true;
    }
    const String t = v.toString();
    if (t == "on" || t == "true" || t == "1") return out = true, true;
    if (t == "off" || t == "false" || t == "0") return out = false, true;
    return false;
}

const juce::StringArray kPipeAllowed{"channel.level", "channel.mute", "master.level", "master.mute", "app.assign", "app.cycle",
                                     "plugin.bypass", "chain.bypass", "plugin.editor", "preset.apply", "window.show", "status", "monitor.switch", "deck.state",
                                     "voicefx.set"}; // Voice FX keys: switches a voice on the voice changer only
// What a deck key can do in the mixer (the built-in deck software): levels, mutes, presets, effects on/off, voices.
const juce::StringArray kDeckAllowed{"channel.level", "channel.mute", "master.level", "master.mute", "chain.bypass", "preset.apply",
                                     "monitor.switch", "voicefx.set", "lights.set", "obs.do",
                                     "cams.set", "cams.step", "cams.home", "cams.look.apply", "cams.pos.go", "cams.obsbot"};

} // namespace

// =============================================================================================
Engine::Engine() {
#if JUCE_WINDOWS
    dir = juce::File::getSpecialLocation(juce::File::windowsLocalAppData).getChildFile("JimmyMixer");
#else
    dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("JimmyMixer");
#endif
    dir.createDirectory();
    host = std::make_unique<PluginHost>(dir);
}

Engine::~Engine() {
    alive->store(false);
    shutdown();
}

void Engine::start() {
    load();
    loadPresets();
    watcher = std::make_unique<win::DeviceWatcher>([this] { devicesChanged = true; });
    duoHid = std::make_unique<win::DuoHid>([this](const std::string& dev, int kind, int node, int value) {
        std::lock_guard<std::mutex> l(midiIn.lock); // runs on the reader's thread
        if (midiIn.queue.size() < 1024) midiIn.queue.push_back({juce::String(dev), kind, 1, node, value});
    });
    duoHid->poll();
    controlSink = [this](const juce::String& dev, int type, int number, const juce::String& address, int value) {
        std::lock_guard<std::mutex> l(midiIn.lock); // OSC and serial call this from their own threads
        if (midiIn.queue.size() < 1024) midiIn.queue.push_back({dev, type, 1, number, value, address});
    };
    oscIn = std::make_unique<OscIn>(controlSink);
    serialIn = std::make_unique<SerialIn>(controlSink);
    // Game controllers start when a mapping uses one or the Hardware controls page listens (see the tick).
    applyControlSettings();
    deck::Host dh;
    dh.run = [this](const juce::var& r) { return command(r, Origin::Deck); };
    dh.state = [this] { return deckState(); };
    dh.emit = [this](const juce::String& ev, const juce::var& d) { if (emit) emit(ev, d); };
    dh.pickFile = [this](const juce::String& patterns, std::function<void(juce::String)> done) {
        if (chooser) return;
        const bool sound = patterns != "*";
        chooser = std::make_unique<juce::FileChooser>(sound ? "Pick a sound" : "Pick what this key opens",
                                                      juce::File::getSpecialLocation(sound ? juce::File::userMusicDirectory : juce::File::globalApplicationsDirectory), patterns);
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, done](const juce::FileChooser& fc) {
            const juce::File f = fc.getResult();
            juce::MessageManager::callAsync([this] { chooser.reset(); });
            if (f != juce::File()) done(f.getFullPathName());
        });
    };
    dh.mouse = [](const juce::String& w, int x, int y) { win::mouse(w, x, y); };
    dh.foreground = [] { return win::foregroundExe(); };
    dh.stat = [](const juce::String& w) { return w == "ram" ? win::ramPercent() : win::cpuPercent(); };
    dh.system = [](const juce::String& what, const juce::String& arg) {
        if (what == "close") return win::closeApp(arg);
        if (what == "lock") { win::lockPc(); return true; }
        if (what == "screens") { win::screensOff(); return true; }
        if (what == "outdev") return win::setDefaultDevice(w(arg));
        return false;
    };
    dh.http = [](const juce::String& method, const juce::String& url, const juce::String& body, const juce::String& type) {
        // Off the message thread; the answer isn't needed. Only http(s) addresses get this far.
        juce::Thread::launch([method, url, body, type] {
            juce::URL u(url);
            if (method != "GET") u = u.withPOSTData(body);
            const juce::String ct = type == "form" ? "application/x-www-form-urlencoded" : type == "text" ? "text/plain" : "application/json";
            auto opts = juce::URL::InputStreamOptions(method == "GET" ? juce::URL::ParameterHandling::inAddress : juce::URL::ParameterHandling::inPostData)
                            .withConnectionTimeoutMs(8000)
                            .withExtraHeaders(method == "GET" ? juce::String() : "Content-Type: " + ct)
                            .withHttpRequestCmd(method);
            if (auto in = u.createInputStream(opts)) in->readString(); // drain a little, then close
        });
    };
    dh.playSound = [this](const juce::File& f, float db, const juce::String& mix, bool loop) {
        auto snd = loadSound(f);
        if (!snd) return -1;
        float g[MixCount] = {};
        const float gain = juce::Decibels::decibelsToGain(db);
        const int m = model.mixIndex(mix);
        for (int i = 0; i < model.mixCount; ++i)
            g[i] = mix == "both" ? gain : (mix == "monitor" && i == 0) || (mix == "stream" && i == 1) || (m == i) ? gain : 0.0f;
        return core.playSound(std::move(snd), g, loop);
    };
    dh.stopSound = [this](int v) { core.stopSound(v); };
    dh.soundPlaying = [this](int v) { return core.soundPlaying(v); };
    dh.stopAllSounds = [this] { core.stopAllSounds(); };
    decks = std::make_unique<deck::DeckManager>(dir, std::move(dh));
    lightsMgr = std::make_unique<lights::LightManager>(dir, [this](const juce::String& ev, const juce::var& d) { if (emit) emit(ev, d); });
    obsMgr = std::make_unique<obs::ObsManager>(dir, [this](const juce::String& ev, const juce::var& d) { if (emit) emit(ev, d); });
    camsMgr = std::make_unique<cams::CamManager>(dir, [this](const juce::String& ev, const juce::var& d) { if (emit) emit(ev, d); });
    openOutputs();
    pollSessions();
    syncAll();
    started = true;
    startTimerHz(30);
    if (host->known.getNumTypes() == 0) host->scan(model.pluginFolders, [this](int, int) { changed(false); });
}

void Engine::shutdown() {
    voiceStopWorker(); // before anything the analysis uses can go away
    if (!started) return;
    started = false;
    stopTimer();
    decks.reset(); // lets go of the decks (they go back to their own logo)
    lightsMgr.reset();
    obsMgr.reset();
    camsMgr.reset();
    duoHid.reset(); // stops its reader before the queue it writes to goes away
    oscIn.reset();
    serialIn.reset();
    pads.reset();
    for (auto& in : midiInputs) in->stop();
    midiInputs.clear();
    midiOpenIds.clear();
    probe.reset();
    if (dirty) saveNow(); // while the effects hosts are still up, so their settings are saved
    closeOutputs();
    syncShares(true);                        // audio is stopped: let go of the mixes shared with OBS
    core.publish(std::make_unique<Graph>()); // audio is stopped, so the old graph is freed right away
    fx.clear();                              // ends the effects hosts
    sources.clear(); // joins capture threads
    watcher.reset();
}

uint32_t Engine::sourceTarget() const {
    static const uint32_t t[] = {720, 1200, 2400};
    return t[juce::jlimit(0, 2, model.latency)];
}

// ---- structure -------------------------------------------------------------------------------
void Engine::syncAll() {
    syncPlugins();
    syncSources();
    rebuildGraph();
    applyLevels();
}

void Engine::syncPlugins() {
    std::set<String> wantedUids, wantedChannels;
    for (auto& c : model.channels) {
        for (auto& p : c.plugins) wantedUids.insert(p.uid);
        if (c.plugins.empty()) continue;
        wantedChannels.insert(c.id);
        FxBox& box = fx[c.id];

        String sig;
        bool pending = false;
        for (auto& p : c.plugins) {
            sig << p.uid << '|' << p.pluginId << (quarantine.count(p.uid) ? "|q;" : ";");
            pending = pending || pendingState.count(p.uid) > 0;
        }
        if (box.chain && box.chain->crashed()) {
            if (sig == box.chain->signature && !pending) continue; // stays down until Reload
            box.chain.reset();                                     // the chain changed: start fresh
        }
        if (!box.chain) {
            String err;
            box.chain = sandbox::Chain::start(err);
            box.crashNoticed = false;
            box.culpritUid = {};
            if (!box.chain) {
                for (auto& p : c.plugins) slotErrors[p.uid] = err;
                continue;
            }
        }
        sandbox::Chain& chain = *box.chain;
        if (sig == chain.signature && !pending) continue;

        // Tell the host the whole chain; it keeps plugins it already has (same uid + plugin) as they are.
        juce::Array<var> slotsReq;
        std::map<String, String> localErr;
        for (auto& p : c.plugins) {
            auto* so = new juce::DynamicObject();
            so->setProperty("uid", p.uid);
            so->setProperty("pluginId", p.pluginId);
            const bool builtin = fx::isBuiltin(p.pluginId);
            auto desc = builtin ? nullptr : host->known.getTypeForIdentifierString(p.pluginId);
            if (builtin) {
                if (!fx::find(p.pluginId)) localErr[p.uid] = "Unknown built-in effect.";
            } else if (!desc) localErr[p.uid] = "That plugin isn't in the scanned list. Scan for plugins first.";
            else if (desc->isInstrument) localErr[p.uid] = desc->name + " is an instrument, not an effect.";
            else if (auto x = desc->createXml()) so->setProperty("desc", x->toString(juce::XmlElement::TextFormat().singleLine().withoutHeader()));
            if (desc && p.name.isEmpty()) p.name = cleanName(desc->name);
            if (quarantine.count(p.uid)) so->setProperty("skip", true);
            if (auto ps = pendingState.find(p.uid); ps != pendingState.end()) so->setProperty("state", ps->second);
            else if (!chain.loaded.count(p.uid + "|" + p.pluginId)) so->setProperty("state", p.state);
            slotsReq.add(var(so));
        }
        auto* req = new juce::DynamicObject();
        req->setProperty("cmd", "chain");
        req->setProperty("slots", slotsReq);
        const var res = chain.control(var(req), 30000);
        if (!bool(res["ok"])) {
            const String err = res["error"].toString();
            if (chain.isAlive()) chain.fail(); // alive but not answering: treat as hung
            for (auto& p : c.plugins) slotErrors[p.uid] = err;
            continue;
        }
        chain.signature = sig;
        chain.uids.clear();
        chain.loaded.clear();
        const juce::Array<var>* got = res["slots"].getArray();
        for (int i = 0; i < int(c.plugins.size()); ++i) {
            auto& p = c.plugins[size_t(i)];
            chain.uids.push_back(p.uid);
            const var si = got && i < got->size() ? (*got)[i] : var();
            if (auto ps = pendingState.find(p.uid); ps != pendingState.end()) p.state = ps->second;
            if (localErr.count(p.uid)) slotErrors[p.uid] = localErr[p.uid];
            else if (quarantine.count(p.uid)) slotErrors[p.uid] = "Switched off after it crashed. Turn it on to try it again.";
            else if (si["uid"].toString() == p.uid && bool(si["ok"])) {
                slotErrors.erase(p.uid);
                const double lat = double(si["latencyMs"]);
                slotInfo[p.uid] = {std::isfinite(lat) ? juce::jlimit(0.0, 10000.0, lat) : 0.0, bool(si["mono"])};
                chain.loaded.insert(p.uid + "|" + p.pluginId);
            } else {
                const String e = si["error"].toString().substring(0, 300);
                slotErrors[p.uid] = e.isNotEmpty() ? e : String("Couldn't load this plugin");
            }
        }
    }
    for (auto it = fx.begin(); it != fx.end();) it = wantedChannels.count(it->first) ? std::next(it) : fx.erase(it);
    for (auto it = slotErrors.begin(); it != slotErrors.end();) it = wantedUids.count(it->first) ? std::next(it) : slotErrors.erase(it);
    for (auto it = slotInfo.begin(); it != slotInfo.end();) it = wantedUids.count(it->first) ? std::next(it) : slotInfo.erase(it);
    for (auto it = quarantine.begin(); it != quarantine.end();) it = wantedUids.count(*it) ? std::next(it) : quarantine.erase(it);
    pendingState.clear();
}

void Engine::refreshStates() {
    for (auto& c : model.channels) {
        auto it = fx.find(c.id);
        if (it == fx.end() || !it->second.chain || !it->second.chain->isAlive()) continue;
        auto* q = new juce::DynamicObject();
        q->setProperty("cmd", "states");
        const var res = it->second.chain->control(var(q), 10000);
        const var st = res["states"];
        if (!bool(res["ok"]) || !st.isObject()) continue;
        for (auto& p : c.plugins) {
            if (p.uid.isEmpty()) continue;
            const var v = st.getProperty(juce::Identifier(p.uid), var());
            if (v.isString()) p.state = v.toString();
        }
    }
}

void Engine::emitFxMeters() {
    for (auto& [id, box] : fx)
        if (box.chain && !box.chain->crashed()) box.chain->setWantSpectrum(metersWanted && id == fxWatch);
    if (!metersWanted || fxWatch.isEmpty() || !emit) return;
    auto f = fx.find(fxWatch);
    const ChannelModel* c = model.find(fxWatch);
    if (f == fx.end() || !f->second.chain || f->second.chain->crashed() || !c) return;
    sandbox::Chain& chain = *f->second.chain;
    auto* slotsObj = new juce::DynamicObject();
    for (size_t i = 0; i < chain.uids.size(); ++i) {
        const PluginModel* pm = nullptr;
        for (auto& x : c->plugins)
            if (x.uid == chain.uids[i]) pm = &x;
        if (!pm || !fx::isBuiltin(pm->pluginId)) continue;
        float t[fx::tele::kSize];
        chain.readTelemetry(int(i), t);
        auto* so = new juce::DynamicObject();
        so->setProperty("in", t[fx::tele::kIn]);
        so->setProperty("out", t[fx::tele::kOut]);
        so->setProperty("gr", t[fx::tele::kGr]);
        so->setProperty("gate", t[fx::tele::kGate]);
        so->setProperty("level", t[fx::tele::kLevel]);
        if (pm->pluginId == "builtin:eq") {
            juce::Array<var> spec;
            for (int j = 0; j < 64; ++j) spec.add(std::round(t[fx::tele::kSpec + j] * 10.0f) / 10.0f);
            so->setProperty("spec", spec);
        }
        slotsObj->setProperty(juce::Identifier(pm->uid), var(so));
    }
    auto* o = new juce::DynamicObject();
    o->setProperty("channel", fxWatch);
    o->setProperty("slots", var(slotsObj));
    emit("fxMeters", var(o));
}

void Engine::checkFx() {
    for (auto& [id, box] : fx) {
        sandbox::Chain* ch = box.chain.get();
        if (!ch) continue;
        if (!ch->crashed() && ch->hung()) ch->fail();
        if (!ch->crashed()) ch->isAlive();
        if (ch->crashed() && !box.crashNoticed) {
            box.crashNoticed = true;
            const ChannelModel* c = model.find(id);
            if (!c) continue;
            const int k = ch->culprit();
            box.culpritUid = k >= 0 && k < int(ch->uids.size()) ? ch->uids[size_t(k)] : String();
            String culpritName;
            for (auto& p : c->plugins)
                if (p.uid == box.culpritUid) culpritName = p.name;
            for (auto& p : c->plugins)
                slotErrors[p.uid] = p.uid == box.culpritUid ? String("Crashed. Your audio kept playing without effects. Click Reload.")
                                    : culpritName.isNotEmpty() ? "Paused because " + culpritName + " crashed."
                                                               : String("The effects host stopped. Click Reload.");
            if (emit) {
                auto* o = new juce::DynamicObject();
                o->setProperty("channel", id);
                o->setProperty("channelName", c->name);
                o->setProperty("plugin", culpritName);
                emit("fxCrash", var(o));
            }
            stateQueued = true;
        }
        if (!ch->crashed() && ch->changeCounter() != ch->seenChanges) {
            ch->seenChanges = ch->changeCounter();
            dirty = true; // a plugin's settings changed: autosave picks up its new state
        }
    }
}

bool Engine::openStream(SourceEntry& e, const String& key) {
    Source* src = e.src.get();
    auto sink = [src](const float* f, uint32_t n, bool silent) {
        if (silent) src->ring.writeSilence(n);
        else src->ring.write(f, n);
    };
    const String d = e.descriptor;
    if (d.startsWith("in:")) {
        juce::StringArray parts;
        parts.addTokens(d.substring(3), "|", "");
        e.stream = win::CaptureStream::device(w(parts[0]), sink, parts.size() > 1 ? parts[1].getIntValue() : -1, parts.size() > 2 ? parts[2].getIntValue() : 2);
    }
    else if (d.startsWith("lb:")) e.stream = win::CaptureStream::loopback(w(d.substring(3)), sink);
    else if (d.startsWith("pid:")) e.stream = win::CaptureStream::process(uint32_t(d.substring(4).getLargeIntValue()), sink);
    juce::ignoreUnused(key);
    return e.stream != nullptr;
}

void Engine::syncSources() {
    std::map<String, std::pair<String, String>> wanted; // key -> (channel, descriptor)
    for (auto& c : model.channels) {
        if (c.device.isEmpty()) continue;
        if (c.kind == Kind::Input) wanted["ch:" + c.id] = {c.id, "in:" + c.device + "|" + String(c.inFirst) + "|" + String(c.inCount)};
        if (c.kind == Kind::Loopback) wanted["ch:" + c.id] = {c.id, "lb:" + c.device};
    }
    if (perAppSupported)
        for (auto& a : apps)
            if (a.channel.isNotEmpty()) wanted["pid:" + String(a.pid)] = {a.channel, "pid:" + String(a.pid)};

    for (auto it = sources.begin(); it != sources.end();) it = wanted.count(it->first) ? std::next(it) : sources.erase(it);

    for (auto& [key, cd] : wanted) {
        auto it = sources.find(key);
        if (it != sources.end() && it->second.descriptor == cd.second) {
            it->second.channel = cd.first;
            continue;
        }
        if (it != sources.end()) sources.erase(it);
        SourceEntry e;
        e.src = std::make_shared<Source>(key, sourceTarget());
        e.channel = cd.first;
        e.descriptor = cd.second;
        auto& ref = sources[key] = std::move(e);
        openStream(ref, key);
    }
}

void Engine::rebuildGraph() {
    auto g = std::make_unique<Graph>();
    std::set<String> ids;
    for (auto& c : model.channels) {
        ids.insert(c.id);
        auto& rt = rts[c.id];
        if (!rt) rt = std::make_shared<ChannelRt>(c.id);
        Graph::Chan gc;
        gc.rt = rt.get();
        g->keepChannels.push_back(rt);
        for (auto& [key, e] : sources)
            if (e.channel == c.id) {
                gc.sources.push_back(e.src.get());
                g->keepSources.push_back(e.src);
            }
        if (auto it = fx.find(c.id); it != fx.end() && it->second.chain && !c.plugins.empty()) {
            gc.fx = it->second.chain.get();
            g->keepFx.push_back(it->second.chain);
        }
        g->channels.push_back(std::move(gc));
    }
    for (auto it = rts.begin(); it != rts.end();) it = ids.count(it->first) ? std::next(it) : rts.erase(it);
    core.publish(std::move(g));
}

void Engine::applyLevels() {
    for (auto& c : model.channels) {
        if (auto it = rts.find(c.id); it != rts.end()) {
            it->second->trim = juce::Decibels::decibelsToGain(c.trim);
            it->second->invert = c.invert;
            it->second->chanMode = c.chanMode;
            for (int m = 0; m < MixCount; ++m) it->second->gain[m] = m < model.mixCount ? dbToGain(c.mix[m].db, c.mix[m].mute) : 0.0f;
        }
        if (auto it = fx.find(c.id); it != fx.end() && it->second.chain) {
            uint32_t mask = 0;
            for (size_t i = 0; i < c.plugins.size() && i < 32; ++i)
                if (c.plugins[i].bypass || quarantine.count(c.plugins[i].uid)) mask |= 1u << i;
            it->second.chain->setBypassMask(mask);
        }
    }
    for (int m = 0; m < MixCount; ++m) core.setMaster(m, dbToGain(model.master[m].db, model.master[m].mute));
    core.setMixCount(model.mixCount);
    core.setClipGuard(model.clipGuard);
}

void Engine::closeOutputs() {
    for (auto& o : outs) o.stream.reset(); // stop the readers before the taps are handed out again
    outs.clear();
    core.releaseAllTaps();
    monitorOut.reset();
    stopNullClock();
}

void Engine::stopNullClock() {
    if (!nullClock) return;
    nullClockQuit = true;
    nullClock->join();
    nullClock.reset();
}

/** (Re)opens one mix output on its own: nothing else that is playing is touched. */
void Engine::openOneOutput(OutDev& o) {
    if (!(o.tap = core.claimTap(o.mix, sourceTarget()))) {
        o.error = "Too many outputs.";
        return;
    }
    OutputTap* tap = o.tap;
    static const uint32_t bufMs[] = {10, 20, 40};
    o.stream = win::RenderStream::open(w(o.id), [tap](float* out, uint32_t n) { tap->reader.pull(out, n); }, bufMs[juce::jlimit(0, 2, model.latency)]);
}

/** Brings Me back after its device failed, without touching the other outputs. */
void Engine::reopenMonitor() {
    const String mon = model.monitor.isNotEmpty() ? model.monitor : s(win::defaultDevice(false));
    if (mon.isEmpty() || mon == model.sink) return; // the null clock keeps running
    static const uint32_t bufMs[] = {10, 20, 40};
    stopNullClock(); // only one thing may drive the mixer at a time
    monitorDevUsed = mon;
    monitorErr = {};
    monitorOut = win::RenderStream::open(w(mon), [this](float* o, uint32_t n) { core.render(o, n); }, bufMs[juce::jlimit(0, 2, model.latency)]);
}

void Engine::startNullClock() {
    if (nullClock) return;
    nullClockQuit = false;
    nullClock = std::make_unique<std::thread>([this] {
        std::vector<float> buf(480 * 2);
        auto next = std::chrono::steady_clock::now();
        while (!nullClockQuit) {
            next += std::chrono::milliseconds(10);
            core.render(buf.data(), 480);
            std::this_thread::sleep_until(next);
        }
    });
}

void Engine::openOutputs() {
    health.switchedUntil = nowMs() + 2000; // the gap while devices reopen isn't a dropout
    closeOutputs();
    static const uint32_t bufMs[] = {10, 20, 40};
    const uint32_t ms = bufMs[juce::jlimit(0, 2, model.latency)];
    monitorErr = {};

    String mon = model.monitor.isNotEmpty() ? model.monitor : s(win::defaultDevice(false));
    if (mon.isNotEmpty() && mon == model.sink) {
        monitorErr = "Your Monitor output can't be the same device apps play into. Pick a different one.";
        mon = {};
    }
    monitorDevUsed = mon;
    if (mon.isNotEmpty()) monitorOut = win::RenderStream::open(w(mon), [this](float* o, uint32_t n) { core.render(o, n); }, ms);
    else {
        startNullClock(); // no headphones: keep the clock ticking so the stream mix still works
    }

    // Everything else: the Stream device, extra mixes, and extra devices for any mix. A device plays one
    // mix (Wave Link does the same), never the device apps play into, and never Me's main device.
    juce::StringArray used{mon};
    core.setMixCount(model.mixCount);
    auto add = [&](int mix, const String& id) {
        OutDev o;
        o.mix = mix;
        o.id = id;
        if (id == model.sink) o.error = "This is the device apps play into, so it can't be an output.";
        else if (used.contains(id)) o.error = "This device already plays another mix.";
        else {
            openOneOutput(o);
            if (o.stream) used.add(id);
        }
        outs.push_back(std::move(o));
    };
    for (int m = 0; m < model.mixCount; ++m) {
        if (m == Stream && model.stream.isNotEmpty()) add(m, model.stream);
        for (auto& id : model.mixes[m].outputs) add(m, id);
    }
    monitorRetryAt = 0;
    monitorBackoff = 3000;
}

void Engine::pollSessions() {
    std::vector<AppInfo> next;
    const uint32_t now = juce::Time::getMillisecondCounter();
    const bool scanOthers = now - lastElsewhere >= 3000; // other devices: every few seconds is plenty
    if (model.sink.isNotEmpty()) {
        const auto sessions = win::listSessions(w(model.sink));
        std::unordered_map<uint32_t, std::pair<uint32_t, String>> proc; // pid -> parent, exe
        for (auto& r : win::processTable()) proc[r.pid] = {r.parent, s(r.exe)};
        std::set<uint32_t> pids;
        for (auto& ss : sessions) pids.insert(ss.pid);
        for (auto& ss : sessions) {
            // Skip a session whose parent process also has one: capturing the parent's tree already includes it.
            bool covered = false;
            uint32_t p = ss.pid;
            juce::StringArray launchers;
            for (int depth = 0; depth < 8 && !covered; ++depth) {
                auto it = proc.find(p);
                if (it == proc.end() || it->second.first == 0 || it->second.first == p) break;
                p = it->second.first;
                covered = pids.count(p) > 0;
                auto up = proc.find(p);
                if (depth < 3 && up != proc.end()) { // a game's launcher (Steam, a game's own launcher), not Windows itself
                    const String e = cleanExe(up->second.second);
                    if (e.isNotEmpty() && e != "explorer.exe" && e != "services.exe" && e != "svchost.exe" && e != "wininit.exe") launchers.add(e);
                }
            }
            if (covered) continue;
            AppInfo a;
            a.pid = ss.pid;
            a.exe = cleanExe(s(ss.exe));
            if (a.exe.isEmpty()) continue;
            a.display = cleanName(s(ss.display));
            a.path = s(ss.path).substring(0, 1024);
            a.active = ss.active;
            a.launchers = launchers;
            a.channel = channelFor(a);
            next.push_back(std::move(a));
        }
        std::sort(next.begin(), next.end(), [](const AppInfo& x, const AppInfo& y) { return x.exe < y.exe; });
    }
    if (scanOthers) {
        // Apps playing on another device (a game that picked your headphones itself, or started before Jimmy
        // Mixer): we can't hear them, so they're listed with a way to send them through.
        lastElsewhere = now;
        std::vector<AppInfo> other;
        std::set<String> seen;
        for (auto& a : next) seen.insert(a.exe);
        for (auto& d : win::listDevices(false)) {
            if (s(d.id) == model.sink) continue;
            for (auto& ss : win::listSessions(d.id)) {
                AppInfo a;
                a.pid = ss.pid;
                a.exe = cleanExe(s(ss.exe));
                if (a.exe.isEmpty() || !seen.insert(a.exe).second || other.size() >= 40) continue;
                a.display = cleanName(s(ss.display));
                a.active = ss.active;
                a.device = s(d.id);
                a.channel = model.channelForApp(a.exe);
                other.push_back(std::move(a));
            }
        }
        std::sort(other.begin(), other.end(), [](const AppInfo& x, const AppInfo& y) { return x.active != y.active ? x.active : x.exe < y.exe; });
        auto osig = [](const std::vector<AppInfo>& v) { String o; for (auto& a : v) o << String(a.pid) << a.device << (a.active ? "*" : "") << ";"; return o; };
        if (osig(other) != osig(elsewhere)) stateQueued = true;
        elsewhere = std::move(other);
    }
    // An app you put on a channel is mixed in even when it plays on another device: capturing a program's sound
    // works whatever device it plays to (some games pick their own device and ignore Windows). It still plays
    // on that device too, which the Apps panel says.
    {
        String sys;
        for (auto& c : model.channels)
            if (c.kind == Kind::System) sys = c.id;
        std::set<String> have;
        for (auto& a : next) have.insert(a.exe);
        for (auto& o : elsewhere) {
            const String ch = model.channelForApp(o.exe);
            if (ch == sys || !have.insert(o.exe).second) continue;
            AppInfo a = o;
            a.channel = ch;
            next.push_back(std::move(a));
        }
        std::sort(next.begin(), next.end(), [](const AppInfo& x, const AppInfo& y) { return x.exe < y.exe; });
    }
    auto sig = [](const std::vector<AppInfo>& v, bool withActive) {
        String out;
        for (auto& a : v) out << String(a.pid) << a.channel << (withActive && a.active ? "*" : "") << ";";
        return out;
    };
    const bool structural = sig(next, false) != sig(apps, false);
    const bool cosmetic = sig(next, true) != sig(apps, true);
    apps = std::move(next);
    if (structural && started) {
        syncSources();
        rebuildGraph();
    }
    if (cosmetic) stateQueued = true;
    // App icons (shown on channels and in the apps panel), extracted once per program.
    for (auto& a : apps)
        if (a.path.isNotEmpty() && !appIcons.count(a.exe) && appIcons.size() < 256) {
            appIcons[a.exe] = iconDataUri(a.path);
            ++iconsVersion;
            stateQueued = true;
        }
}

juce::String Engine::voiceOf(const ChannelModel& c) const {
    for (auto& p : c.plugins)
        if (p.pluginId == "builtin:voicefx" && !p.bypass) {
            const var st = juce::JSON::parse(p.state);
            const int i = st.isObject() ? int(double(st["voice"])) : 0;
            if (i > 0 && i < int(fx::voices().size())) return juce::String(fx::voices()[size_t(i)].first);
        }
    return "off";
}

void Engine::dropout(const juce::String& kind, const juce::String& text) {
    auto* e = new juce::DynamicObject();
    e->setProperty("time", juce::Time::getCurrentTime().formatted("%H:%M:%S"));
    e->setProperty("kind", kind);
    e->setProperty("text", text);
    health.events.insert(0, var(e));
    if (health.events.size() > 50) health.events.removeLast();
    ++health.total;
    stateQueued = true;
}

void Engine::checkDropouts() {
    const uint32_t now = nowMs();
    const float worst = core.takeWorstBlockMs();
    const auto times = [](uint32_t n) { return n == 1 ? String("once") : String(int(n)) + " times"; };
    // Counters only go up while their object lives; a new object (device reopened, host restarted) starts
    // again at zero, so anything below the last reading means "new object", and its whole count is new.
    auto delta = [&](const void* key, uint32_t cur) {
        auto it = health.seen.find(key);
        const uint32_t last = it == health.seen.end() ? cur : it->second; // first sight: just remember it
        health.seen[key] = cur;
        return cur >= last ? cur - last : cur;
    };
    std::map<const void*, uint32_t> live; // drop entries for objects that are gone
    const bool switching = now < health.switchedUntil; // you just switched devices: that gap is expected
    if (monitorOut) {
        const uint32_t d = delta(monitorOut.get(), monitorOut->underruns());
        live[monitorOut.get()] = 0;
        if (d && !switching) dropout("output", "Your headphones (Me) ran dry " + times(d) + ". The slowest mixer block took " + String(worst, 1) + " ms (it has 5 ms).");
    }
    for (auto& o : outs)
        if (o.tap && o.stream) {
            const uint32_t d = delta(o.tap, o.tap->reader.underruns());
            live[o.tap] = 0;
            if (d && !switching) {
                const String name = o.mix >= 0 && o.mix < model.mixCount && model.mixes[o.mix].name.isNotEmpty() ? model.mixes[o.mix].name : String("A mix's");
                dropout("output", "The " + name + " output ran dry " + times(d) + ".");
            }
        }
    for (auto& [id, box] : fx)
        if (box.chain) {
            const uint32_t d = delta(box.chain.get(), box.chain->lateBlocks());
            live[box.chain.get()] = 0;
            const ChannelModel* c = model.find(id);
            if (d && now >= health.quietUntil && c)
                dropout("effects", "Effects on " + c->name + " were late " + times(d) + ", so " + c->name + " skipped them for 5 ms each time.");
        }
    for (auto& [key, e] : sources)
        if (e.src && e.descriptor.startsWith("in:")) { // mics deliver all the time; apps go quiet on purpose
            const uint32_t d = delta(e.src.get(), e.src->reader.underruns());
            live[e.src.get()] = 0;
            const ChannelModel* c = model.find(e.channel);
            if (d && c && !switching) dropout("input", c->name + "'s input ran dry " + times(d) + ". The device sent its audio late.");
        }
    for (auto it = health.seen.begin(); it != health.seen.end();)
        it = live.count(it->first) ? std::next(it) : health.seen.erase(it);
}

void Engine::checkStreams() {
    const uint32_t now = nowMs();
    bool any = false;
    for (auto& [key, e] : sources) {
        if (e.stream && e.stream->failed()) {
            e.error = String(e.stream->error());
            e.stream.reset();
            e.retryAt = now + e.backoff;
            e.backoff = std::min<uint32_t>(e.backoff * 2, 30000);
            if (e.descriptor.startsWith("pid:") && (e.error.contains("0x80004001") || e.error.contains("0x80070057") || e.error.contains("0x80040154")))
                perAppSupported = false; // this Windows build has no per-app capture
            any = true;
        } else if (!e.stream && now >= e.retryAt) {
            openStream(e, key);
        } else if (e.stream && e.stream->running() && e.error.isNotEmpty()) {
            e.error = {};
            e.backoff = 1000;
            any = true;
        }
    }
    // Outputs are retried one at a time, waiting longer after each failure. Reopening everything here
    // used to restart Me too, so one broken output (a removed device, say) made a gap every few seconds.
    if (monitorOut && monitorOut->failed()) {
        monitorErr = String(monitorOut->error());
        monitorOut.reset(); // keep audio moving while we wait for the device to come back
        startNullClock();
        if (monitorBackoff == 3000) dropout("output", "Your headphones (Me) stopped: " + monitorErr + ".");
        monitorRetryAt = now + monitorBackoff;
        monitorBackoff = std::min<uint32_t>(monitorBackoff * 2, 60000);
        any = true;
    } else if (!monitorOut && monitorRetryAt && now >= monitorRetryAt) {
        monitorRetryAt = 0;
        reopenMonitor();
        any = true;
    } else if (monitorOut && monitorOut->running() && monitorBackoff != 3000 && monitorRetryAt == 0) {
        monitorBackoff = 3000;
    }
    for (auto& o : outs) {
        if (o.stream && o.stream->failed()) {
            o.error = String(o.stream->error());
            o.stream.reset();
            core.releaseTap(o.tap);
            o.tap = nullptr;
            if (o.backoff == 3000) dropout("output", s(win::deviceName(w(o.id))) + " stopped: " + o.error + ". Your other outputs keep playing.");
            o.retryAt = now + o.backoff;
            o.backoff = std::min<uint32_t>(o.backoff * 2, 60000);
            any = true;
        } else if (!o.stream && o.retryAt && now >= o.retryAt) {
            o.retryAt = 0;
            openOneOutput(o);
            any = true;
        } else if (o.stream && o.stream->running() && o.error.isNotEmpty()) {
            o.error = {};
            o.backoff = 3000;
            any = true;
        }
    }
    if (any) stateQueued = true;
}

// ---- mixes straight to OBS -------------------------------------------------------------------
void Engine::syncShares(bool stopAll) {
    const bool want = !stopAll && obsMgr && obsMgr->sendMixes();
    const uint64_t after = core.blocksRendered.load() + 2;
    auto retire = [&](int m) {
        core.setShare(m, nullptr);
        retiredShares.emplace_back(std::move(shares[size_t(m)]), after);
    };
    for (int m = 0; m < MixCount; ++m) {
        const bool need = want && m < model.mixCount;
        auto& s = shares[size_t(m)];
        if (!need) {
            if (s) retire(m);
            continue;
        }
        const String id = model.mixes[m].id, name = model.mixes[m].name;
        if (s && juce::String(s->get()->id) != id) retire(m); // the mixes were reordered: start that slot fresh
        if (!s) {
            auto fresh = std::make_unique<obs::MixShare>();
            if (fresh->open(m, id, name, uint32_t(kRate))) {
                core.setShare(m, fresh->get());
                s = std::move(fresh);
            }
        } else s->setName(id, name);
    }
    const uint64_t done = core.blocksRendered.load();
    retiredShares.erase(std::remove_if(retiredShares.begin(), retiredShares.end(), [&](auto& r) { return stopAll || done >= r.second; }), retiredShares.end());
}

// ---- timer -----------------------------------------------------------------------------------
void Engine::timerCallback() {
    const uint32_t now = nowMs();
    core.collectGarbage();
    if (decks) decks->tick();
    if (lightsMgr) lightsMgr->tick();
    if (obsMgr) obsMgr->tick();
    if (camsMgr) camsMgr->tick();
    if (now - lastShareSync >= 500) { lastShareSync = now; syncShares(); }
    if (vo.cap && vo.cap->written.load(std::memory_order_acquire) >= int(vo.cap->l.size())) voiceFinishRecording();

    if (metersWanted && emit) {
        auto* m = new juce::DynamicObject();
        auto* ch = new juce::DynamicObject();
        for (auto& [id, rt] : rts) {
            juce::Array<var> v;
            v.add(rt->peakIn.take());
            for (int mm = 0; mm < model.mixCount; ++mm) v.add(rt->peakOut[mm].take());
            ch->setProperty(id, v);
        }
        m->setProperty("ch", var(ch));
        juce::Array<var> master;
        for (int mm = 0; mm < model.mixCount; ++mm) master.add(core.takeMasterPeak(mm));
        m->setProperty("master", master);
        emit("meters", var(m));
    }
    emitFxMeters();
    { // game controllers (SDL): only while a joystick mapping exists or the controls page is listening
        bool want = midiMonitor || midiLearn;
        for (auto& mm : model.midiMaps) want = want || mm.type == 4 || mm.type == 5;
        if (want && !pads) { pads = std::make_unique<Gamepads>(controlSink); stateQueued = true; }
        else if (!want && pads) { pads.reset(); stateQueued = true; }
        if (pads) pads->poll();
    }
    handleMidi();
    if (probe) {
        std::vector<float> pk;
        {
            std::lock_guard<std::mutex> l(probeShared->lock);
            if (probeShared->fresh) pk = probeShared->peaks;
            probeShared->fresh = false;
        }
        if (!pk.empty() && emit) {
            auto* o = new juce::DynamicObject();
            o->setProperty("device", probeDevice);
            juce::Array<var> arr;
            for (float x : pk) arr.add(x);
            o->setProperty("peaks", arr);
            emit("probe", var(o));
        }
        if (now >= probeUntil) probe.reset(); // the panel asks again while it stays open
    }
    if (now - lastMidiScan >= 3000) {
        lastMidiScan = now;
        scanMidi();
    }
    if (now - lastPoll >= 1000) {
        lastPoll = now;
        pollSessions();
    }
    if (now - lastHealth >= 1000) {
        lastHealth = now;
        checkStreams();
        checkDropouts();
    }
    if (now - lastFx >= 200) {
        lastFx = now;
        checkFx();
    }
    if (devicesChanged.exchange(false)) {
        if (model.monitor.isEmpty() && monitorDevUsed != s(win::defaultDevice(false))) openOutputs(); // "default" moved
        for (auto& [key, e] : sources) e.retryAt = 0;
        for (auto& o : outs) // a device came or went: retry failed outputs now
            if (!o.stream && o.retryAt) o.retryAt = now;
        if (!monitorOut && monitorRetryAt) monitorRetryAt = now;
        stateQueued = true;
    }
    if (dirty) {
        if (dirtySince == 0) dirtySince = now;
        else if (now - dirtySince > 2000) saveNow();
    }
    if (stateQueued && emit && now - lastState >= 100) {
        stateQueued = false;
        lastState = now;
        emit("state", view());
    }
}

void Engine::changed(bool structural) {
    if (structural) health.quietUntil = nowMs() + 3000; // new effects hosts take a moment to start
    if (structural) syncAll();
    else applyLevels();
    dirty = true;
    stateQueued = true;
}

// ---- profiles (export / import) ---------------------------------------------------------------
juce::var Engine::exportProfile() {
    auto* o = new juce::DynamicObject();
    o->setProperty("format", "jimmymixer-profile");
    o->setProperty("version", 1);
    o->setProperty("exported", juce::Time::getCurrentTime().toISO8601(true));
    o->setProperty("model", toVar(withPluginStates(), true));
    juce::Array<var> arr;
    for (auto& p : presets) arr.add(toVar(p, true, model.mixIds()));
    o->setProperty("presets", arr);
    return var(o);
}

bool Engine::writeProfile(const juce::File& f, String& error) {
    if (!f.replaceWithText(juce::JSON::toString(exportProfile(), false), false, false, "\n")) {
        error = "Couldn't write " + f.getFileName();
        return false;
    }
    return true;
}

bool Engine::readProfile(const juce::File& f, String& error) {
    if (!f.existsAsFile() || f.getSize() > 256 * 1024 * 1024) {
        error = "That file is missing or too large.";
        return false;
    }
    return importProfile(juce::JSON::parse(f), error);
}

bool Engine::importProfile(const juce::var& v, String& error) {
    if (!v.isObject() || v["format"].toString() != "jimmymixer-profile" || !v["model"].isObject()) {
        error = "That isn't a Jimmy Mixer profile.";
        return false;
    }
    if (int(v["version"]) > 1) {
        error = "That profile is from a newer version of Jimmy Mixer.";
        return false;
    }
    Model next = modelFromVar(v["model"]);
    std::vector<Preset> nextPresets;
    if (auto* arr = v["presets"].getArray())
        for (auto& pv : *arr) {
            Preset p;
            if (presetFromVar(pv, p, next.mixIds()) && int(nextPresets.size()) < limits::maxPresets) nextPresets.push_back(std::move(p));
        }

    // Safety net: keep a copy of what's being replaced (last 10).
    const juce::File backups = dir.getChildFile("backups");
    backups.createDirectory();
    String ignored;
    writeProfile(backups.getChildFile("before-import-" + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S") + ".jimmymix"), ignored);
    auto old = backups.findChildFiles(juce::File::findFiles, false, "before-import-*.jimmymix");
    std::sort(old.begin(), old.end(), [](const juce::File& a, const juce::File& b) { return a.getFileName() > b.getFileName(); });
    for (int i = 10; i < old.size(); ++i) old.getReference(i).deleteFile();

    // A profile from another PC names devices this one doesn't have: keep yours for those.
    auto connected = [](const String& id, bool capture) {
        if (id.isEmpty()) return true;
        for (auto& d : win::listDevices(capture))
            if (s(d.id) == id) return true;
        return false;
    };
    if (!connected(next.sink, false)) next.sink = model.sink;
    if (!connected(next.monitor, false)) next.monitor = model.monitor;
    if (!connected(next.stream, false)) next.stream = model.stream;
    for (auto& c : next.channels)
        if ((c.kind == Kind::Input || c.kind == Kind::Loopback) && !connected(c.device, c.kind == Kind::Input))
            if (const ChannelModel* cur = model.find(c.id); cur && cur->kind == c.kind) c.device = cur->device;
    next.setupDone = true;

    if (!connected(next.monitorAlt, false)) next.monitorAlt = model.monitorAlt;
    const bool outputsChanged = true; // extra mixes and their outputs may differ too
    model = std::move(next);
    presets = std::move(nextPresets);
    fx.clear(); // fresh effects hosts, loaded with the profile's settings
    quarantine.clear();
    for (auto& a : apps) a.channel = channelFor(a);
    for (auto& a : elsewhere) a.channel = model.channelForApp(a.exe);
    if (outputsChanged) openOutputs();
    savePresets();
    changed(true);
    saveNow();
    return true;
}

// ---- persistence -----------------------------------------------------------------------------
void Engine::load() {
    const juce::File f = dir.getChildFile("state.json");
    if (f.existsAsFile() && f.getSize() < 64 * 1024 * 1024) model = modelFromVar(juce::JSON::parse(f));
    else {
        model = defaultModel();
        if (auto* mic = model.find("mic")) mic->device = s(win::defaultDevice(true));
    }
}

Model Engine::withPluginStates() {
    refreshStates();
    return model;
}

void Engine::saveNow() {
    dirty = false;
    dirtySince = 0;
    const String json = juce::JSON::toString(toVar(withPluginStates(), true), true);
    dir.getChildFile("state.json").replaceWithText(json, false, false, "\n");
}

void Engine::loadPresets() {
    presets.clear();
    const juce::File f = dir.getChildFile("presets.json");
    if (!f.existsAsFile() || f.getSize() > 256 * 1024 * 1024) return;
    if (auto* arr = juce::JSON::parse(f).getArray())
        for (auto& v : *arr) {
            Preset p;
            if (presetFromVar(v, p, model.mixIds()) && int(presets.size()) < limits::maxPresets) presets.push_back(std::move(p));
        }
}

void Engine::savePresets() {
    juce::Array<var> arr;
    for (auto& p : presets) arr.add(toVar(p, true, model.mixIds()));
    dir.getChildFile("presets.json").replaceWithText(juce::JSON::toString(var(arr), true), false, false, "\n");
}

bool Engine::presetMatches() const {
    const Preset* p = nullptr;
    for (auto& x : presets)
        if (x.id == model.activePreset) p = &x;
    if (!p || p->channels.size() != model.channels.size()) return false;
    for (int m = 0; m < model.mixCount; ++m)
        if (p->master[m].db != model.master[m].db || p->master[m].mute != model.master[m].mute) return false;
    for (size_t i = 0; i < model.channels.size(); ++i) {
        const auto& a = model.channels[i];
        const auto& b = p->channels[i];
        if (a.id != b.id || a.trim != b.trim || a.invert != b.invert || a.chanMode != b.chanMode || a.apps != b.apps || a.plugins.size() != b.plugins.size()) return false;
        for (int m = 0; m < model.mixCount; ++m) {
            if (a.mix[m].db != b.mix[m].db) return false;
            const bool micMute = a.kind == Kind::Input && m >= Stream; // never part of a preset
            if (!micMute && a.mix[m].mute != b.mix[m].mute) return false;
        }
        for (size_t j = 0; j < a.plugins.size(); ++j)
            if (a.plugins[j].uid != b.plugins[j].uid || a.plugins[j].bypass != b.plugins[j].bypass) return false;
    }
    return true;
}

// ---- view ------------------------------------------------------------------------------------
juce::var Engine::view() {
    auto* o = new juce::DynamicObject();
    var model_ = toVar(model, false);
    // decorate channels with live status
    if (auto* chans = model_["channels"].getArray())
        for (auto& cv : *chans) {
            auto* co = cv.getDynamicObject();
            const String id = cv["id"].toString();
            String status = "ok";
            const ChannelModel* c = model.find(id);
            if (c && (c->kind == Kind::Input || c->kind == Kind::Loopback)) {
                if (c->device.isEmpty()) status = "Pick a device";
                else if (auto it = sources.find("ch:" + id); it != sources.end() && it->second.error.isNotEmpty()) status = it->second.error;
                else if (s(win::deviceName(w(c->device))).isEmpty()) status = "Device not connected";
            }
            co->setProperty("status", status);
            if (auto* plugins = cv["plugins"].getArray())
                for (auto& pv : *plugins) {
                    const String uid = pv["uid"].toString();
                    auto* po = pv.getDynamicObject();
                    if (fx::isBuiltin(pv["pluginId"].toString()) && c)
                        for (auto& pm : c->plugins)
                            if (pm.uid == uid) {
                                po->setProperty("builtin", true);
                                const var params = juce::JSON::parse(pm.state);
                                if (const auto* spec = fx::find(pm.pluginId)) po->setProperty("params", fx::sanitize(*spec, params));
                            }
                    if (auto e = slotErrors.find(uid); e != slotErrors.end()) po->setProperty("error", e->second);
                    else if (auto si = slotInfo.find(uid); si != slotInfo.end()) {
                        po->setProperty("latencyMs", si->second.latencyMs);
                        po->setProperty("mono", si->second.mono);
                    }
                }
            if (auto f = fx.find(id); f != fx.end() && f->second.chain) co->setProperty("fxLate", int(f->second.chain->lateBlocks()));
            int feeds = 0, live = 0; // capture streams feeding this channel (for the channel drawer)
            for (auto& [key, e] : sources)
                if (e.channel == id) {
                    ++feeds;
                    if (e.stream && e.stream->running()) ++live;
                }
            co->setProperty("sources", feeds);
            co->setProperty("sourcesLive", live);
            if (auto f = fx.find(id); f != fx.end() && f->second.chain && f->second.chain->crashed()) {
                co->setProperty("fxCrashed", true);
                co->setProperty("fxCulprit", f->second.culpritUid);
            }
        }
    o->setProperty("model", model_);

    auto devs = [](bool capture) {
        juce::Array<var> arr;
        for (auto& d : win::listDevices(capture)) {
            auto* x = new juce::DynamicObject();
            x->setProperty("id", s(d.id));
            x->setProperty("name", s(d.name));
            x->setProperty("default", d.isDefault);
            x->setProperty("channels", d.channels);
            arr.add(var(x));
        }
        return arr;
    };
    auto* devices = new juce::DynamicObject();
    devices->setProperty("capture", devs(true));
    devices->setProperty("render", devs(false));
    o->setProperty("devices", var(devices));

    juce::Array<var> appArr;
    for (auto& a : apps) {
        auto* x = new juce::DynamicObject();
        x->setProperty("exe", a.exe);
        x->setProperty("name", a.display.isNotEmpty() ? a.display : a.exe.upToLastOccurrenceOf(".exe", false, true));
        x->setProperty("channel", a.channel);
        x->setProperty("active", a.active);
        if (a.device.isNotEmpty()) x->setProperty("device", a.device); // mixed in, but also still plays there
        appArr.add(var(x));
    }
    o->setProperty("apps", appArr);
    juce::Array<var> elseArr;
    for (auto& a : elsewhere) {
        auto* x = new juce::DynamicObject();
        x->setProperty("pid", int(a.pid));
        x->setProperty("exe", a.exe);
        x->setProperty("name", a.display.isNotEmpty() ? a.display : a.exe.upToLastOccurrenceOf(".exe", false, true));
        x->setProperty("device", a.device);
        x->setProperty("channel", a.channel);
        x->setProperty("active", a.active);
        elseArr.add(var(x));
    }
    o->setProperty("elsewhere", elseArr);

    // Apps we haven't asked about yet (running, on System, never routed or dismissed).
    juce::Array<var> newApps;
    if (model.askNewApps) {
        std::set<String> listed;
        const ChannelModel* sys = model.system();
        for (auto& a : apps) {
            if (!sys || a.channel != sys->id || model.knownApps.contains(a.exe) || !listed.insert(a.exe).second) continue;
            auto* x = new juce::DynamicObject();
            x->setProperty("exe", a.exe);
            x->setProperty("name", a.display.isNotEmpty() ? a.display : a.exe.upToLastOccurrenceOf(".exe", false, true));
            x->setProperty("suggest", suggestChannel(a));
            newApps.add(var(x));
            if (newApps.size() >= 5) break;
        }
    }
    o->setProperty("newApps", newApps);

    juce::Array<var> presetArr;
    for (auto& p : presets) {
        auto* x = new juce::DynamicObject();
        x->setProperty("id", p.id);
        x->setProperty("name", p.name);
        presetArr.add(var(x));
    }
    o->setProperty("presets", presetArr);
    o->setProperty("presetModified", model.activePreset.isNotEmpty() && !presetMatches());
    {
        juce::Array<var> all = fx::pickerRows();
        const var vstList = host->listVar(); // keep it alive while copying
        if (auto* vst = vstList.getArray()) all.addArray(*vst);
        o->setProperty("plugins", all);
        o->setProperty("builtins", fx::describe());
    }
    o->setProperty("scanning", host->isScanning());
    o->setProperty("scanProgress", host->scanProgress());

    auto* st = new juce::DynamicObject();
    st->setProperty("monitor", monitorErr.isNotEmpty() ? monitorErr : (monitorOut ? "ok" : "No output"));
    st->setProperty("monitorDevice", monitorDevUsed);
    {
        const String e = outputError(Stream, model.stream);
        st->setProperty("stream", model.stream.isEmpty() ? "off" : (e.isNotEmpty() ? e : "ok"));
        juce::Array<var> od;
        for (auto& x : outs) {
            auto* oo = new juce::DynamicObject();
            oo->setProperty("mix", model.mixes[x.mix].id);
            oo->setProperty("id", x.id);
            oo->setProperty("status", x.error.isNotEmpty() ? x.error : (x.stream ? "ok" : "Not playing"));
            od.add(var(oo));
        }
        st->setProperty("outputs", od);
    }
    const String defOut = s(win::defaultDevice(false));
    st->setProperty("sink", model.sink.isEmpty() ? "Pick the device apps play into" : (defOut == model.sink ? "ok" : "notDefault"));
    st->setProperty("perApp", perAppSupported);
#if JUCE_WINDOWS
    st->setProperty("autostart", juce::WindowsRegistry::valueExists("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\JimmyMixer"));
#else
    st->setProperty("autostart", false);
#endif
    o->setProperty("status", var(st));
    o->setProperty("version", juce::String(ProjectInfo::versionString) + ", " + JM_BUILD_LABEL);
    o->setProperty("cableBundled", win::bundledCableSetup().existsAsFile());
    o->setProperty("cableBusy", cableBusy.load());
    {
        auto* hh = new juce::DynamicObject();
        hh->setProperty("dropouts", health.total);
        hh->setProperty("events", health.events);
        o->setProperty("health", var(hh));
    }
    o->setProperty("iconsVersion", iconsVersion);
    {
        juce::Array<var> md;
        for (auto& n : midiNames) md.add(n);
        if (duoHid && duoHid->connected()) md.add(juce::String(duoHid->name()));
        if (pads)
            for (auto& n : pads->names()) md.add(n);
        o->setProperty("midiDevices", md);
        auto* cs = new juce::DynamicObject();
        cs->setProperty("osc", oscIn ? oscIn->status() : juce::String("Off"));
        cs->setProperty("pads", pads && pads->available());
        juce::Array<var> ports;
        const auto st = serialIn ? serialIn->status() : std::vector<std::pair<juce::String, juce::String>>{};
        for (auto& p : serialList) {
            auto* po = new juce::DynamicObject();
            po->setProperty("port", p.port);
            po->setProperty("name", p.name);
            for (auto& [port, state] : st)
                if (port == p.port) po->setProperty("state", state);
            ports.add(var(po));
        }
        cs->setProperty("serial", ports);
        o->setProperty("controls", var(cs));
        juce::Array<var> mb;
        for (auto& n : midiBusy) mb.add(n);
        o->setProperty("midiBusy", mb);
    }
    return var(o);
}

String Engine::outputError(int mix, const String& id) const {
    for (auto& o : outs)
        if (o.mix == mix && o.id == id) return o.error;
    return {};
}

String Engine::labelMute(const ChannelModel& c, int mix) const {
    if (mix == kAllMixes) {
        int muted = 0;
        for (int m = 0; m < model.mixCount; ++m) muted += c.mix[m].mute ? 1 : 0;
        return muted == model.mixCount ? "MUTED" : muted ? "PART" : "LIVE";
    }
    return c.mix[mix].mute ? "MUTED" : "LIVE";
}

/** A soundboard sound, decoded once and kept (up to 40 files): stereo at the engine's rate, at most 2 minutes. */
std::shared_ptr<const Sound> Engine::loadSound(const juce::File& f) {
    const String key = f.getFullPathName();
    if (auto it = sounds.find(key); it != sounds.end()) return it->second;
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> rd(fm.createReaderFor(f));
    if (!rd || rd->sampleRate <= 0 || rd->lengthInSamples <= 0) return nullptr;
    const int64_t maxIn = int64_t(rd->sampleRate * 120.0);
    const int n = int(std::min<int64_t>(rd->lengthInSamples, maxIn));
    juce::AudioBuffer<float> in(2, n);
    rd->read(&in, 0, n, 0, true, true);
    if (rd->numChannels == 1) in.copyFrom(1, 0, in, 0, 0, n);
    auto snd = std::make_shared<Sound>();
    const double ratio = rd->sampleRate / kRate;
    const int outN = int(double(n) / ratio);
    snd->l.resize(size_t(outN));
    snd->r.resize(size_t(outN));
    if (std::abs(ratio - 1.0) < 1e-9) {
        std::copy(in.getReadPointer(0), in.getReadPointer(0) + outN, snd->l.begin());
        std::copy(in.getReadPointer(1), in.getReadPointer(1) + outN, snd->r.begin());
    } else {
        juce::LagrangeInterpolator li, ri;
        li.process(ratio, in.getReadPointer(0), snd->l.data(), outN);
        ri.process(ratio, in.getReadPointer(1), snd->r.data(), outN);
    }
    if (sounds.size() >= 40) sounds.erase(sounds.begin());
    sounds[key] = snd;
    return snd;
}

/** What deck keys show: names and levels only, no device ids or paths. */
juce::var Engine::deckState() {
    auto* o = new juce::DynamicObject();
    juce::Array<var> mixes;
    for (int m = 0; m < model.mixCount; ++m) {
        auto* mo = new juce::DynamicObject();
        mo->setProperty("id", model.mixes[m].id);
        mo->setProperty("name", model.mixes[m].name);
        mo->setProperty("db", model.master[m].db);
        mo->setProperty("mute", model.master[m].mute);
        mixes.add(var(mo));
    }
    o->setProperty("mixes", mixes);
    if (lightsMgr) o->setProperty("lights", lightsMgr->state());
    if (obsMgr) o->setProperty("obs", obsMgr->state());
    if (camsMgr) o->setProperty("cams", camsMgr->state());
    juce::Array<var> chans;
    for (auto& c : model.channels) {
        auto* co = new juce::DynamicObject();
        co->setProperty("id", c.id);
        co->setProperty("name", c.name);
        co->setProperty("color", c.color);
        co->setProperty("icon", c.icon);
        auto* lv = new juce::DynamicObject();
        for (int m = 0; m < model.mixCount; ++m) {
            auto* l = new juce::DynamicObject();
            l->setProperty("db", c.mix[m].db);
            l->setProperty("mute", c.mix[m].mute);
            lv->setProperty(juce::Identifier(model.mixes[m].id), var(l));
        }
        co->setProperty("levels", var(lv));
        int on = 0;
        for (auto& p : c.plugins) on += p.bypass ? 0 : 1;
        co->setProperty("fx", int(c.plugins.size()));
        co->setProperty("fxOn", on);
        if (c.kind == Kind::Input) co->setProperty("voice", voiceOf(c)); // mics only: Voice FX keys list these
        chans.add(var(co));
    }
    o->setProperty("channels", chans);
    juce::Array<var> vs;
    for (auto& [id, name] : fx::voices()) {
        auto* vo = new juce::DynamicObject();
        vo->setProperty("id", juce::String(id));
        vo->setProperty("name", juce::String(name));
        vs.add(var(vo));
    }
    o->setProperty("voices", vs);
    juce::Array<var> ps;
    for (auto& p : presets) {
        auto* po = new juce::DynamicObject();
        po->setProperty("id", p.id);
        po->setProperty("name", p.name);
        ps.add(var(po));
    }
    o->setProperty("presets", ps);
    o->setProperty("activePreset", model.activePreset);
    o->setProperty("me", s(win::deviceName(w(monitorDevUsed))));
    o->setProperty("meAlt", model.monitorAlt.isNotEmpty() ? s(win::deviceName(w(model.monitorAlt))) : String());
    return var(o);
}

// ---- commands --------------------------------------------------------------------------------
juce::var Engine::command(const juce::var& r, Origin origin) {
    if (!r.isObject()) return fail("Bad request");
    const String cmd = r["cmd"].toString();
    if (origin == Origin::Pipe && !kPipeAllowed.contains(cmd)) return fail("Not allowed from outside the app: " + cmd);
    if (origin == Origin::Deck && !kDeckAllowed.contains(cmd)) return fail("Not a deck action: " + cmd);
    if (cmd.startsWith("deck.") && cmd != "deck.state") { // the Deck page (this window only)
        if (origin != Origin::Ui) return fail("Not allowed from outside the app: " + cmd);
        return decks ? decks->command(cmd, r) : fail("Decks aren't ready yet");
    }
    if (cmd.startsWith("lights.")) { // Key Lights: settings from this window only; deck keys may only change a light
        if (origin == Origin::Pipe || (origin == Origin::Deck && cmd != "lights.set")) return fail("Not allowed from outside the app: " + cmd);
        return lightsMgr ? lightsMgr->command(cmd, r) : fail("Lights aren't ready yet");
    }
    if (cmd.startsWith("cams.")) { // cameras: settings from this window only; deck keys get the short list above
        if (origin == Origin::Pipe) return fail("Not allowed from outside the app: " + cmd);
        return camsMgr ? camsMgr->command(cmd, r) : fail("Cameras aren't ready yet");
    }
    if (cmd.startsWith("obs.")) { // OBS: settings from this window only; deck keys may only run an OBS action
        if (origin == Origin::Pipe || (origin == Origin::Deck && cmd != "obs.do")) return fail("Not allowed from outside the app: " + cmd);
        return obsMgr ? obsMgr->command(cmd, r) : fail("OBS control isn't ready yet");
    }

    if (cmd == "state") return ok(view());
    if (cmd == "window.show") {
        if (showWindow) showWindow();
        return okLabel("OK");
    }
    if (cmd == "meters") {
        bool on = false;
        flag(r, "on", on);
        metersWanted = on;
        return ok();
    }
    if (cmd == "device.set") return cmdSetDevice(r);
    if (cmd == "input.probe") { // live level of every channel of an input device, to find which one is the mic
        probe.reset();
        probeDevice = r["device"].toString();
        if (probeDevice.isEmpty()) return ok();
        bool found = false;
        for (auto& d : win::listDevices(true)) found = found || s(d.id) == probeDevice;
        if (!found) { probeDevice = {}; return fail("That device isn't connected."); }
        auto shared = probeShared;
        probe = win::CaptureStream::probe(w(probeDevice), [shared](const std::vector<float>& pk) {
            std::lock_guard<std::mutex> l(shared->lock);
            shared->peaks = pk;
            shared->fresh = true;
        });
        probeUntil = nowMs() + 60000;
        return ok();
    }
    if (cmd == "midi.learn") { flag(r, "on", midiLearn); lastMidiScan = 0; return ok(); }   // open controllers now
    if (cmd == "midi.monitor") { flag(r, "on", midiMonitor); lastMidiScan = 0; return ok(); }
    if (cmd == "controls.set") { // OSC and serial: off until picked here
        double d;
        bool b;
        if (num(r, "oscPort", d)) {
            const int p = int(d);
            if (p != 0 && (p < 1024 || p > 65535)) return fail("Pick a port from 1024 to 65535 (9000 is common).");
            model.oscPort = p;
        }
        if (flag(r, "oscLan", b)) model.oscLan = b;
        if (num(r, "serialBaud", d)) {
            if (!validBaud(int(d))) return fail("Pick one of the usual speeds (115200 or 9600 for most boards).");
            model.serialBaud = int(d);
        }
        if (auto* arr = r["serialPorts"].getArray()) {
            juce::StringArray ports;
            for (auto& p : *arr) {
                if (!validSerialPort(p.toString())) return fail("That isn't a COM port.");
                if (ports.size() < 8) ports.addIfNotAlreadyThere(p.toString());
            }
            model.serialPorts = ports;
        }
        applyControlSettings();
        changed(false);
        return ok();
    }
    if (cmd == "midi.map") { // add (or replace the binding for the same control)
        // Optional: "replace" = index of the mapping being edited (it keeps its place in the list),
        //           "at" = where to put a new one (undoing a removal puts it back where it was).
        MidiMap mm;
        if (!midiMapFromVar(r["map"], mm)) return fail("That mapping isn't valid.");
        auto& maps = model.midiMaps;
        const int count = int(maps.size());
        const bool editing = r.hasProperty("replace");
        const int at = editing ? int(r["replace"]) : r.hasProperty("at") ? int(r["at"]) : count;
        if (editing ? (at < 0 || at >= count) : (at < 0 || at > count)) return fail("No such mapping");
        // Everything that would end up above the new one's spot, so the spot survives the removals below.
        std::vector<MidiMap> before(maps.begin(), maps.begin() + at), after(maps.begin() + at + (editing ? 1 : 0), maps.end());
        auto same = [&](const MidiMap& x) { return x.device == mm.device && x.type == mm.type && x.channel == mm.channel && x.number == mm.number && x.address == mm.address; };
        before.erase(std::remove_if(before.begin(), before.end(), same), before.end());
        after.erase(std::remove_if(after.begin(), after.end(), same), after.end());
        if (before.size() + after.size() >= 64) return fail("That's the maximum of 64 controls.");
        maps = std::move(before);
        maps.push_back(mm);
        maps.insert(maps.end(), after.begin(), after.end());
        changed(false);
        return ok();
    }
    if (cmd == "midi.unmap") {
        const int i = int(r["index"]);
        if (i < 0 || i >= int(model.midiMaps.size())) return fail("No such mapping");
        model.midiMaps.erase(model.midiMaps.begin() + i);
        changed(false);
        return ok();
    }
    if (cmd == "deck.state") return ok(deckState());
    if (cmd == "icons") { // app icons as PNG data URIs, by exe (the view carries iconsVersion)
        auto* o = new juce::DynamicObject();
        for (auto& [exe, uri] : appIcons)
            if (uri.isNotEmpty()) o->setProperty(juce::Identifier(exe), uri);
        return ok(var(o));
    }
    if (cmd.startsWith("mix.") || cmd.startsWith("output.") || cmd == "monitor.switch") return cmdMix(cmd, r);
    if (cmd == "sink.makeDefault") {
        if (model.sink.isEmpty()) return fail("Pick the device apps play into first.");
        if (!win::setDefaultDevice(w(model.sink))) return fail("Windows refused to change the default device.");
        stateQueued = true;
        return ok();
    }
    if (cmd == "open.vbaudio") { // fixed address only: never opens a URL that came from the UI
        juce::URL("https://shop.vb-audio.com/en/win-apps/11-vb-cable.html").launchInDefaultBrowser();
        return ok();
    }
    if (cmd == "fx.watch") { // the effects panel is open on this channel ("" = closed)
        const String id = r["channel"].toString();
        fxWatch = model.find(id) ? id : String();
        return ok();
    }
    if (cmd == "profile.export" || cmd == "profile.import") { // native file dialogs; result arrives as a "profile" event
        if (chooser) return fail("A file window is already open.");
        const bool exporting = cmd == "profile.export";
        const juce::File docs = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
        const juce::File start = exporting ? docs.getChildFile("Jimmy Mixer profile " + juce::Time::getCurrentTime().formatted("%Y-%m-%d") + ".jimmymix") : docs;
        chooser = std::make_unique<juce::FileChooser>(exporting ? "Save your Jimmy Mixer profile" : "Open a Jimmy Mixer profile", start, "*.jimmymix");
        const int flags = (exporting ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting : juce::FileBrowserComponent::openMode) |
                          juce::FileBrowserComponent::canSelectFiles;
        chooser->launchAsync(flags, [this, exporting](const juce::FileChooser& fc) {
            juce::File f = fc.getResult();
            juce::MessageManager::callAsync([this] { chooser.reset(); });
            if (f == juce::File()) return; // cancelled
            if (exporting && !f.hasFileExtension("jimmymix")) f = f.withFileExtension("jimmymix");
            String err;
            const bool good = exporting ? writeProfile(f, err) : readProfile(f, err);
            if (emit) {
                auto* o = new juce::DynamicObject();
                o->setProperty("ok", good);
                o->setProperty("action", exporting ? "export" : "import");
                o->setProperty("file", f.getFileName());
                o->setProperty("error", err);
                emit("profile", var(o));
            }
        });
        return ok();
    }
    if (cmd == "voicefx.set") { // Voice FX: pick a voice on a mic (adds the voice changer at the end of its chain the first time)
        ChannelModel* c = r.hasProperty("channel") ? model.find(r["channel"].toString()) : nullptr;
        if (!c)
            for (auto& ch : model.channels)
                if (ch.kind == Kind::Input) { c = &ch; break; }
        if (!c) return fail("Add a mic channel first.");
        const auto& vs = fx::voices();
        int idx = -1;
        for (size_t i = 0; i < vs.size(); ++i)
            if (r["voice"].toString() == juce::String(vs[i].first)) idx = int(i);
        if (idx < 0) return fail("Unknown voice");
        PluginModel* p = nullptr;
        for (auto& pm : c->plugins)
            if (pm.pluginId == "builtin:voicefx") p = &pm;
        bool toggle = false;
        flag(r, "toggle", toggle);
        const String now = voiceOf(*c);
        if (toggle && now == juce::String(vs[size_t(idx)].first)) idx = 0; // pressing the lit key again: back to your voice
        auto reply = [&](const String& v) {
            auto* o = new juce::DynamicObject();
            o->setProperty("voice", v);
            o->setProperty("channel", c->id);
            return ok(var(o));
        };
        const fx::EffectSpec* spec = fx::find("builtin:voicefx");
        auto* params = new juce::DynamicObject();
        params->setProperty("voice", idx);
        if (!p) {
            if (idx == 0) return reply("off");
            if (int(c->plugins.size()) >= limits::maxPlugins) return fail(c->name + " already has " + String(limits::maxPlugins) + " effects. Remove one to use Voice FX.");
            PluginModel pm;
            pm.uid = newId("fx");
            pm.pluginId = "builtin:voicefx";
            pm.name = "Voice changer";
            pm.state = juce::JSON::toString(fx::sanitize(*spec, var(params)), true);
            const String chId = c->id;
            c->plugins.push_back(std::move(pm));
            changed(true); // the first time only: later switches are a setting change
            c = model.find(chId);
            return reply(juce::String(vs[size_t(idx)].first));
        }
        const String uid = p->uid;
        if (p->bypass) {
            auto* b = new juce::DynamicObject();
            b->setProperty("uid", uid);
            b->setProperty("bypass", false);
            cmdPlugin("plugin.bypass", var(b));
        }
        auto* q = new juce::DynamicObject();
        q->setProperty("uid", uid);
        q->setProperty("params", var(params));
        const var res = cmdPlugin("fx.set", var(q));
        if (!bool(res["ok"])) return res;
        return reply(juce::String(vs[size_t(idx)].first));
    }
    if (cmd == "app.memory") { // Settings, About: what Jimmy Mixer and its helper processes use, part by part
        const auto procs = win::processTree();
        std::map<uint32_t, juce::String> hostOf; // effects host pid -> channel id
        for (auto& [id, box] : fx) if (box.chain && !box.chain->crashed()) if (const uint32_t pid = box.chain->hostPid()) hostOf[pid] = id;
        double total = 0, window = 0, other = 0;
        int windowProcs = 0;
        juce::Array<var> parts;
        auto part = [&](const juce::String& kind, const juce::String& label, double mb, const juce::String& detail) {
            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            o->setProperty("kind", kind);
            o->setProperty("label", label);
            o->setProperty("mb", std::round(mb * 10.0) / 10.0);
            if (detail.isNotEmpty()) o->setProperty("detail", detail);
            parts.add(var(o.get()));
        };
        for (size_t i = 0; i < procs.size(); ++i) {
            const auto& p = procs[i];
            total += p.mb;
            if (i == 0) { part("engine", "The mixer itself", p.mb, ""); continue; }
            if (auto h = hostOf.find(p.pid); h != hostOf.end()) {
                const ChannelModel* c = nullptr;
                for (auto& x : model.channels) if (x.id == h->second) c = &x;
                juce::StringArray vst;
                int builtins = 0;
                if (c) for (auto& pl : c->plugins) { if (fx::isBuiltin(pl.pluginId)) ++builtins; else vst.addIfNotAlreadyThere(pl.name); }
                juce::String detail = String(builtins) + " built-in effect" + (builtins == 1 ? "" : "s");
                if (!vst.isEmpty()) detail << ", plugins: " << vst.joinIntoString(", ");
                part("fx", "Effects on " + (c ? c->name : h->second), p.mb, detail);
                continue;
            }
            if (p.exe.contains("webview")) { window += p.mb; ++windowProcs; continue; }
            other += p.mb;
        }
        if (windowProcs) part("window", "The window", window, String(windowProcs) + " WebView2 processes. Closed to the tray, they shut down after 30 seconds.");
        if (other > 0.05) part("other", "Other helpers", other, "Plugin scans and the like, while they run");
        juce::DynamicObject::Ptr r = new juce::DynamicObject();
        r->setProperty("ok", true);
        r->setProperty("total", std::round(total * 10.0) / 10.0);
        r->setProperty("budget", 500);
        r->setProperty("parts", parts);
        return var(r.get());
    }
    if (cmd == "health.clear") { // the dropout monitor's "Clear" button
        health.events.clear();
        health.total = 0;
        stateQueued = true;
        return ok();
    }
    if (cmd == "test.tone") { // setup guide: a short chime on the Monitor output
        core.playTestTone();
        return ok();
    }
    if (cmd == "cable.install") { // setup guide: run the bundled, signature-checked VB-CABLE setup
        if (cableBusy.exchange(true)) return fail("VB-CABLE is already being installed.");
        std::thread([this, alive = alive] {
            String detail;
            const auto r = win::installCable(detail);
            juce::MessageManager::callAsync([this, alive, r, detail] {
                if (!alive->load()) return;
                cableBusy = false;
                static const char* names[] = {"installed", "cancelled", "untrusted", "missing", "failed"};
                auto* o = new juce::DynamicObject();
                o->setProperty("result", names[int(r)]);
                o->setProperty("detail", detail);
                devicesChanged = true; // pick up CABLE Input / Output
                stateQueued = true;
                if (emit) emit("cable", var(o));
            });
        }).detach();
        return ok();
    }
    if (cmd == "setup.done") {
        model.setupDone = true;
        changed(false);
        return ok();
    }
    if (cmd == "settings") {
        bool b;
        double d;
        bool reopen = false;
        if (flag(r, "clipGuard", b)) model.clipGuard = b;
        if (flag(r, "askNewApps", b)) model.askNewApps = b;
        if (num(r, "latency", d)) {
            const int l = juce::jlimit(0, 2, int(d));
            reopen = l != model.latency;
            model.latency = l;
        }
        if (reopen) {
            openOutputs();
            for (auto& [k, e] : sources) e.src->reader.setTarget(sourceTarget()); // takes effect as rings refill
        }
        changed(false);
        return ok();
    }
    if (cmd == "autostart") {
#if JUCE_WINDOWS
        bool on = false;
        if (!flag(r, "on", on)) return fail("on: true or false");
        const String key = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\JimmyMixer";
        if (on) juce::WindowsRegistry::setValue(key, "\"" + juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFullPathName() + "\" --hidden");
        else juce::WindowsRegistry::deleteValue(key);
#endif
        stateQueued = true;
        return ok();
    }
    if (cmd == "channel.add") return cmdChannelAdd(r);
    if (cmd == "channel.update") return cmdChannelUpdate(r);
    if (cmd == "channel.remove") {
        const String id = r["id"].toString();
        auto it = std::find_if(model.channels.begin(), model.channels.end(), [&](const ChannelModel& c) { return c.id == id; });
        if (it == model.channels.end()) return fail("No such channel");
        if (it->kind == Kind::System) return fail("The System channel catches every other app, so it can't be removed.");
        model.channels.erase(it);
        for (auto& a : apps) a.channel = channelFor(a);
        for (auto& a : elsewhere) a.channel = model.channelForApp(a.exe);
        changed(true);
        return ok();
    }
    if (cmd == "channel.move") {
        const String id = r["id"].toString();
        double idx = 0;
        if (!num(r, "index", idx)) return fail("index required");
        auto it = std::find_if(model.channels.begin(), model.channels.end(), [&](const ChannelModel& c) { return c.id == id; });
        if (it == model.channels.end()) return fail("No such channel");
        ChannelModel c = *it;
        model.channels.erase(it);
        const int i = juce::jlimit(0, int(model.channels.size()), int(idx));
        model.channels.insert(model.channels.begin() + i, std::move(c));
        changed(true);
        return ok();
    }
    if (cmd == "channel.level") return cmdLevel(r, false);
    if (cmd == "channel.mute") return cmdLevel(r, true);
    if (cmd == "master.level" || cmd == "master.mute") {
        const int mix = model.mixIndex(r["mix"].toString());
        if (mix < 0 || mix >= model.mixCount) return fail("mix: monitor, stream or a mix name");
        auto& L = model.master[mix];
        if (cmd == "master.mute") {
            bool m;
            L.mute = flag(r, "mute", m) ? m : !L.mute;
            changed(false);
            return okLabel(L.mute ? "MUTED" : "LIVE");
        }
        double d;
        if (num(r, "db", d)) L.db = clampDb(float(d));
        else if (num(r, "delta", d)) L.db = clampDb(L.db + float(juce::jlimit(-12.0, 12.0, d)));
        else return fail("db or delta required");
        changed(false);
        return okLabel(dbLabel(L.db));
    }
    if (cmd == "app.dismiss") { // "keep it on System" for a new app: don't ask again
        const String exe = cleanExe(r["exe"].toString());
        if (exe.isEmpty()) return fail("exe: an app file name like discord.exe");
        rememberApp(exe);
        changed(false);
        return ok();
    }
    if (cmd == "app.assign") return cmdAppAssign(cleanExe(r["exe"].toString()), r["channel"].toString());
    if (cmd == "app.running") { // "Add an app": programs with a window open right now
        juce::Array<var> arr;
        for (auto& ra : win::listWindowApps()) {
            const String exe = cleanExe(s(ra.exe));
            if (exe.isEmpty()) continue;
            auto* x = new juce::DynamicObject();
            x->setProperty("exe", exe);
            x->setProperty("name", cleanName(s(ra.title)).substring(0, 80));
            x->setProperty("channel", model.channelForApp(exe));
            if (!ra.path.empty() && !appIcons.count(exe) && appIcons.size() < 256) {
                appIcons[exe] = iconDataUri(s(ra.path));
                ++iconsVersion;
                stateQueued = true;
            }
            arr.add(var(x));
        }
        auto* o = new juce::DynamicObject();
        o->setProperty("ok", true);
        o->setProperty("apps", arr);
        return var(o);
    }
    if (cmd == "app.browse") { // "Add an app" > Browse: pick any program's .exe; it goes on the channel when it plays
        const String channel = r["channel"].toString();
        const ChannelModel* t = model.find(channel);
        if (!t || t->kind != Kind::Apps) return fail("Pick an apps channel first.");
        exeChooser = std::make_unique<juce::FileChooser>("Pick a program to add to " + t->name, juce::File::getSpecialLocation(juce::File::globalApplicationsDirectory), "*.exe");
        exeChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, channel](const juce::FileChooser& fc) {
            const String exe = cleanExe(fc.getResult().getFileName());
            if (exe.isEmpty()) return;
            cmdAppAssign(exe, channel);
            stateQueued = true;
        });
        return ok();
    }
    if (cmd == "app.route") { // send an app that plays on another device through Jimmy Mixer
        const uint32_t pid = uint32_t(int(r["pid"]));
        const auto it = std::find_if(elsewhere.begin(), elsewhere.end(), [&](const AppInfo& a) { return a.pid == pid; });
        if (it == elsewhere.end()) return fail("That app isn't playing on another device anymore.");
        if (model.sink.isEmpty()) return fail("Pick the device apps play into first (Settings, Audio).");
        const bool moved = win::sendAppToDevice(pid, w(model.sink));
        if (!moved) juce::URL("ms-settings:apps-volume").launchInDefaultBrowser(); // Windows' own per-app device page
        lastElsewhere = 0; // look again right away
        auto* o = new juce::DynamicObject();
        o->setProperty("ok", true);
        o->setProperty("moved", moved);
        return var(o);
    }
    if (cmd == "app.cycle") return cmdAppCycle(cleanExe(r["exe"].toString()));
    if (cmd.startsWith("plugin.") || cmd.startsWith("chain.") || cmd == "fx.set") return cmdPlugin(cmd, r);
    if (cmd.startsWith("preset.")) return cmdPreset(cmd, r);
    if (cmd == "status") return cmdStatus(r);
    if (cmd.startsWith("voice.")) return cmdVoice(cmd, r);
    return fail("Unknown command: " + cmd.substring(0, 40));
}

// ============================================================================================
// Voice assistant. The UI drives it: record -> analyze (on a worker thread) -> play before/after -> apply.
// Only the app's own window can use these (they aren't in kPipeAllowed): they record your mic.
// ============================================================================================
juce::var Engine::cmdVoice(const juce::String& cmd, const juce::var& r) {
    if (cmd == "voice.record") {
        ChannelModel* c = model.find(r["channel"].toString());
        if (!c) return fail("No such channel");
        if (c->kind != Kind::Input) return fail("The voice assistant works on mic channels.");
        auto rt = rts.find(c->id);
        if (rt == rts.end()) return fail("That channel isn't running. Check its mic is connected.");
        double secs = 30, v = 0;
        if (num(r, "seconds", v)) secs = v; // num() refuses NaN and infinity
        if (r.hasProperty("vibe")) vo.vibe = r["vibe"].toString().substring(0, 16);
        if (r.hasProperty("mic")) vo.mic = r["mic"].toString().substring(0, 16);
        core.play(nullptr);
        core.stopCapture();
        vo.playing = {};
        vo.clip.reset();
        vo.measure.reset();
        vo.result.reset();
        vo.error = {};
        ++vo.gen;
        vo.analyzing = false;
        vo.channel = c->id;
        vo.cap = std::make_shared<Capture>(rt->second, int(juce::jlimit(10.0, 60.0, secs) * kRate));
        core.startCapture(vo.cap);
        return ok();
    }
    if (cmd == "voice.stop") { // finish early (keeps what was recorded)
        if (vo.cap) voiceFinishRecording();
        return ok();
    }
    if (cmd == "voice.analyze") { // pick a vibe / mic for the recording made
        if (r.hasProperty("vibe")) vo.vibe = r["vibe"].toString().substring(0, 16);
        if (r.hasProperty("mic")) vo.mic = r["mic"].toString().substring(0, 16);
        if (!vo.clip) return fail("Record first.");
        voiceStartAnalysis();
        return ok();
    }
    if (cmd == "voice.status") {
        auto* o = new juce::DynamicObject();
        const bool rec = vo.cap != nullptr;
        o->setProperty("state", rec ? "recording" : vo.analyzing ? "analyzing" : vo.result ? "ready" : vo.error.isNotEmpty() ? "failed" : vo.clip ? "recorded" : "idle");
        o->setProperty("channel", vo.channel);
        o->setProperty("gen", vo.gen);
        o->setProperty("vibe", vo.vibe);
        o->setProperty("mic", vo.mic);
        if (vo.error.isNotEmpty()) o->setProperty("error", vo.error);
        if (rec) {
            const int w = vo.cap->written.load(std::memory_order_acquire);
            o->setProperty("seconds", w / kRate);
            o->setProperty("total", int(vo.cap->l.size()) / kRate);
            float pk = 0; // level of the last 100 ms, for the meter while recording
            for (int i = std::max(0, w - 4800); i < w; ++i) pk = std::max({pk, std::abs(vo.cap->l[size_t(i)]), std::abs(vo.cap->r[size_t(i)])});
            o->setProperty("level", pk);
        } else if (vo.clip) {
            o->setProperty("seconds", vo.clip->size() / kRate);
        }
        o->setProperty("playing", vo.playing.isNotEmpty() && !core.playFinished() ? vo.playing : String());
        o->setProperty("pos", core.playPosition() / kRate);
        return ok(var(o));
    }
    if (cmd == "voice.result") {
        if (!vo.result) return fail(vo.error.isNotEmpty() ? vo.error : "No result yet.");
        var v = voice::toVar(*vo.result);
        v.getDynamicObject()->setProperty("gen", vo.gen);
        v.getDynamicObject()->setProperty("vibe", vo.vibe);
        v.getDynamicObject()->setProperty("mic", vo.mic);
        v.getDynamicObject()->setProperty("seconds", vo.result->processed.size() / kRate);
        return ok(v);
    }
    if (cmd == "voice.play") { // "before", "after" or "stop"; switching keeps your place
        const String which = r["which"].toString();
        if (which != "before" && which != "after") {
            core.play(nullptr);
            vo.playing = {};
            return ok();
        }
        if (!vo.result) return fail("Nothing to play yet.");
        const voice::Clip& src = which == "before" ? vo.result->before : vo.result->processed;
        auto clip = std::make_unique<PlayClip>();
        clip->l = src.l;
        clip->r = src.r;
        double at = -1, v = 0;
        if (num(r, "at", v)) at = juce::jlimit(0.0, 3600.0, v);
        const bool switching = vo.playing.isNotEmpty() && !core.playFinished();
        clip->start = at >= 0 ? int(at * kRate) : switching ? core.playPosition() : 0;
        core.play(std::move(clip));
        vo.playing = which;
        return ok();
    }
    if (cmd == "voice.apply") { // set the trim and swap the channel's effects for the suggested chain
        if (!vo.result) return fail("Nothing to apply yet.");
        ChannelModel* c = model.find(vo.channel);
        if (!c) return fail("That channel was removed.");
        if (int(vo.result->chain.size()) > limits::maxPlugins) return fail("Too many effects.");
        refreshStates();
        vo.undo = Voice::Undo{c->id, c->trim, c->plugins};
        c->trim = juce::jlimit(limits::minTrim, limits::maxTrim, float(vo.result->trimDb));
        c->plugins.clear();
        for (auto& f : vo.result->chain) {
            const fx::EffectSpec* spec = fx::find(String(f.id));
            if (!spec) continue;
            PluginModel pm;
            pm.uid = newId("fx");
            pm.pluginId = String(f.id);
            pm.name = String(spec->name);
            pm.state = juce::JSON::toString(voice::paramsVar(f), true);
            c->plugins.push_back(std::move(pm));
        }
        changed(true);
        return okLabel(String(int(c->plugins.size())));
    }
    if (cmd == "voice.undo") { // put back the trim and effects from before voice.apply
        if (!vo.undo) return fail("Nothing to undo.");
        ChannelModel* c = model.find(vo.undo->channel);
        if (!c) return fail("That channel was removed.");
        c->trim = vo.undo->trim;
        c->plugins = vo.undo->plugins;
        vo.undo.reset();
        changed(true);
        return ok();
    }
    if (cmd == "voice.discard") { // forget the recording (closing the assistant does this)
        core.stopCapture();
        core.play(nullptr);
        vo.cap.reset();
        vo.clip.reset();
        vo.measure.reset();
        vo.result.reset();
        vo.error = {};
        vo.playing = {};
        vo.analyzing = false;
        ++vo.gen;
        voiceStopWorker();
        return ok();
    }
    return fail("Unknown command: " + cmd.substring(0, 40));
}

void Engine::voiceFinishRecording() {
    if (!vo.cap) return;
    core.stopCapture();
    auto clip = std::make_shared<voice::Clip>();
    const int w = vo.cap->written.load(std::memory_order_acquire); // everything before `w` is complete
    clip->l.assign(vo.cap->l.begin(), vo.cap->l.begin() + w);
    clip->r.assign(vo.cap->r.begin(), vo.cap->r.begin() + w);
    vo.cap.reset();
    vo.clip = std::move(clip);
    voiceStartAnalysis();
}

void Engine::voiceUseRecording(const juce::String& channel, voice::Clip clip) {
    core.stopCapture();
    vo.cap.reset();
    vo.channel = channel;
    vo.measure.reset();
    vo.result.reset();
    vo.clip = std::make_shared<const voice::Clip>(std::move(clip));
    voiceStartAnalysis();
}

void Engine::voiceStopWorker() {
    if (voCancel) voCancel->store(true);
    if (voWorker.joinable()) voWorker.join();
    voCancel.reset();
}

void Engine::voiceStartAnalysis() {
    const int gen = ++vo.gen;
    vo.analyzing = true;
    vo.error = {};
    auto clip = vo.clip;
    auto measured = vo.measure;
    const auto vibe = voice::vibeFrom(vo.vibe);
    const auto mic = voice::micFrom(vo.mic);
    voiceStopWorker(); // cancels a running analysis (it checks every 5 ms of audio) and waits for it
    auto cancel = voCancel = std::make_shared<std::atomic<bool>>(false);
    voWorker = std::thread([this, alive = alive, gen, clip, measured, vibe, mic, cancel] {
        auto m = measured ? measured : std::make_shared<const voice::Measure>(voice::measure(*clip));
        std::shared_ptr<const voice::Suggestion> res;
        if (m->ok && !cancel->load()) res = std::make_shared<const voice::Suggestion>(voice::suggest(*clip, *m, vibe, mic, cancel.get()));
        if (cancel->load()) return;
        juce::MessageManager::callAsync([this, alive, gen, m, res] {
            if (!alive->load() || gen != vo.gen) return; // a newer recording or vibe took over
            vo.analyzing = false;
            vo.measure = m;
            vo.result = res;
            if (!m->ok) vo.error = String(juce::CharPointer_UTF8(m->problem.c_str()));
        });
    });
}

juce::var Engine::cmdSetDevice(const juce::var& r) {
    const String role = r["role"].toString();
    const String id = r["id"].toString();
    const bool capture = role == "channel";
    if (id.isNotEmpty()) {
        bool found = false;
        for (auto& d : win::listDevices(capture)) found = found || s(d.id) == id;
        if (!found) return fail("That device isn't connected.");
    }
    auto unlist = [&](const String& dev) { // a device plays one mix
        if (dev.isEmpty()) return;
        for (int m = 0; m < model.mixCount; ++m) model.mixes[m].outputs.removeString(dev);
        if (model.monitorAlt == dev && role != "monitorAlt") model.monitorAlt = {};
    };
    if (role == "monitorAlt") {
        if (id == model.sink && id.isNotEmpty()) return fail("That's the device apps play into.");
        model.monitorAlt = id;
        changed(false);
        return ok();
    }
    if (role == "sink") {
        unlist(id);
        model.sink = id;
        if (id.isNotEmpty() && id == model.monitor) model.monitor = {};
        if (id.isNotEmpty() && id == model.stream) model.stream = {};
        openOutputs();
        pollSessions();
    } else if (role == "monitor") {
        unlist(id);
        if (id.isNotEmpty() && id == model.stream) model.stream = {};
        model.monitor = id;
        openOutputs();
    } else if (role == "stream") {
        unlist(id);
        if (id.isNotEmpty() && id == model.monitor) return fail("That's your Me output. Pick another device for Stream.");
        model.stream = id;
        openOutputs();
    } else return fail("role: sink, monitor, monitorAlt or stream");
    changed(true);
    return ok();
}

juce::var Engine::cmdChannelAdd(const juce::var& r) {
    if (int(model.channels.size()) >= limits::maxChannels) return fail("That's the maximum number of channels.");
    ChannelModel c;
    Kind k;
    if (!kindFromName(r["kind"].toString(), k) || k == Kind::System) return fail("kind: input, loopback or apps");
    c.kind = k;
    c.name = cleanName(r["name"].toString());
    if (c.name.isEmpty()) c.name = k == Kind::Input ? "Input" : k == Kind::Loopback ? "Loopback" : "Apps";
    c.id = newId("ch");
    c.icon = k == Kind::Input ? "mic" : k == Kind::Loopback ? "speaker" : "app";
    static const char* palette[] = {"#ff5c7a", "#7c5cff", "#2ec4b6", "#ffb020", "#4d9fff", "#e05cff", "#5cd65c", "#ff8a3d"};
    c.color = palette[model.channels.size() % 8];
    if (k == Kind::Input) c.mix[Monitor].mute = true;
    model.channels.push_back(c);
    var upd = r.clone();
    if (auto* o = upd.getDynamicObject()) o->setProperty("id", c.id);
    const var res = cmdChannelUpdate(upd);
    if (!bool(res["ok"])) {
        model.channels.pop_back();
        changed(true);
        return res;
    }
    auto* o = new juce::DynamicObject();
    o->setProperty("id", c.id);
    return ok(var(o));
}

juce::var Engine::cmdChannelUpdate(const juce::var& r) {
    ChannelModel* c = model.find(r["id"].toString());
    if (!c) return fail("No such channel");
    bool structural = false;
    if (r.hasProperty("name")) {
        const String n = cleanName(r["name"].toString());
        if (n.isNotEmpty()) c->name = n;
    }
    if (r.hasProperty("color") && validColor(r["color"].toString())) c->color = r["color"].toString().toLowerCase();
    if (r.hasProperty("icon")) {
        ChannelModel probe;
        auto t = toVar(*c, false);
        t.getDynamicObject()->setProperty("icon", r["icon"]);
        if (channelFromVar(t, probe)) c->icon = probe.icon;
    }
    double d;
    if (num(r, "trim", d)) c->trim = juce::jlimit(limits::minTrim, limits::maxTrim, std::round(float(d) * 2.0f) / 2.0f);
    bool b;
    if (flag(r, "invert", b)) c->invert = b;
    if (r.hasProperty("channels")) {
        const String m = r["channels"].toString();
        const int mode = m == "stereo" ? 0 : m == "mono" ? 1 : m == "left" ? 2 : m == "right" ? 3 : -1;
        if (mode < 0) return fail("channels: stereo, mono, left or right");
        c->chanMode = mode;
    }
    if (r.hasProperty("inputs") && c->kind == Kind::Input) {
        int f, n;
        if (!parseInputs(r["inputs"].toString(), f, n)) return fail("inputs: \"\", \"3\" or \"3-4\"");
        if (f != c->inFirst || n != c->inCount) structural = true;
        c->inFirst = f;
        c->inCount = n;
    }
    if (r.hasProperty("device") && (c->kind == Kind::Input || c->kind == Kind::Loopback)) {
        const String id = r["device"].toString();
        bool found = id.isEmpty();
        for (auto& dv : win::listDevices(c->kind == Kind::Input)) found = found || s(dv.id) == id;
        if (!found) return fail("That device isn't connected.");
        if (c->kind == Kind::Loopback && id.isNotEmpty() && (id == model.monitor || id == monitorDevUsed || id == model.stream))
            return fail("Capturing the mixer's own output would loop it back on itself.");
        if (id != c->device && !r.hasProperty("inputs")) c->inFirst = -1, c->inCount = 2; // a new device starts with all its channels
        c->device = id;
        structural = true;
    }
    changed(structural);
    return ok();
}

String Engine::iconDataUri(const String& path) {
#if JUCE_WINDOWS
    const juce::File f(path);
    if (!juce::File::isAbsolutePath(path) || !f.existsAsFile() || !f.hasFileExtension("exe")) return {};
    juce::Image im = juce::detail::WindowingHelpers::createIconForFile(f);
    if (!im.isValid()) return {};
    if (im.getWidth() != 32 || im.getHeight() != 32) im = im.rescaled(32, 32, juce::Graphics::highResamplingQuality);
    juce::MemoryOutputStream mo;
    juce::PNGImageFormat png;
    if (!png.writeImageToStream(im, mo) || mo.getDataSize() > 64 * 1024) return {};
    return "data:image/png;base64," + juce::Base64::toBase64(mo.getData(), mo.getDataSize());
#else
    juce::ignoreUnused(path);
    return {};
#endif
}

// ---- MIDI -------------------------------------------------------------------------------------
void Engine::MidiIn::handleIncomingMidiMessage(juce::MidiInput* src, const juce::MidiMessage& m) {
    MidiMsg msg{src ? src->getName() : String(), -1, m.getChannel(), 0, 0};
    if (m.isController()) { msg.type = 0; msg.number = m.getControllerNumber(); msg.value = m.getControllerValue(); }
    else if (m.isNoteOn()) { msg.type = 1; msg.number = m.getNoteNumber(); msg.value = m.getVelocity(); }
    else if (m.isNoteOff()) { msg.type = 1; msg.number = m.getNoteNumber(); msg.value = 0; }
    else return;
    std::lock_guard<std::mutex> l(lock);
    if (queue.size() < 1024) queue.push_back(msg);
}

void Engine::applyControlSettings() {
    if (oscIn) oscIn->configure(model.oscPort, model.oscLan);
    if (serialIn) serialIn->configure(model.serialPorts, model.serialBaud);
    stateQueued = true;
}

void Engine::scanMidi() { // open every MIDI input (cheap, read-only); picks up devices plugged in later
    const auto devs = juce::MidiInput::getAvailableDevices();
    juce::StringArray names;
    for (auto& d : devs) names.add(d.name);
    if (names != midiNames) { // the set changed: start over
        for (auto& in : midiInputs) in->stop();
        midiInputs.clear();
        midiOpenIds.clear();
        midiNames = names;
        stateQueued = true;
    }
    // MIDI inputs are only opened while something uses them: a MIDI mapping, or the Hardware controls page
    // listening. Otherwise they stay closed (no reader threads, and other apps can have them).
    bool want = midiMonitor || midiLearn;
    for (auto& mm : model.midiMaps) want = want || mm.type <= 1;
    if (!want) {
        if (!midiInputs.empty()) {
            for (auto& in : midiInputs) in->stop();
            midiInputs.clear();
            midiOpenIds.clear();
            stateQueued = true;
        }
        if (!midiBusy.isEmpty()) { midiBusy.clear(); stateQueued = true; }
    }
    // Retry anything that didn't open last time: on Windows only one app can have a MIDI input open, so it
    // opens as soon as the other app lets go.
    juce::StringArray busy;
    for (auto& d : devs) {
        if (!want) break;
        if (midiOpenIds.contains(d.identifier)) continue;
        if (auto in = juce::MidiInput::openDevice(d.identifier, &midiIn)) {
            in->start();
            midiInputs.push_back(std::move(in));
            midiOpenIds.add(d.identifier);
        } else {
            busy.add(d.name);
        }
    }
    if (busy != midiBusy) {
        midiBusy = busy;
        stateQueued = true;
    }
    if (serialIn && !model.serialPorts.isEmpty()) serialIn->configure(model.serialPorts, model.serialBaud); // retries unplugged ports
    {
        auto now = listSerialPorts();
        bool same = now.size() == serialList.size();
        for (size_t i = 0; same && i < now.size(); ++i) same = now[i].port == serialList[i].port && now[i].name == serialList[i].name;
        if (!same) { serialList = std::move(now); stateQueued = true; }
    }
    if (duoHid) {
        duoHid->poll();
        if (duoHid->connected() != duoConnected) {
            duoConnected = duoHid->connected();
            stateQueued = true;
        }
    }
}

static float posToDbTaper(float p) { // the mixer's fader taper (same as the UI)
    static const float T[5][2] = {{0, -60}, {0.22f, -30}, {0.5f, -12}, {0.78f, 0}, {1, 12}};
    p = juce::jlimit(0.0f, 1.0f, p);
    for (int i = 1; i < 5; ++i)
        if (p <= T[i][0]) return T[i - 1][1] + (p - T[i - 1][0]) / (T[i][0] - T[i - 1][0]) * (T[i][1] - T[i - 1][1]);
    return 12;
}

void Engine::applyMidi(const MidiMap& mm, const MidiMsg& msg) {
    auto run = [&](var req) { command(req, Origin::Pipe); }; // same limits as Stream Deck keys
    auto obj = [](std::initializer_list<std::pair<const char*, var>> kv) {
        auto* o = new juce::DynamicObject();
        for (auto& [k, v] : kv) o->setProperty(k, v);
        return var(o);
    };
    juce::StringArray targets, mixes;
    targets.addTokens(mm.target, ",", "");
    targets.removeEmptyStrings();
    mixes.addTokens(mm.mix, ",", "");
    mixes.removeEmptyStrings();
    if (mixes.isEmpty()) mixes.add(mm.action == "mute" ? "all" : "monitor");
    // A mix output has no "all": expand it to every mix.
    auto masterMixes = [&] {
        if (!mixes.contains("all")) return mixes;
        juce::StringArray out;
        for (int i = 0; i < model.mixCount; ++i) out.add(model.mixes[i].id);
        return out;
    };
    auto setMute = [&](bool m) {
        for (auto& t : targets) {
            if (t == "__master") {
                for (auto& x : masterMixes()) run(obj({{"cmd", "master.mute"}, {"mix", x}, {"mute", m}}));
            } else {
                for (auto& x : mixes) run(obj({{"cmd", "channel.mute"}, {"id", t}, {"mix", x}, {"mute", m}}));
            }
        }
    };
    const bool press = msg.value > 0; // buttons and pads: act on press, ignore release
    if (mm.action == "mute" && msg.type == 3) { // the RODECaster reports the mute state itself: follow it
        setMute(msg.value > 0);
        return;
    }
    if (mm.action == "level" && (msg.type == 0 || msg.type == 2 || msg.type == 4 || msg.type == 6 || msg.type == 7)) {
        const float db = clampDb(posToDbTaper(float(msg.value) / 127.0f));
        for (auto& t : targets) {
            if (t == "__master") {
                for (auto& x : masterMixes()) run(obj({{"cmd", "master.level"}, {"mix", x}, {"db", db}}));
            } else {
                for (auto& x : mixes) run(obj({{"cmd", "channel.level"}, {"id", t}, {"mix", x}, {"db", db}}));
            }
        }
        return;
    }
    if (!press) return;
    if (mm.action == "mute") { // a button: if anything it controls is live, mute it all; otherwise unmute it all
        bool anyLive = false;
        for (auto& t : targets) {
            if (t == "__master") {
                for (auto& x : masterMixes()) {
                    const int i = model.mixIndex(x);
                    anyLive = anyLive || (i >= 0 && i < model.mixCount && !model.master[i].mute);
                }
            } else if (const ChannelModel* c = model.find(t)) {
                for (auto& x : mixes) {
                    const int i = model.mixIndex(x);
                    if (i == kAllMixes) anyLive = anyLive || !c->muted(model.mixCount);
                    else if (i >= 0 && i < model.mixCount) anyLive = anyLive || !c->mix[i].mute;
                }
            }
        }
        setMute(anyLive);
    } else if (mm.action == "preset") {
        run(obj({{"cmd", "preset.apply"}, {"id", targets.isEmpty() ? String() : targets[0]}}));
    } else if (mm.action == "fx") {
        for (auto& t : targets) run(obj({{"cmd", "chain.bypass"}, {"channel", t}}));
    } else if (mm.action == "switch") {
        run(obj({{"cmd", "monitor.switch"}}));
    }
}

void Engine::handleMidi() {
    std::vector<MidiMsg> msgs;
    {
        std::lock_guard<std::mutex> l(midiIn.lock);
        msgs.swap(midiIn.queue);
    }
    if (msgs.empty()) return;
    // Faders send a burst; only the last value of each control matters.
    std::vector<MidiMsg> last;
    for (auto& m : msgs) {
        // Continuous controls send bursts: keep the last value. Never fold a release into the press before it.
        auto it = std::find_if(last.begin(), last.end(), [&](const MidiMsg& x) {
            return x.device == m.device && x.type == m.type && x.channel == m.channel && x.number == m.number && x.address == m.address &&
                   (x.type == 0 || x.type == 2 || x.type == 4 || x.type == 6 || x.type == 7) && !(x.value > 0 && m.value == 0);
        });
        if (it != last.end()) *it = m;
        else last.push_back(m);
    }
    for (auto& m : last) {
        if (emit && (midiMonitor || midiLearn)) {
            auto* o = new juce::DynamicObject();
            o->setProperty("device", m.device);
            static const char* const types[] = {"cc", "note", "usb", "usbmute", "axis", "button", "osc", "serial"};
            o->setProperty("type", types[juce::jlimit(0, 7, m.type)]);
            if (m.address.isNotEmpty()) o->setProperty("address", m.address);
            o->setProperty("channel", m.channel);
            o->setProperty("number", m.number);
            o->setProperty("value", m.value);
            o->setProperty("learn", midiLearn);
            emit("midi", var(o));
        }
        if (midiLearn) { // the next control you touch is the one being mapped; it doesn't act yet
            midiLearn = false;
            continue;
        }
        for (auto& mm : model.midiMaps)
            if ((mm.device.isEmpty() || mm.device == m.device) && mm.type == m.type && mm.channel == m.channel && mm.number == m.number && mm.address == m.address) applyMidi(mm, m);
    }
}

juce::var Engine::cmdMix(const String& cmd, const juce::var& r) {
    if (cmd == "monitor.switch") { // Stream Deck: flip Me between two devices (headphones <-> speakers)
        String a = model.monitor.isNotEmpty() ? model.monitor : s(win::defaultDevice(false));
        const String b = model.monitorAlt;
        if (b.isEmpty()) return fail("Pick a second Me device first (Outputs, Me, Switch to).");
        bool found = false;
        for (auto& d : win::listDevices(false)) found = found || s(d.id) == b;
        if (!found) return fail("The other Me device isn't connected.");
        for (int m = 0; m < model.mixCount; ++m) model.mixes[m].outputs.removeString(b);
        if (model.stream == b) return fail("That device plays the Stream mix.");
        model.monitorAlt = a;
        model.monitor = b;
        openOutputs();
        changed(false);
        const String n = s(win::deviceName(w(b)));
        return okLabel(n.isNotEmpty() ? n.toUpperCase().substring(0, 12) : String("SWITCHED"));
    }
    if (cmd == "mix.add") {
        if (model.mixCount >= kMaxMixes) return fail("That's the maximum of " + String(kMaxMixes) + " mixes.");
        String name = cleanName(r["name"].toString());
        if (name.isEmpty()) name = "Mix " + String(model.mixCount + 1);
        if (model.mixIndex(name) >= 0) return fail("There's already a mix called " + name);
        const int k = model.mixCount;
        MixDef d;
        d.id = newId("mix");
        d.name = name;
        static const juce::StringArray icons{"chat", "video", "broadcast", "headphones", "speaker", "game", "music"};
        if (icons.contains(r["icon"].toString())) d.icon = r["icon"].toString();
        model.mixes[k] = d;
        model.master[k] = {};
        for (auto& c : model.channels) c.mix[k] = c.mix[Stream]; // starts as a copy of Stream
        for (auto& p : presets)
            for (auto& c : p.channels) c.mix[k] = c.mix[Stream];
        model.mixCount = k + 1;
        openOutputs();
        changed(false);
        auto* o = new juce::DynamicObject();
        o->setProperty("id", d.id);
        return ok(var(o));
    }
    const int k = model.mixIndex(r["mix"].toString());
    if (k < 0 || k == kAllMixes || k >= model.mixCount) return fail("No such mix");
    if (cmd == "mix.rename") {
        if (k < 2) return fail("Me and Stream keep their names.");
        const String name = cleanName(r["name"].toString());
        if (name.isEmpty()) return fail("Give the mix a name.");
        const int other = model.mixIndex(name);
        if (other >= 0 && other != k) return fail("There's already a mix called " + name);
        model.mixes[k].name = name;
        changed(false);
        return ok();
    }
    if (cmd == "mix.remove") {
        if (k < 2) return fail("Me and Stream can't be removed.");
        for (int m = k; m + 1 < model.mixCount; ++m) { // shift the later mixes down a slot
            model.mixes[m] = model.mixes[m + 1];
            model.master[m] = model.master[m + 1];
            for (auto& c : model.channels) c.mix[m] = c.mix[m + 1];
            for (auto& p : presets) {
                p.master[m] = p.master[m + 1];
                for (auto& c : p.channels) c.mix[m] = c.mix[m + 1];
            }
        }
        --model.mixCount;
        model.mixes[model.mixCount] = {};
        savePresets();
        openOutputs();
        changed(false);
        return ok();
    }
    const String id = r["id"].toString();
    bool connected = false;
    for (auto& d : win::listDevices(false)) connected = connected || s(d.id) == id;
    if (cmd == "output.add") {
        if (!connected) return fail("That device isn't connected.");
        if (id == model.sink) return fail("That's the device apps play into.");
        if (id == model.monitor || id == monitorDevUsed) return fail("That's your Me device.");
        if (id == model.stream) return fail("That device plays the Stream mix.");
        for (int m = 0; m < model.mixCount; ++m)
            if (m != k && model.mixes[m].outputs.contains(id)) model.mixes[m].outputs.removeString(id); // transfer it
        if (model.mixes[k].outputs.contains(id)) return ok();
        if (model.mixes[k].outputs.size() >= kMaxOutputsPerMix) return fail("A mix can play on up to " + String(kMaxOutputsPerMix) + " extra devices.");
        if (model.monitorAlt == id) model.monitorAlt = {};
        model.mixes[k].outputs.add(id);
        openOutputs();
        changed(false);
        return ok();
    }
    if (cmd == "output.remove") {
        model.mixes[k].outputs.removeString(id);
        openOutputs();
        changed(false);
        return ok();
    }
    return fail("Unknown command: " + cmd);
}

juce::var Engine::cmdLevel(const juce::var& r, bool mute) {
    ChannelModel* c = model.find(r["id"].toString());
    if (!c) return fail("No such channel");
    const int mix = model.mixIndex(r["mix"].toString());
    if (mix < 0) return fail("mix: monitor, stream, a mix name, or all");
    const int from = mix == kAllMixes ? 0 : mix, to = mix == kAllMixes ? model.mixCount - 1 : mix;
    if (mute) {
        bool m;
        const bool target = flag(r, "mute", m) ? m : !(mix == kAllMixes ? c->muted(model.mixCount) : c->mix[mix].mute);
        for (int i = from; i <= to; ++i) c->mix[i].mute = target;
        changed(false);
        return okLabel(labelMute(*c, mix));
    }
    double d;
    const bool abs = num(r, "db", d);
    double delta = 0;
    if (!abs && !num(r, "delta", delta)) return fail("db or delta required");
    for (int i = from; i <= to; ++i) c->mix[i].db = clampDb(abs ? float(d) : c->mix[i].db + float(juce::jlimit(-12.0, 12.0, delta)));
    changed(false);
    return okLabel(dbLabel(c->mix[from].db));
}

void Engine::rememberApp(const String& exe) {
    if (exe.isEmpty() || model.knownApps.contains(exe)) return;
    if (model.knownApps.size() >= limits::maxKnownApps) model.knownApps.remove(0); // forget the oldest
    model.knownApps.add(exe);
}

/** Best guess for where a newly seen app belongs: an apps channel whose icon or name matches its kind. */
String Engine::channelFor(const AppInfo& a) const {
    String sys;
    for (auto& c : model.channels)
        if (c.kind == Kind::System) sys = c.id;
    const String own = model.channelForApp(a.exe);
    if (own != sys) return own;
    for (auto& l : a.launchers) { // you added the launcher: what it starts goes there too
        const String viaLauncher = model.channelForApp(l);
        if (viaLauncher != sys) return viaLauncher;
    }
    return own;
}

String Engine::suggestChannel(const AppInfo& a) const {
    static const std::vector<std::pair<const char*, juce::StringArray>> byName = {
        {"chat", {"discord", "discordptb", "discordcanary", "vesktop", "teamspeak", "ts3client_win64", "ts3client_win32", "slack", "zoom", "ms-teams", "teams",
                  "skype", "mumble", "element", "signal", "whatsapp", "telegram", "guilded", "webex", "ciscocollabhost"}},
        {"music", {"spotify", "itunes", "applemusic", "tidal", "deezer", "foobar2000", "musicbee", "aimp", "winamp", "amazon music", "qobuz", "plexamp",
                   "youtube music desktop app", "pandora", "soundcloud"}},
        {"browser", {"chrome", "msedge", "firefox", "brave", "opera", "vivaldi", "arc", "librewolf", "waterfox", "zen", "floorp", "thorium", "chromium"}},
        {"game", {"cs2", "dota2", "valorant-win64-shipping", "league of legends", "fortniteclient-win64-shipping", "overwatch", "rocketleague", "r5apex",
                  "eldenring", "gta5", "gtav", "minecraft.windows", "robloxplayerbeta", "cod", "destiny2", "rainbowsix", "eafc25", "eafc26"}},
    };
    static const juce::StringArray gameFolders = {"\\steamapps\\common\\", "\\epic games\\", "\\riot games\\", "\\xboxgames\\", "\\gog galaxy\\games\\",
                                                  "\\gog games\\", "\\ea games\\", "\\ubisoft game launcher\\games\\", "\\windowsapps\\microsoft.minecraft"};
    const String stem = a.exe.upToLastOccurrenceOf(".exe", false, true);
    String kind;
    for (auto& [k, names] : byName)
        if (names.contains(stem)) kind = k;
    if (kind.isEmpty())
        for (auto& f : gameFolders)
            if (a.path.contains(f)) kind = "game";
    if (kind.isEmpty()) return {};
    for (auto& c : model.channels)
        if (c.kind == Kind::Apps && c.icon == kind) return c.id;
    for (auto& c : model.channels)
        if (c.kind == Kind::Apps && c.name.containsIgnoreCase(kind)) return c.id;
    return {};
}

juce::var Engine::cmdAppAssign(const String& exe, const String& channel) {
    if (exe.isEmpty()) return fail("exe: an app file name like discord.exe");
    ChannelModel* target = model.find(channel);
    if (!target || (target->kind != Kind::Apps && target->kind != Kind::System)) return fail("Apps can go on an apps channel or System.");
    rememberApp(exe);
    for (auto& c : model.channels) c.apps.removeString(exe);
    if (target->kind == Kind::Apps) {
        if (target->apps.size() >= limits::maxApps) return fail("That channel is full.");
        target->apps.add(exe);
    }
    for (auto& a : apps) a.channel = channelFor(a);
    for (auto& a : elsewhere) a.channel = model.channelForApp(a.exe);
    syncSources();
    rebuildGraph();
    changed(false);
    return okLabel(target->name.toUpperCase());
}

juce::var Engine::cmdAppCycle(const String& exe) {
    if (exe.isEmpty()) return fail("exe: an app file name like discord.exe");
    std::vector<const ChannelModel*> order;
    for (auto& c : model.channels)
        if (c.kind == Kind::Apps || c.kind == Kind::System) order.push_back(&c);
    if (order.empty()) return fail("No app channels");
    const String cur = model.channelForApp(exe);
    size_t i = 0;
    while (i < order.size() && order[i]->id != cur) ++i;
    const String next = order[(i + 1) % order.size()]->id;
    return cmdAppAssign(exe, next);
}

juce::var Engine::cmdPlugin(const String& cmd, const juce::var& r) {
    if (cmd == "plugin.scan") {
        if (host->isScanning()) return fail("Already scanning");
        host->scan(model.pluginFolders, [this](int found, int failedCount) {
            if (emit) {
                auto* o = new juce::DynamicObject();
                o->setProperty("found", found);
                o->setProperty("failed", failedCount);
                emit("scanDone", var(o));
            }
            changed(true); // plugins that failed to load before may load now
        });
        stateQueued = true;
        return ok();
    }
    if (cmd == "plugin.folders") {
        juce::StringArray folders;
        if (auto* arr = r["folders"].getArray())
            for (auto& f : *arr) {
                const String p = f.toString();
                if (!juce::File::isAbsolutePath(p) || !juce::File(p).isDirectory()) return fail("Not a folder: " + p.substring(0, 120));
                if (folders.size() < 16) folders.addIfNotAlreadyThere(juce::File(p).getFullPathName());
            }
        model.pluginFolders = folders;
        changed(false);
        return ok();
    }

    if (cmd == "chain.bypass") { // all effects on a channel on/off
        ChannelModel* ch = model.find(r["channel"].toString());
        if (!ch || ch->plugins.empty()) return fail("No effects on that channel");
        bool b;
        const bool allOff = std::all_of(ch->plugins.begin(), ch->plugins.end(), [](const PluginModel& x) { return x.bypass; });
        const bool target = flag(r, "bypass", b) ? b : !allOff;
        bool structural = false;
        for (auto& pm : ch->plugins) {
            pm.bypass = target;
            if (!target) structural = quarantine.erase(pm.uid) > 0 || structural;
        }
        changed(structural);
        return okLabel(target ? "OFF" : "ON");
    }
    if (cmd == "chain.reload") { // restart a channel's effects host after a crash, with the culprit switched off
        ChannelModel* ch = model.find(r["channel"].toString());
        if (!ch || ch->plugins.empty()) return fail("No effects on that channel");
        auto it = fx.find(ch->id);
        String culprit;
        if (it != fx.end()) {
            culprit = it->second.culpritUid;
            it->second.chain.reset();
        }
        for (auto& pm : ch->plugins)
            if (pm.uid == culprit) {
                pm.bypass = true;
                quarantine.insert(pm.uid);
            }
        for (auto& pm : ch->plugins) slotErrors.erase(pm.uid);
        changed(true);
        return okLabel("OK");
    }
    if (cmd == "chain.copy") { // copy one channel's effects (with their settings) onto another
        ChannelModel* from = model.find(r["from"].toString());
        ChannelModel* to = model.find(r["to"].toString());
        if (!from || !to) return fail("No such channel");
        if (from == to) return fail("Pick a different channel to paste into.");
        if (from->plugins.empty()) return fail("Nothing to copy: that channel has no effects.");
        const bool replace = r["mode"].toString() == "replace";
        refreshStates();
        std::vector<PluginModel> copies;
        for (auto pm : from->plugins) {
            pm.uid = newId("fx");
            copies.push_back(std::move(pm));
        }
        if (replace) to->plugins.clear();
        if (int(to->plugins.size() + copies.size()) > limits::maxPlugins) return fail("That would put more than " + String(limits::maxPlugins) + " effects on " + to->name + ".");
        for (auto& pm : copies) to->plugins.push_back(std::move(pm));
        changed(true);
        return okLabel(String(int(copies.size())));
    }

    // Find the slot by uid (and its channel), or by channel + plugin name for Stream Deck keys.
    ChannelModel* c = nullptr;
    PluginModel* p = nullptr;
    const String uid = r["uid"].toString(), chId = r["channel"].toString(), name = r["name"].toString();
    for (auto& ch : model.channels)
        for (auto& pm : ch.plugins)
            if ((uid.isNotEmpty() && pm.uid == uid) || (uid.isEmpty() && name.isNotEmpty() && ch.id == chId && pm.name.equalsIgnoreCase(name))) {
                c = &ch;
                p = &pm;
            }

    if (cmd == "fx.set") { // built-in effect settings (partial updates are merged)
        if (!c || !p) return fail("No such effect");
        const fx::EffectSpec* spec = fx::find(p->pluginId);
        if (!spec) return fail("Only built-in effects have settings here. Open the plugin's own window instead.");
        if (!r["params"].isObject()) return fail("params: an object of setting -> number");
        juce::var cur = juce::JSON::parse(p->state);
        if (!cur.isObject()) cur = fx::defaults(*spec);
        if (auto* in = r["params"].getDynamicObject())
            for (auto& kv : in->getProperties()) cur.getDynamicObject()->setProperty(kv.name, kv.value);
        const juce::var clean = fx::sanitize(*spec, cur);
        p->state = juce::JSON::toString(clean, true);
        if (auto f = fx.find(c->id); f != fx.end() && f->second.chain && f->second.chain->isAlive()) {
            auto* q = new juce::DynamicObject();
            q->setProperty("cmd", "setParams");
            q->setProperty("uid", p->uid);
            q->setProperty("params", clean);
            f->second.chain->control(var(q), 2000);
        }
        dirty = true;
        stateQueued = true;
        return ok();
    }
    if (cmd == "plugin.add") {
        ChannelModel* ch = model.find(chId);
        if (!ch) return fail("No such channel");
        if (int(ch->plugins.size()) >= limits::maxPlugins) return fail("That channel already has the maximum number of effects.");
        PluginModel pm;
        pm.uid = newId("fx");
        pm.pluginId = r["pluginId"].toString().substring(0, 512);
        if (const fx::EffectSpec* spec = fx::find(pm.pluginId)) {
            pm.name = String(spec->name);
            for (int n = 2; std::any_of(ch->plugins.begin(), ch->plugins.end(), [&](const PluginModel& x) { return x.name.equalsIgnoreCase(pm.name); }); ++n)
                pm.name = String(spec->name) + " " + String(n); // unique, so Stream Deck keys can name it
            pm.state = juce::JSON::toString(fx::defaults(*spec), true);
        } else {
            auto desc = host->known.getTypeForIdentifierString(pm.pluginId);
            if (!desc) return fail("Unknown plugin. Scan for plugins first.");
            pm.name = cleanName(desc->name);
        }
        double idx = -1;
        num(r, "index", idx);
        const int at = idx < 0 ? int(ch->plugins.size()) : juce::jlimit(0, int(ch->plugins.size()), int(idx));
        ch->plugins.insert(ch->plugins.begin() + at, pm);
        changed(true);
        if (auto e = slotErrors.find(pm.uid); e != slotErrors.end()) {
            const String err = e->second;
            ch = model.find(chId);
            ch->plugins.erase(std::remove_if(ch->plugins.begin(), ch->plugins.end(), [&](const PluginModel& x) { return x.uid == pm.uid; }), ch->plugins.end());
            changed(true);
            return fail(err);
        }
        auto* o = new juce::DynamicObject();
        o->setProperty("uid", pm.uid);
        return ok(var(o));
    }
    if (!c || !p) return fail("No such effect");
    if (cmd == "plugin.remove") {
        const String u = p->uid;
        c->plugins.erase(std::remove_if(c->plugins.begin(), c->plugins.end(), [&](const PluginModel& x) { return x.uid == u; }), c->plugins.end());
        changed(true);
        return ok();
    }
    if (cmd == "plugin.move") {
        double idx = 0;
        if (!num(r, "index", idx)) return fail("index required");
        PluginModel copy = *p;
        c->plugins.erase(std::remove_if(c->plugins.begin(), c->plugins.end(), [&](const PluginModel& x) { return x.uid == copy.uid; }), c->plugins.end());
        const int at = juce::jlimit(0, int(c->plugins.size()), int(idx));
        c->plugins.insert(c->plugins.begin() + at, copy);
        changed(true);
        return ok();
    }
    if (cmd == "plugin.bypass") {
        bool b;
        p->bypass = flag(r, "bypass", b) ? b : !p->bypass;
        changed(!p->bypass && quarantine.erase(p->uid) > 0); // switching a crashed effect back on loads it again
        return okLabel(p->bypass ? "OFF" : "ON");
    }
    if (cmd == "plugin.rename") { // custom names also work for Stream Deck keys (the Effects key shows them)
        const String n = cleanName(r["newName"].toString());
        if (n.isEmpty()) return fail("Give the effect a name.");
        for (auto& pm : c->plugins)
            if (&pm != p && pm.name.equalsIgnoreCase(n)) return fail("This channel already has an effect called " + n);
        p->name = n;
        if (auto f = fx.find(c->id); f != fx.end() && f->second.chain && f->second.chain->isAlive()) {
            auto* t = new juce::DynamicObject();
            t->setProperty("cmd", "title");
            t->setProperty("uid", p->uid);
            t->setProperty("title", n + "  |  " + c->name);
            f->second.chain->control(var(t), 2000);
        }
        changed(false);
        return ok();
    }
    if (cmd == "plugin.editor") {
        if (fx::isBuiltin(p->pluginId)) return fail("Built-in effects open in the effects panel.");
        auto f = fx.find(c->id);
        if (f == fx.end() || !f->second.chain || !f->second.chain->isAlive()) return fail("That effect isn't running. Click Reload.");
        if (auto e = slotErrors.find(p->uid); e != slotErrors.end()) return fail(e->second);
        auto* q = new juce::DynamicObject();
        q->setProperty("cmd", "editor");
        q->setProperty("uid", p->uid);
        q->setProperty("title", p->name + "  |  " + c->name);
        f->second.chain->allowForeground();
        const var res = f->second.chain->control(var(q), 15000);
        if (!bool(res["ok"])) return fail(res["error"].toString().substring(0, 300));
        return okLabel("OK");
    }
    return fail("Unknown command: " + cmd);
}

juce::var Engine::cmdPreset(const String& cmd, const juce::var& r) {
    const String id = r["id"].toString();
    auto findPreset = [&](const String& key) -> Preset* {
        for (auto& p : presets)
            if (p.id == key) return &p;
        for (auto& p : presets)
            if (p.name.equalsIgnoreCase(key)) return &p;
        return nullptr;
    };

    if (cmd == "preset.save") {
        // New preset from the current mix, or overwrite an existing one with the current mix.
        Preset* existing = id.isNotEmpty() ? findPreset(id) : nullptr;
        if (id.isNotEmpty() && !existing) return fail("No such preset");
        if (!existing && int(presets.size()) >= limits::maxPresets) return fail("That's the maximum number of presets.");
        String name = cleanName(r["name"].toString());
        if (name.isEmpty()) name = existing ? existing->name : String();
        if (name.isEmpty()) return fail("Give the preset a name.");
        for (auto& p : presets)
            if (&p != existing && p.name.equalsIgnoreCase(name)) return fail("There's already a preset called " + name);
        const Model full = withPluginStates();
        Preset p;
        p.id = existing ? existing->id : newId("p");
        p.name = name;
        p.channels = full.channels;
        for (int m = 0; m < MixCount; ++m) p.master[m] = full.master[m];
        if (existing) *existing = p;
        else presets.push_back(p);
        savePresets();
        model.activePreset = p.id;
        changed(false);
        auto* o = new juce::DynamicObject();
        o->setProperty("id", p.id);
        return ok(var(o));
    }
    Preset* p = findPreset(id.isNotEmpty() ? id : r["name"].toString());
    if (!p) return fail("No such preset");
    if (cmd == "preset.rename") {
        const String name = cleanName(r["name"].toString());
        if (name.isEmpty()) return fail("Give the preset a name.");
        for (auto& x : presets)
            if (&x != p && x.name.equalsIgnoreCase(name)) return fail("There's already a preset called " + name);
        p->name = name;
        savePresets();
        stateQueued = true;
        return ok();
    }
    if (cmd == "preset.delete") {
        const String pid = p->id;
        presets.erase(std::remove_if(presets.begin(), presets.end(), [&](const Preset& x) { return x.id == pid; }), presets.end());
        if (model.activePreset == pid) model.activePreset = {};
        savePresets();
        changed(false);
        return ok();
    }
    if (cmd == "preset.apply") {
        std::vector<ChannelModel> next = p->channels;
        for (auto& c : next) {
            const ChannelModel* cur = model.find(c.id);
            if (cur && cur->kind == c.kind && (c.kind == Kind::Input || c.kind == Kind::Loopback)) c.device = cur->device; // keep your hardware
            if (cur && c.kind == Kind::Input) // never unmute (or mute) your mic for anyone listening
                for (int m = 1; m < model.mixCount; ++m) c.mix[m].mute = cur->mix[m].mute;
        }
        // Every effect gets the preset's settings (syncPlugins sends them to the hosts).
        for (auto& c : next)
            for (auto& pm : c.plugins)
                if (pm.state.isNotEmpty()) pendingState[pm.uid] = pm.state;
        model.channels = std::move(next);
        if (!model.system()) {
            ChannelModel sys;
            sys.id = model.find("system") ? newId("system") : String("system");
            sys.name = "System";
            sys.kind = Kind::System;
            sys.icon = "system";
            model.channels.push_back(sys);
        }
        for (int m = 0; m < MixCount; ++m) model.master[m] = p->master[m];
        model.activePreset = p->id;
        for (auto& a : apps) a.channel = channelFor(a);
        for (auto& a : elsewhere) a.channel = model.channelForApp(a.exe);
        changed(true);
        return okLabel(p->name.toUpperCase());
    }
    return fail("Unknown command: " + cmd);
}

juce::var Engine::cmdStatus(const juce::var& r) {
    const String what = r["what"].toString();
    if (what == "preset") {
        for (auto& p : presets)
            if (p.id == model.activePreset) return okLabel(p.name.toUpperCase() + (presetMatches() ? "" : "*"));
        return okLabel("-");
    }
    if (what == "app") {
        const String exe = cleanExe(r["exe"].toString());
        const ChannelModel* c = model.find(model.channelForApp(exe));
        return okLabel(c ? c->name.toUpperCase() : "-");
    }
    if (what == "master") {
        const int mix = model.mixIndex(r["mix"].toString());
        if (mix < 0 || mix >= model.mixCount) return fail("mix: monitor, stream or a mix name");
        return okLabel(model.master[mix].mute ? "MUTED" : dbLabel(model.master[mix].db));
    }
    const ChannelModel* c = model.find(r["id"].toString());
    if (!c) return fail("No such channel");
    const int mix = model.mixIndex(r["mix"].toString());
    if (mix < 0) return fail("mix: monitor, stream, a mix name, or all");
    if (what == "mute") return okLabel(labelMute(*c, mix));
    if (what == "level") return okLabel(dbLabel(c->mix[mix == kAllMixes ? 0 : mix].db));
    if (what == "plugin") {
        for (auto& p : c->plugins)
            if (p.name.equalsIgnoreCase(r["name"].toString())) return okLabel(p.bypass ? "OFF" : "ON");
        return fail("No such effect");
    }
    return fail("what: mute, level, plugin, app, preset or master");
}

} // namespace jm
