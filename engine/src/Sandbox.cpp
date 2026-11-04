#include "Sandbox.h"

#include "PluginHost.h"
#include "fx/Dsp.h"

#include <thread>

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX // keep windows.h from defining min/max macros
 #endif
 #include <windows.h>
 #include <avrt.h>
#endif

namespace jm::sandbox {

namespace {
juce::var failVar(const juce::String& msg) {
    auto* o = new juce::DynamicObject();
    o->setProperty("ok", false);
    o->setProperty("error", msg);
    return juce::var(o);
}
} // namespace

// =============================================================================================
// Engine side
// =============================================================================================
std::shared_ptr<Chain> Chain::start(juce::String& error) {
    std::shared_ptr<Chain> c(new Chain());
    const std::string t = ipc::randomToken();
    c->audioMem = ipc::SharedMemory::open(t + "-a", sizeof(AudioArea), true);
    c->ctlMem = ipc::SharedMemory::open(t + "-c", kCtlBytes, true);
    c->go = ipc::Event::open(t + "-go", true);
    c->doneEv = ipc::Event::open(t + "-done", true);
    c->ctlGo = ipc::Event::open(t + "-cgo", true);
    c->ctlDone = ipc::Event::open(t + "-cdone", true);
    if (!c->audioMem || !c->ctlMem || !c->go || !c->doneEv || !c->ctlGo || !c->ctlDone) {
        error = "Couldn't set up the effects sandbox.";
        return nullptr;
    }
    c->audio = new (c->audioMem->data()) AudioArea();
    c->audio->current = -1;
    c->audio->loading = -1;
    c->ctl = static_cast<CtlArea*>(c->ctlMem->data());
    new (c->ctl) CtlArea();
    c->audio->magic = kMagic;

    const juce::File self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    c->child = std::make_unique<juce::ChildProcess>();
    if (!c->child->start(juce::StringArray{self.getFullPathName(), "--fx-host", juce::String(t), juce::String(ipc::currentPid())}, 0)) {
        error = "Couldn't start the effects sandbox.";
        return nullptr;
    }
    // Wait for the host to attach (it writes its pid).
    for (int i = 0; i < 500 && c->audio->hostPid.load() == 0; ++i) {
        if (!c->child->isRunning()) break;
        juce::Thread::sleep(10);
    }
    if (c->audio->hostPid.load() == 0) {
        c->kill();
        error = "The effects sandbox didn't start.";
        return nullptr;
    }
    return c;
}

Chain::~Chain() { kill(); }

void Chain::kill() {
    dead = true; // the audio thread stops handing blocks over
    if (!child) return;
    if (audio) {
        audio->quit = 1;
        if (go) go->signal();
        if (ctlGo) ctlGo->signal();
    }
    if (child->isRunning() && !child->waitForProcessToFinish(800)) child->kill();
    child.reset();
}

void Chain::fail() {
    if (dead.load()) return;
    if (audio) {
        const int cur = audio->current.load();
        lastCulprit = cur >= 0 ? cur : audio->loading.load();
    }
    if (child && child->isRunning()) child->kill();
    kill();
}

void Chain::begin(const float* L, const float* R) {
    pending = false;
    if (dead.load(std::memory_order_relaxed)) return;
    if (inFlight) {
        if (audio->done.load(std::memory_order_acquire) != sent) {
            lateStreak.fetch_add(1, std::memory_order_relaxed);
            lateTotal.fetch_add(1, std::memory_order_relaxed); // still busy with an older block
            return;
        }
        inFlight = false; // it finished late; that result was already dropped
    }
    std::memcpy(audio->audio[0], L, sizeof(float) * kBlock);
    std::memcpy(audio->audio[1], R, sizeof(float) * kBlock);
    ++sent;
    audio->req.store(sent, std::memory_order_release);
    go->signal();
    inFlight = pending = true;
}

bool Chain::finish(float* L, float* R, double deadlineMs) {
    if (!pending) return false;
    pending = false;
    for (;;) {
        if (audio->done.load(std::memory_order_acquire) == sent) {
            std::memcpy(L, audio->audio[0], sizeof(float) * kBlock);
            std::memcpy(R, audio->audio[1], sizeof(float) * kBlock);
            inFlight = false;
            lateStreak.store(0, std::memory_order_relaxed);
            return true;
        }
        const double left = deadlineMs - juce::Time::getMillisecondCounterHiRes();
        if (left <= 0.0 || dead.load(std::memory_order_relaxed)) {
            lateStreak.fetch_add(1, std::memory_order_relaxed);
            lateTotal.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        // Sleep in 1 ms steps while there's room, then yield for the last stretch, so a late effects host
        // costs this channel one dry block but never makes the whole mix late (a single long wait could
        // overshoot by a timer tick, up to 15.6 ms on Windows, and starve the output).
        if (left > 2.5) doneEv->wait(1);
        else std::this_thread::yield();
    }
}

void Chain::readTelemetry(int slot, float* out) const {
    if (!audio || slot < 0 || slot >= kMaxSlots) return;
    auto* t = audio->tele[slot];
    for (int i = 0; i < fx::tele::kSize; ++i) {
        const bool peak = i == fx::tele::kIn || i == fx::tele::kOut || i == fx::tele::kGr;
        out[i] = peak ? t[i].exchange(0.0f, std::memory_order_relaxed) : t[i].load(std::memory_order_relaxed);
    }
}

void Chain::allowForeground() {
#ifdef _WIN32
    if (const uint32_t pid = hostPid()) AllowSetForegroundWindow(DWORD(pid));
#endif
}

bool Chain::isAlive() {
    if (dead.load()) return false;
    if (child && child->isRunning()) return true;
    if (audio) {
        const int cur = audio->current.load();
        lastCulprit = cur >= 0 ? cur : audio->loading.load();
    }
    kill();
    return false;
}

juce::var Chain::control(const juce::var& request, int timeoutMs) {
    const juce::ScopedLock sl(ctlLock);
    if (!isAlive()) return failVar("The effects host isn't running.");
    const juce::String json = juce::JSON::toString(request, true);
    const size_t n = json.getNumBytesAsUTF8();
    if (n >= kCtlBytes - sizeof(CtlArea)) return failVar("That plugin's settings are too large to send.");
    std::memcpy(ctl->data, json.toRawUTF8(), n);
    ctl->len.store(uint32_t(n), std::memory_order_relaxed);
    const uint64_t id = ctl->req.load() + 1;
    ctl->req.store(id, std::memory_order_release);
    ctlGo->signal();
    const auto until = juce::Time::getMillisecondCounter() + uint32_t(timeoutMs);
    while (ctl->done.load(std::memory_order_acquire) != id) {
        if (!isAlive()) return failVar("The effects host stopped.");
        if (juce::Time::getMillisecondCounter() > until) return failVar("The effects host didn't answer.");
        ctlDone->wait(50);
    }
    const uint32_t len = std::min<uint32_t>(ctl->len.load(), uint32_t(kCtlBytes - sizeof(CtlArea)));
    return juce::JSON::parse(juce::String::fromUTF8(ctl->data, int(len)));
}

// =============================================================================================
// Host side (runs in the --fx-host process)
// =============================================================================================
namespace {

struct HostSlot {
    juce::String uid, pluginId;
    std::shared_ptr<PluginSlot> slot;
    fx::BuiltinProcessor* builtin = nullptr; // set when slot holds one of our own effects
    std::unique_ptr<PluginWindow> window;
    std::unique_ptr<juce::AudioProcessorListener> listener;
    ~HostSlot() {
        window.reset(); // editor goes before the plugin
        if (slot && slot->instance && listener) slot->instance->removeListener(listener.get());
    }
};

struct ChangeListener final : juce::AudioProcessorListener {
    explicit ChangeListener(std::atomic<uint32_t>& c) : changes(c) {}
    void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override { changes.fetch_add(1, std::memory_order_relaxed); }
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& d) override {
        if (d.parameterInfoChanged || d.programChanged || d.nonParameterStateChanged) changes.fetch_add(1, std::memory_order_relaxed);
    }
    std::atomic<uint32_t>& changes;
};

class Host : private juce::Timer {
public:
    Host(std::string token, uint32_t parent, std::function<void()> stop) : t(std::move(token)), parentPid(parent), stopLoop(std::move(stop)) {}

    bool open() {
        audioMem = ipc::SharedMemory::open(t + "-a", sizeof(AudioArea), false);
        ctlMem = ipc::SharedMemory::open(t + "-c", kCtlBytes, false);
        go = ipc::Event::open(t + "-go", false);
        doneEv = ipc::Event::open(t + "-done", false);
        ctlGo = ipc::Event::open(t + "-cgo", false);
        ctlDone = ipc::Event::open(t + "-cdone", false);
        if (!audioMem || !ctlMem || !go || !doneEv || !ctlGo || !ctlDone) return false;
        audio = static_cast<AudioArea*>(audioMem->data());
        ctl = static_cast<CtlArea*>(ctlMem->data());
        if (audio->magic.load() != kMagic) return false;
        formats.addFormat(new juce::VST3PluginFormat());
        audioThread = std::thread([this] { audioLoop(); });
        ctlThread = std::thread([this] { ctlLoop(); });
        audio->hostPid = ipc::currentPid();
        startTimerHz(30); // EQ analyzer
        return true;
    }

    ~Host() override { // message thread
        stopTimer();
        *alive = false;
        quitting = true;
        if (audioThread.joinable()) audioThread.join();
        if (ctlThread.joinable()) ctlThread.join();
        slots.clear(); // both threads are gone, so no lock needed
    }

private:
    void timerCallback() override {
        if (!audio->wantSpectrum.load(std::memory_order_relaxed)) return;
        float bands[dsp::Spectrum::kBands];
        for (size_t i = 0; i < slots.size(); ++i)
            if (auto* b = slots[i]->builtin; b && b->hasSpectrum()) {
                b->computeSpectrum(bands);
                for (int j = 0; j < dsp::Spectrum::kBands; ++j) audio->tele[i][fx::tele::kSpec + j].store(bands[j], std::memory_order_relaxed);
            }
    }

    bool shouldQuit() const { return quitting || audio->quit.load() != 0 || !ipc::processAlive(parentPid); }

    void requestStop() {
        if (stopRequested.exchange(true)) return;
        juce::MessageManager::callAsync([s = stopLoop] { s(); });
    }

    void audioLoop() {
#ifdef _WIN32
        DWORD taskIndex = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
        if (!mmcss) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif
        juce::AudioBuffer<float> buf(2, kBlock), mono(1, kBlock);
        juce::MidiBuffer midi;
        midi.ensureSize(256);
        while (!quitting) {
            if (!go->wait(100)) {
                if (shouldQuit()) break;
                continue;
            }
            if (audio->quit.load()) break;
            const uint64_t r = audio->req.load(std::memory_order_acquire);
            buf.copyFrom(0, 0, audio->audio[0], kBlock);
            buf.copyFrom(1, 0, audio->audio[1], kBlock);
            {
                const juce::SpinLock::ScopedLockType sl(chainLock);
                const uint32_t bypass = audio->bypassMask.load(std::memory_order_relaxed);
                juce::ScopedNoDenormals nd;
                for (size_t i = 0; i < slots.size(); ++i) {
                    if ((bypass >> i) & 1u) continue;
                    PluginSlot* p = slots[i]->slot.get();
                    if (!p || !p->instance) continue;
                    audio->current.store(int32_t(i), std::memory_order_relaxed);
                    midi.clear();
                    if (p->channels == 1) {
                        float* m = mono.getWritePointer(0);
                        const float* l = buf.getReadPointer(0);
                        const float* rr = buf.getReadPointer(1);
                        for (int k = 0; k < kBlock; ++k) m[k] = 0.5f * (l[k] + rr[k]);
                        p->instance->processBlock(mono, midi);
                        buf.copyFrom(0, 0, mono, 0, 0, kBlock);
                        buf.copyFrom(1, 0, mono, 0, 0, kBlock);
                    } else {
                        p->instance->processBlock(buf, midi);
                    }
                    audio->current.store(-1, std::memory_order_relaxed);
                }
            }
            std::memcpy(audio->audio[0], buf.getReadPointer(0), sizeof(float) * kBlock);
            std::memcpy(audio->audio[1], buf.getReadPointer(1), sizeof(float) * kBlock);
            audio->done.store(r, std::memory_order_release);
            doneEv->signal();
        }
#ifdef _WIN32
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
#endif
        requestStop();
    }

    void ctlLoop() {
        uint64_t handled = ctl->done.load();
        while (!quitting) {
            if (!ctlGo->wait(200)) {
                if (shouldQuit()) break;
                continue;
            }
            if (shouldQuit()) break;
            const uint64_t id = ctl->req.load(std::memory_order_acquire);
            if (id == handled) continue;
            const uint32_t len = std::min<uint32_t>(ctl->len.load(), uint32_t(kCtlBytes - sizeof(CtlArea)));
            const juce::var req = juce::JSON::parse(juce::String::fromUTF8(ctl->data, int(len)));
            // Plugins must be created and touched on the message thread.
            struct Pending {
                juce::var resp;
                juce::WaitableEvent ready;
            };
            auto job = std::make_shared<Pending>();
            juce::MessageManager::callAsync([this, req, job, alive = alive] {
                if (*alive) job->resp = handle(req); // `alive` is only touched on the message thread
                job->ready.signal();
            });
            while (!job->ready.wait(200))
                if (shouldQuit()) {
                    requestStop();
                    return;
                }
            const juce::String out = juce::JSON::toString(job->resp, true);
            const size_t n = std::min<size_t>(out.getNumBytesAsUTF8(), kCtlBytes - sizeof(CtlArea) - 1);
            std::memcpy(ctl->data, out.toRawUTF8(), n);
            ctl->len.store(uint32_t(n), std::memory_order_relaxed);
            handled = id;
            ctl->done.store(id, std::memory_order_release);
            ctlDone->signal();
        }
        requestStop();
    }

    int32_t indexOf(const HostSlot* h) const {
        for (size_t i = 0; i < slots.size(); ++i)
            if (slots[i].get() == h) return int32_t(i);
        return -1;
    }

    HostSlot* find(const juce::String& uid) {
        for (auto& s : slots)
            if (s->uid == uid) return s.get();
        return nullptr;
    }

    juce::var handle(const juce::var& r) {
        auto* o = new juce::DynamicObject();
        juce::var res(o);
        o->setProperty("ok", true);
        const juce::String cmd = r["cmd"].toString();
        if (cmd == "chain") {
            std::vector<std::shared_ptr<HostSlot>> next;
            juce::Array<juce::var> info;
            if (auto* arr = r["slots"].getArray())
                for (auto& s : *arr) {
                    if (int(next.size()) >= kMaxSlots) break;
                    audio->loading.store(int32_t(next.size())); // a plugin that crashes while loading gets named
                    const juce::String uid = s["uid"].toString(), pid = s["pluginId"].toString();
                    auto* io = new juce::DynamicObject();
                    io->setProperty("uid", uid);
                    std::shared_ptr<HostSlot> hs;
                    for (auto& old : slots)
                        if (old->uid == uid && old->pluginId == pid && old->slot) hs = old;
                    juce::String err;
                    if (!hs && bool(s["skip"])) err = "Turned off after a crash";
                    else if (!hs && fx::isBuiltin(pid)) {
                        if (auto proc = fx::create(pid)) {
                            hs = std::make_shared<HostSlot>();
                            hs->uid = uid;
                            hs->pluginId = pid;
                            hs->builtin = proc.get();
                            auto ps = std::make_shared<PluginSlot>();
                            ps->name = proc->getName();
                            proc->setRateAndBufferSizeDetails(kRate, kBlock);
                            proc->prepareToPlay(kRate, kBlock);
                            ps->instance = std::move(proc);
                            hs->slot = ps;
                        } else err = "Unknown built-in effect";
                    } else if (!hs) {
                        juce::PluginDescription desc;
                        auto xml = juce::parseXML(s["desc"].toString());
                        if (!xml || !desc.loadFromXml(*xml) || desc.pluginFormatName != "VST3") err = "Unknown plugin";
                        else if (auto ps = PluginHost::instantiate(formats, desc, err)) {
                            hs = std::make_shared<HostSlot>();
                            hs->uid = uid;
                            hs->pluginId = pid;
                            hs->slot = ps;
                            hs->listener = std::make_unique<ChangeListener>(audio->changes);
                            ps->instance->addListener(hs->listener.get());
                        }
                    }
                    if (hs && s["state"].toString().isNotEmpty()) {
                        if (hs->builtin) hs->builtin->setParams(juce::JSON::parse(s["state"].toString()));
                        else PluginHost::loadState(*hs->slot->instance, s["state"].toString());
                    }
                    if (hs) {
                        io->setProperty("ok", true);
                        io->setProperty("latencyMs", double(hs->slot->instance->getLatencySamples()) / kRate * 1000.0);
                        io->setProperty("mono", hs->slot->channels == 1);
                        next.push_back(hs);
                    } else {
                        io->setProperty("ok", false);
                        io->setProperty("error", err.isEmpty() ? juce::String("Couldn't load this plugin") : err);
                        next.push_back(std::make_shared<HostSlot>()); // keep slot indexes aligned with the engine
                        next.back()->uid = uid;
                    }
                    info.add(juce::var(io));
                }
            audio->loading.store(-1);
            std::vector<std::shared_ptr<HostSlot>> old;
            {
                const juce::SpinLock::ScopedLockType sl(chainLock);
                old.swap(slots);
                slots = std::move(next);
                for (size_t i = 0; i < slots.size(); ++i) // telemetry row follows the slot's position
                    if (slots[i]->builtin) {
                        slots[i]->builtin->teleOut = audio->tele[i];
                        for (auto& x : audio->tele[i]) x.store(0.0f);
                    }
            }
            old.clear(); // plugins no longer used are destroyed here, on the message thread
            o->setProperty("slots", info);
        } else if (cmd == "state") {
            HostSlot* s = find(r["uid"].toString());
            if (!s || !s->slot) return failVar("No such effect");
            o->setProperty("state", s->builtin ? juce::JSON::toString(s->builtin->getParams(), true) : PluginHost::saveState(*s->slot->instance));
        } else if (cmd == "states") {
            auto* st = new juce::DynamicObject();
            for (auto& s : slots)
                if (s->slot && s->slot->instance)
                    st->setProperty(s->uid, s->builtin ? juce::JSON::toString(s->builtin->getParams(), true) : PluginHost::saveState(*s->slot->instance));
            o->setProperty("states", juce::var(st));
        } else if (cmd == "setParams") { // built-in effects: live parameter changes from the panel
            HostSlot* s = find(r["uid"].toString());
            if (!s || !s->builtin) return failVar("No such effect");
            s->builtin->setParams(r["params"]);
        } else if (cmd == "setState") {
            HostSlot* s = find(r["uid"].toString());
            if (!s || !s->slot) return failVar("No such effect");
            audio->loading.store(indexOf(s));
            PluginHost::loadState(*s->slot->instance, r["state"].toString());
            audio->loading.store(-1);
        } else if (cmd == "editor") {
            HostSlot* s = find(r["uid"].toString());
            if (!s || !s->slot) return failVar("That effect isn't loaded.");
            if (s->builtin) return failVar("Built-in effects open in the effects panel.");
            const juce::String title = r["title"].toString().substring(0, 120);
            audio->loading.store(indexOf(s));
            if (!s->window) s->window = std::make_unique<PluginWindow>(*s->slot->instance, title);
            audio->loading.store(-1);
            s->window->setName(title);
            s->window->setVisible(true);
            s->window->toFront(true);
        } else if (cmd == "title") {
            if (HostSlot* s = find(r["uid"].toString()); s && s->window) s->window->setName(r["title"].toString().substring(0, 120));
        } else if (cmd != "ping") {
            return failVar("Unknown command");
        }
        return res;
    }

    std::string t;
    uint32_t parentPid;
    std::function<void()> stopLoop;
    std::unique_ptr<ipc::SharedMemory> audioMem, ctlMem;
    std::unique_ptr<ipc::Event> go, doneEv, ctlGo, ctlDone;
    AudioArea* audio = nullptr;
    CtlArea* ctl = nullptr;
    juce::AudioPluginFormatManager formats;
    std::vector<std::shared_ptr<HostSlot>> slots; // swapped under chainLock
    juce::SpinLock chainLock;
    std::atomic<bool> quitting{false}, stopRequested{false};
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::thread audioThread, ctlThread;
};

std::unique_ptr<Host> theHost;
} // namespace

int runHost(const juce::String& token, uint32_t parentPid, std::function<void()> stopLoop) {
    if (!token.containsOnly("0123456789abcdef") || token.length() != 32) return 2;
    theHost = std::make_unique<Host>(token.toStdString(), parentPid, [stopLoop] {
        theHost.reset();
        stopLoop();
    });
    if (!theHost->open()) {
        theHost.reset();
        return 1;
    }
    return 0;
}

} // namespace jm::sandbox
