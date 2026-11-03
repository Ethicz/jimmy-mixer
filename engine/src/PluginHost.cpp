#include "PluginHost.h"

namespace jm {

PluginHost::PluginHost(juce::File dataDir) : listFile(dataDir.getChildFile("plugins.xml")) {
    formats.addFormat(new juce::VST3PluginFormat());
    if (auto xml = juce::XmlDocument::parse(listFile)) known.recreateFromXml(*xml);
}

void PluginHost::save() {
    if (auto xml = known.createXml()) xml->writeTo(listFile);
}

juce::FileSearchPath PluginHost::searchPath(const juce::StringArray& extra) const {
    juce::FileSearchPath p;
#if JUCE_WINDOWS
    // Common Files\VST3 is the standard location and only administrators can write to it.
    const juce::String common = juce::SystemStats::getEnvironmentVariable("CommonProgramFiles", "C:\\Program Files\\Common Files");
    p.add(juce::File(common).getChildFile("VST3"));
#else
    p.add(juce::File("~/.vst3"));
    p.add(juce::File("/usr/lib/vst3"));
#endif
    for (auto& f : extra)
        if (juce::File::isAbsolutePath(f) && juce::File(f).isDirectory()) p.add(juce::File(f));
    return p;
}

juce::String PluginHost::scanProgress() const {
    const juce::ScopedLock sl(progressLock);
    return progress;
}

void PluginHost::scan(const juce::StringArray& extraFolders, std::function<void(int, int)> done) {
    if (scanning.exchange(true)) return;
    if (scanThread) scanThread->stopThread(1000);

    struct ScanThread : juce::Thread {
        ScanThread(PluginHost& h, juce::FileSearchPath p, std::function<void(int, int)> d) : juce::Thread("plugin scan"), host(h), path(std::move(p)), done(std::move(d)) {}
        void run() override {
            juce::VST3PluginFormat vst3;
            const juce::StringArray files = vst3.searchPathsForPlugins(path, true, false);
            const juce::File self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
            juce::OwnedArray<juce::PluginDescription> foundTypes;
            int failed = 0;
            for (int i = 0; i < files.size() && !threadShouldExit(); ++i) {
                {
                    const juce::ScopedLock sl(host.progressLock);
                    host.progress = juce::String(i + 1) + " / " + juce::String(files.size()) + "  " + juce::File(files[i]).getFileNameWithoutExtension();
                }
                juce::ChildProcess child;
                if (!child.start(juce::StringArray{self.getFullPathName(), "--scan-plugin", files[i]}, juce::ChildProcess::wantStdOut)) {
                    ++failed;
                    continue;
                }
                juce::MemoryOutputStream out;
                const auto deadline = juce::Time::getMillisecondCounter() + 30000;
                char buf[4096];
                while (!threadShouldExit()) {
                    const int n = child.readProcessOutput(buf, sizeof buf);
                    if (n > 0) {
                        out.write(buf, size_t(n));
                        if (out.getDataSize() > 4 * 1024 * 1024) break; // nobody needs this much
                        continue;
                    }
                    if (!child.isRunning()) break;
                    if (juce::Time::getMillisecondCounter() > deadline) break;
                    juce::Thread::sleep(10);
                }
                if (child.isRunning()) child.kill();
                bool ok = false;
                if (auto xml = juce::XmlDocument::parse(out.toString())) {
                    for (auto* e : xml->getChildIterator()) {
                        auto d = std::make_unique<juce::PluginDescription>();
                        if (d->loadFromXml(*e) && d->pluginFormatName == "VST3") {
                            foundTypes.add(d.release());
                            ok = true;
                        }
                    }
                }
                if (!ok) ++failed;
            }
            juce::MessageManager::callAsync([h = &host, types = std::make_shared<juce::OwnedArray<juce::PluginDescription>>(std::move(foundTypes)), failed, d = done] {
                h->known.clear();
                for (auto* t : *types) h->known.addType(*t);
                h->save();
                h->scanning = false;
                {
                    const juce::ScopedLock sl(h->progressLock);
                    h->progress = {};
                }
                if (d) d(types->size(), failed);
            });
        }
        PluginHost& host;
        juce::FileSearchPath path;
        std::function<void(int, int)> done;
    };

    scanThread = std::make_unique<ScanThread>(*this, searchPath(extraFolders), std::move(done));
    scanThread->startThread();
}

int PluginHost::runScanner(const juce::String& file) {
    juce::VST3PluginFormat vst3;
    juce::OwnedArray<juce::PluginDescription> types;
    vst3.findAllTypesForFile(types, file);
    juce::XmlElement root("PLUGINS");
    for (auto* t : types)
        if (auto x = t->createXml()) root.addChildElement(x.release());
    std::fputs(root.toString(juce::XmlElement::TextFormat().singleLine()).toRawUTF8(), stdout);
    std::fflush(stdout);
    return types.isEmpty() ? 1 : 0;
}

static bool setLayout(juce::AudioPluginInstance& p, const juce::AudioChannelSet& set) {
    auto layout = p.getBusesLayout();
    if (layout.inputBuses.isEmpty() || layout.outputBuses.isEmpty()) return false;
    for (int i = 0; i < layout.inputBuses.size(); ++i) layout.inputBuses.getReference(i) = i == 0 ? set : juce::AudioChannelSet::disabled();
    for (int i = 0; i < layout.outputBuses.size(); ++i) layout.outputBuses.getReference(i) = i == 0 ? set : juce::AudioChannelSet::disabled();
    return p.setBusesLayout(layout);
}

std::shared_ptr<PluginSlot> PluginHost::create(const juce::String& pluginId, juce::String& error) {
    auto desc = known.getTypeForIdentifierString(pluginId);
    if (!desc) {
        error = "That plugin isn't in the scanned list. Scan for plugins first.";
        return nullptr;
    }
    if (desc->isInstrument) {
        error = desc->name + " is an instrument, not an effect.";
        return nullptr;
    }
    auto inst = formats.createPluginInstance(*desc, kRate, kBlock, error);
    if (!inst) {
        if (error.isEmpty()) error = "Couldn't load " + desc->name;
        return nullptr;
    }
    auto slot = std::make_shared<PluginSlot>();
    if (setLayout(*inst, juce::AudioChannelSet::stereo())) slot->channels = 2;
    else if (setLayout(*inst, juce::AudioChannelSet::mono())) slot->channels = 1;
    else {
        error = desc->name + " doesn't support mono or stereo audio.";
        return nullptr;
    }
    slot->bufferChannels = std::max(inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels());
    if (slot->bufferChannels != slot->channels) {
        error = desc->name + " uses an audio layout the mixer can't feed.";
        return nullptr;
    }
    inst->setNonRealtime(false);
    inst->setRateAndBufferSizeDetails(kRate, kBlock);
    inst->prepareToPlay(kRate, kBlock);
    slot->pluginId = pluginId;
    slot->name = desc->name;
    slot->instance = std::move(inst);
    return slot;
}

juce::String PluginHost::saveState(juce::AudioPluginInstance& p) {
    juce::MemoryBlock mb;
    p.getStateInformation(mb);
    return mb.toBase64Encoding();
}

void PluginHost::loadState(juce::AudioPluginInstance& p, const juce::String& base64) {
    if (base64.isEmpty()) return;
    juce::MemoryBlock mb;
    if (!mb.fromBase64Encoding(base64) || mb.getSize() == 0) return;
    p.suspendProcessing(true);
    p.setStateInformation(mb.getData(), int(mb.getSize()));
    p.suspendProcessing(false);
}

juce::var PluginHost::listVar() const {
    juce::Array<juce::var> arr;
    for (auto& t : known.getTypes()) {
        if (t.isInstrument) continue;
        auto* o = new juce::DynamicObject();
        o->setProperty("id", t.createIdentifierString());
        o->setProperty("name", t.name);
        o->setProperty("vendor", t.manufacturerName);
        o->setProperty("category", t.category);
        o->setProperty("file", juce::File(t.fileOrIdentifier).getFileName());
        arr.add(juce::var(o));
    }
    return arr;
}

// ---------------------------------------------------------------------------------------------
PluginWindow::PluginWindow(juce::AudioPluginInstance& p, const juce::String& title)
    : juce::DocumentWindow(title, juce::Colour(0xff17171c), juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton) {
    setUsingNativeTitleBar(true);
    juce::AudioProcessorEditor* ed = p.createEditorIfNeeded();
    if (!ed) ed = new juce::GenericAudioProcessorEditor(p);
    setContentOwned(ed, true);
    setResizable(ed->isResizable(), false);
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
}

PluginWindow::~PluginWindow() {
    clearContentComponent();
}

} // namespace jm
