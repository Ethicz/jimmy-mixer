// Stream Deck profile import: reads Elgato's .sdProfile folders (the Stream Deck app's own, version 2 and 3)
// and exported .streamDeckProfile files, and turns them into a Jimmy Mixer layout. The format was read from
// real profiles: a root manifest.json lists the pages, each page is Profiles/<id>/manifest.json with its keys
// under Controllers[].Actions keyed "column,row", and key pictures in that page's Images folder.
//
// Everything read here is untrusted input: sizes are capped, nothing is executed, and every key goes through
// the same cleanKey() checks as an edit made in the Deck page.

#include "Deck.h"
#include "DeckMacro.h"
#include "../win/SysInput.h"

namespace jm::deck {

using juce::String;
using juce::var;

namespace {
var obj() { return var(new juce::DynamicObject()); }
void put(const var& o, const juce::Identifier& k, const var& v) {
    if (auto* d = o.getDynamicObject()) d->setProperty(k, v);
}
String oneLine(const String& s) { // Stream Deck titles use blank lines to place text; ours are one line
    juce::StringArray parts;
    parts.addTokens(s, "\r\n", "");
    parts.trim();
    parts.removeEmptyStrings();
    return parts.joinIntoString(" ").substring(0, 40);
}
constexpr size_t kMaxFile = 8 * 1024 * 1024, kMaxTotal = 64 * 1024 * 1024;
constexpr int kMaxFiles = 3000;

/** "ProfileUUID" values and page folder names differ in case. */
String norm(const String& id) { return id.trim().toUpperCase(); }

/** A hotkey from Elgato's Hotkeys settings entry. */
String comboOf(const var& hk) {
    const int vk = int(hk["VKeyCode"]);
    if (vk <= 0) return {};
    juce::StringArray parts;
    const int mods = int(hk["KeyModifiers"]);
    if (bool(hk["KeyCtrl"]) || (mods & 2)) parts.add("Ctrl");
    if (bool(hk["KeyShift"]) || (mods & 1)) parts.add("Shift");
    if (bool(hk["KeyOption"]) || (mods & 4)) parts.add("Alt");
    if (bool(hk["KeyCmd"]) || (mods & 8)) parts.add("Win");
    const String key = win::keyNameOf(vk);
    if (key.isEmpty()) return {};
    parts.add(key);
    return parts.joinIntoString("+");
}

/** The first chord of a Super Macro command, as combo text ("{{ctrl}{c}}" -> "Ctrl+C"). */
String comboOfMacro(const String& cmd) {
    for (auto& st : parseMacro(cmd, false)) {
        if (st.kind != MacroStep::Chord) continue;
        juce::StringArray parts;
        for (int vk : st.vks) parts.add(win::keyNameOf(vk));
        return parts.joinIntoString("+");
    }
    return {};
}
} // namespace

String DeckManager::importImage(const String& pageDir, const String& rel, const Files& files) {
    if (rel.isEmpty() || rel.contains("..")) return {};
    auto it = files.find(pageDir + "/" + rel);
    if (it == files.end()) it = files.find(rel); // version 1 profiles keep pictures next to the manifest
    if (it == files.end()) return {};
    String err;
    return storeImageData(it->second.getData(), it->second.getSize(), err);
}

/** One Stream Deck action as a Jimmy Mixer action (void if it has no equivalent). `keyOut` gets look fields. */
var DeckManager::importAction(const var& act, const String& pageDir, const Files& files, bool encoder, std::map<String, String>& pageIds,
                              juce::StringArray& skipped, const String& where, var& keyOut) {
    const String uuid = act["UUID"].toString();
    const var st = act["Settings"];
    var a = obj();
    auto set = [&](const char* k, const var& v) { put(a, k, v); };
    auto mm = [&](const String& mix) { return mix.isEmpty() ? String("all") : mix; };

    if (uuid == "com.elgato.streamdeck.system.hotkey" || uuid == "com.elgato.streamdeck.system.hotkeyswitch") {
        juce::StringArray combos;
        if (auto* hks = st["Hotkeys"].getArray())
            for (auto& hk : *hks)
                if (const String c = comboOf(hk); c.isNotEmpty()) combos.add(c);
        if (combos.isEmpty()) return {};
        if (combos.size() == 1) {
            set("t", "hotkey");
            set("keys", combos[0]);
        } else { // several in a row: a macro of chords
            String script;
            for (auto& c : combos) script << "{{" << c.replace("+", "}{") << "}}";
            set("t", "macro");
            set("script", script);
        }
    } else if (uuid == "com.elgato.streamdeck.system.open" || uuid == "com.elgato.streamdeck.system.website") {
        String path = st["path"].toString().trim();
        if (path.startsWithChar('"') && path.indexOfChar(1, '"') > 0) path = path.substring(1, path.indexOfChar(1, '"')); // drop arguments after the quoted path
        set("t", "open");
        set("target", path);
    } else if (uuid == "com.elgato.streamdeck.system.text") {
        set("t", "text");
        set("text", st["pastedText"].toString());
        set("enter", bool(st["isSendingEnter"]));
    } else if (uuid == "com.elgato.streamdeck.system.multimedia") {
        static const char* idx[] = {"playpause", "next", "previous", "stop", "mute", "volup", "voldown"};
        const int i = int(st["actionIdx"]);
        set("t", "media");
        set("key", String(idx[juce::jlimit(0, 6, i)]));
    } else if (uuid == "com.elgato.streamdeck.system.close") {
        set("t", "close");
        set("exe", juce::File(st["path"].toString().unquoted()).getFileName().toLowerCase());
    } else if (uuid == "com.elgato.streamdeck.profile.openchild") {
        const String child = norm(st["ProfileUUID"].toString());
        if (child.isEmpty()) return {};
        if (!pageIds.count(child)) pageIds[child] = newId("pg");
        set("t", "folder");
        set("page", pageIds[child]);
    } else if (uuid == "com.elgato.streamdeck.profile.backtoparent") {
        return {}; // every folder has its own back key
    } else if (uuid == "com.elgato.streamdeck.page.next") set("t", "page"), set("to", "next");
    else if (uuid == "com.elgato.streamdeck.page.previous") set("t", "page"), set("to", "prev");
    else if (uuid == "com.elgato.streamdeck.multiactions" || uuid == "com.elgato.streamdeck.multiactions.routine") {
        juce::Array<var> steps;
        int wait = 0;
        // Children live in Actions[0].Actions; Delay steps add to the next step's wait.
        if (auto* groups = act["Actions"].getArray())
            if (!groups->isEmpty())
                if (auto* children = (*groups)[0]["Actions"].getArray())
                    for (auto& child : *children) {
                        if (child["UUID"].toString().contains("delay")) {
                            wait += int(child["Settings"]["delayInMilliseconds"]);
                            continue;
                        }
                        var dummy = obj();
                        const var inner = importAction(child, pageDir, files, false, pageIds, skipped, where, dummy);
                        if (inner.isVoid()) continue;
                        var step = obj();
                        put(step, "a", inner);
                        put(step, "wait", juce::jlimit(0, 10000, wait));
                        wait = 0;
                        steps.add(step);
                    }
        if (steps.isEmpty()) return {};
        set("t", "multi");
        set("steps", steps);
    } else if (uuid.startsWith("com.elgato.streamdeck.soundboard")) {
        if (uuid.endsWithIgnoreCase("stop") || uuid.containsIgnoreCase("stopall")) set("t", "soundstop");
        else {
            String err;
            const String file = storeSound(st["path"].toString(), err);
            if (file.isEmpty()) return {};
            set("t", "sound");
            set("file", file);
            set("name", juce::File(st["path"].toString()).getFileNameWithoutExtension());
            set("mix", "both");
        }
    }
    // ---- BarRaider Super Macro
    else if (uuid == "com.barraider.supermacro" || uuid == "com.barraider.supermacrostickymacro") {
        set("t", "macro");
        set("script", st["inputText"].toString());
        set("enter", !bool(st["ignoreNewline"]));
        set("delay", juce::jlimit(0, 500, int(st["delay"])));
        if (st["longPressInputText"].toString().isNotEmpty()) {
            var h = obj();
            put(h, "t", "macro");
            put(h, "script", st["longPressInputText"].toString());
            put(keyOut, "h", h);
        }
    } else if (uuid == "com.barraider.supermacrotoggle") {
        var a1 = obj(), a2 = obj();
        put(a1, "t", "macro");
        put(a1, "script", st["inputText"].toString());
        put(a2, "t", "macro");
        put(a2, "script", st["secondaryText"].toString());
        set("t", "switch2");
        set("a1", a1);
        set("a2", a2);
    } else if (uuid == "com.barraider.keystrokeptt" || uuid == "com.barraider.supermacrostickykeystroke") {
        const String combo = comboOfMacro(st["command"].toString());
        if (combo.isEmpty()) return {};
        set("t", "hotkey");
        set("keys", combo);
        set("hold", uuid == "com.barraider.keystrokeptt");
    }
    // ---- Jimmy Mixer's own (old) Stream Deck plugin
    else if (uuid == "com.pixelslasher.jimmymixer.volume") {
        set("t", "vol");
        set("ch", st["channel"].toString().isNotEmpty() ? st["channel"].toString() : String("mic"));
        set("mix", st["mix"].toString().isNotEmpty() ? st["mix"].toString() : String("monitor"));
        set("step", st["step"].isVoid() ? (encoder ? 1.0 : 2.0) : double(st["step"]));
    } else if (uuid == "com.pixelslasher.jimmymixer.mute") {
        set("t", "mute");
        set("ch", st["channel"].toString().isNotEmpty() ? st["channel"].toString() : String("mic"));
        set("mix", mm(st["mix"].toString()));
    } else if (uuid == "com.pixelslasher.jimmymixer.switch") set("t", "switch");
    else if (uuid == "com.pixelslasher.jimmymixer.preset") set("t", "preset"), set("id", st["preset"].toString());
    else if (uuid == "com.pixelslasher.jimmymixer.effects") set("t", "fx"), set("ch", st["channel"].toString().isNotEmpty() ? st["channel"].toString() : String("mic"));
    else if (uuid == "com.pixelslasher.jimmymixer.voicefx") {
        set("t", "voice");
        set("ch", st["channel"].toString());
        set("voice", st["voice"].toString().isNotEmpty() ? st["voice"].toString() : String("robot"));
        set("hold", st["mode"].toString() == "hold");
    } else {
        if (!uuid.startsWith("com.elgato.tutorial") && !uuid.startsWith("com.elgato.streamdeck.page.indicator"))
            skipped.addIfNotAlreadyThere(where + ": " + (act["Name"].toString().isNotEmpty() ? act["Name"].toString() : uuid));
        return {};
    }
    juce::ignoreUnused(pageDir, files);
    return a;
}

var DeckManager::importProfile(const Files& files, const String& modelId, juce::StringArray& skipped, int& keys) {
    auto json = [&](const String& path) -> var {
        auto it = files.find(path);
        return it == files.end() ? var() : juce::JSON::parse(it->second.toString());
    };
    const var root = json("manifest.json");
    if (!root.isObject()) return {};

    // Pages: the ones listed in the root manifest, in order; folders join as they're found.
    std::vector<String> order;
    if (auto* pg = root["Pages"]["Pages"].getArray())
        for (auto& p : *pg) order.push_back(norm(p.toString()));
    const bool v1 = order.empty() && root["Actions"].isObject(); // Stream Deck 4/5: one page in the root manifest

    // Pick the layout: from the deck the profile was made for, else from how far its keys reach.
    const Model* m = findModel(modelId);
    if (!m) {
        int cols = 0, rows = 0;
        bool dials = false;
        auto scan = [&](const var& page) {
            if (auto* ctrls = page["Controllers"].getArray())
                for (auto& c : *ctrls) {
                    if (c["Type"].toString() == "Encoder") dials = dials || c["Actions"].isObject();
                    if (auto* acts = c["Actions"].getDynamicObject())
                        for (auto& kv : acts->getProperties())
                            if (c["Type"].toString() != "Encoder") {
                                cols = std::max(cols, kv.name.toString().upToFirstOccurrenceOf(",", false, false).getIntValue() + 1);
                                rows = std::max(rows, kv.name.toString().fromFirstOccurrenceOf(",", false, false).getIntValue() + 1);
                            }
                }
        };
        for (auto& [path, data] : files)
            if (path.endsWith("/manifest.json")) scan(juce::JSON::parse(data.toString()));
        const String code = root["Device"]["Model"].toString();
        const char* id = code == "20GAA9902" || code == "20GAA9901" ? "mk2" : code == "20GAT9901" || code == "20GAT9902" ? "xl"
                       : code == "20GBD9901" ? "plus" : code == "20GAI9901" || code == "20GAI9902" ? "mini" : code == "20GBJ9901" ? "neo"
                       : dials ? "plus" : (cols <= 3 && rows <= 2) ? "mini" : (cols <= 5 && rows <= 3) ? "mk2" : "xl";
        m = findModel(String(id));
    }
    if (!m) return {};

    std::map<String, String> pageIds;   // Stream Deck page id (upper case) -> our id
    std::map<String, String> parentOf;  // our page id -> our parent page id
    juce::Array<var> pages;
    auto makePage = [&](const String& sdId, const String& parent, const var& manifest, const String& dirPath, int number) {
        if (!pageIds.count(sdId)) pageIds[sdId] = newId("pg");
        var page = obj();
        put(page, "id", pageIds[sdId]);
        const String name = manifest["Name"].toString().trim();
        put(page, "name", name.isNotEmpty() ? name.substring(0, 40) : parent.isNotEmpty() ? String("Folder") : "Page " + String(number));
        put(page, "parent", parent);
        var keyBag = obj(), dialBag = obj();
        std::vector<String> children;
        if (auto* ctrls = manifest["Controllers"].getArray())
            for (auto& ctrl : *ctrls) {
                const bool enc = ctrl["Type"].toString() == "Encoder";
                auto* acts = ctrl["Actions"].getDynamicObject();
                if (!acts) continue;
                for (auto& kv : acts->getProperties()) {
                    const int col = kv.name.toString().upToFirstOccurrenceOf(",", false, false).getIntValue();
                    const int row = kv.name.toString().fromFirstOccurrenceOf(",", false, false).getIntValue();
                    const int index = enc ? col : row * m->cols + col;
                    const String where = (name.isNotEmpty() ? name : String("Page ") + String(number)) + " key " + String(index + 1);
                    if (enc ? index >= m->dials : (col >= m->cols || row >= m->rows || index >= m->screenKeys())) {
                        skipped.add(where + ": doesn't fit this deck");
                        continue;
                    }
                    if (parent.isNotEmpty() && !enc && index == 0) continue; // the folder's back key
                    const var act = kv.value;
                    var key = obj();
                    const var a = importAction(act, dirPath, files, enc, pageIds, skipped, where, key);
                    if (!a.isVoid()) put(key, "a", a);
                    if (a["t"].toString() == "folder") children.push_back(a["page"].toString());
                    // Look: the current state's title and picture (a second state becomes the second look).
                    auto* states = act["States"].getArray();
                    const int cur = juce::jlimit(0, states && !states->isEmpty() ? states->size() - 1 : 0, int(act["State"]));
                    if (states && !states->isEmpty()) {
                        const var s0 = (*states)[cur];
                        const String title = oneLine(s0["Title"].toString());
                        if (title.isNotEmpty()) put(key, "title", title);
                        if (s0.hasProperty("ShowTitle") && !bool(s0["ShowTitle"])) put(key, "hide", true);
                        const String align = s0["TitleAlignment"].toString();
                        if (align == "top" || align == "middle") put(key, "tpos", align);
                        const String colour = s0["TitleColor"].toString().toLowerCase();
                        if (colour.length() == 7 && colour != "#ffffff") put(key, "tcolor", colour);
                        const int size = int(s0["FontSize"]);
                        if (size > 0 && size <= 9) put(key, "tsize", "s");
                        else if (size >= 16) put(key, "tsize", "l");
                        const String img = importImage(dirPath, s0["Image"].toString(), files);
                        if (img.isNotEmpty()) put(key, "img", img);
                        if (states->size() > 1 && a["t"].toString() == "switch2") {
                            const var s1 = (*states)[1 - cur == 1 ? 1 : 0];
                            if (const String t2 = oneLine(s1["Title"].toString()); t2.isNotEmpty()) put(key, "title2", t2);
                            if (const String i2 = importImage(dirPath, s1["Image"].toString(), files); i2.isNotEmpty()) put(key, "img2", i2);
                        }
                    }
                    const var cleaned = cleanKey(key, enc);
                    if (cleaned.isVoid()) continue;
                    put(enc ? dialBag : keyBag, String(index), cleaned);
                    ++keys;
                }
            }
        put(page, "keys", keyBag);
        put(page, "dials", dialBag);
        pages.add(page);
        for (auto& ch : children) parentOf[ch] = pageIds[sdId];
    };

    if (v1) makePage("ROOT", {}, root, {}, 1);
    else {
        int n = 0;
        for (auto& sdId : order) {
            const String dirPath = "Profiles/" + sdId;
            const var mf = json(dirPath + "/manifest.json");
            if (mf.isObject()) makePage(sdId, {}, mf, dirPath, ++n);
        }
        // Folders, as many levels deep as they go (each one only once).
        std::set<String> done(order.begin(), order.end());
        for (bool more = true; more;) {
            more = false;
            for (auto& [sdId, ours] : std::map<String, String>(pageIds)) {
                if (done.count(sdId) || !parentOf.count(ours)) continue;
                done.insert(sdId);
                const String dirPath = "Profiles/" + sdId;
                const var mf = json(dirPath + "/manifest.json");
                if (!mf.isObject()) continue;
                makePage(sdId, parentOf[ours], mf, dirPath, 0);
                more = true;
            }
        }
    }
    if (pages.isEmpty()) return {};
    var p = obj();
    put(p, "id", newId("pr"));
    put(p, "name", root["Name"].toString().trim().isNotEmpty() ? root["Name"].toString().trim().substring(0, 40) : String(m->name));
    put(p, "model", String(m->id));
    put(p, "pages", pages);
    return p;
}

// ---------------------------------------------------------------------------------------------- reading files
bool DeckManager::readProfileFolder(const juce::File& folder, Files& out, String& error) {
    size_t total = 0;
    for (const auto& e : juce::RangedDirectoryIterator(folder, true, "*", juce::File::findFiles)) {
        const juce::File f = e.getFile();
        if (out.size() >= size_t(kMaxFiles) || f.getSize() > juce::int64(kMaxFile) || total + size_t(f.getSize()) > kMaxTotal) {
            error = "That profile is too big to import";
            return false;
        }
        const String ext = f.getFileExtension().toLowerCase();
        if (ext != ".json" && ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".gif") continue;
        juce::MemoryBlock mb;
        if (!f.loadFileAsData(mb)) continue;
        total += mb.getSize();
        out[f.getRelativePathFrom(folder).replaceCharacter('\\', '/')] = std::move(mb);
    }
    return out.count("manifest.json") > 0 || (error = "That isn't a Stream Deck profile", false);
}

/** An exported .streamDeckProfile: a zip with one "<id>.sdProfile/" folder inside (or the files at the top). */
bool DeckManager::readProfileZip(const juce::File& file, Files& out, String& error) {
    if (file.getSize() > juce::int64(kMaxTotal)) {
        error = "That profile is too big to import";
        return false;
    }
    juce::ZipFile zip(file);
    if (zip.getNumEntries() <= 0 || zip.getNumEntries() > kMaxFiles) {
        error = "That isn't a Stream Deck profile";
        return false;
    }
    String prefix; // the .sdProfile folder inside, if any: the shallowest one
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        const String name = zip.getEntry(i)->filename.replaceCharacter('\\', '/');
        if (!name.endsWithIgnoreCase(".sdprofile/manifest.json")) continue;
        const String folder = name.upToLastOccurrenceOf("/", true, false);
        if (prefix.isEmpty() || folder.length() < prefix.length()) prefix = folder;
    }
    size_t total = 0;
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        const auto* e = zip.getEntry(i);
        String name = e->filename.replaceCharacter('\\', '/');
        if (prefix.isNotEmpty()) {
            if (!name.startsWith(prefix)) continue;
            name = name.substring(prefix.length());
        }
        if (name.isEmpty() || name.endsWithChar('/') || name.contains("..")) continue;
        const String ext = name.fromLastOccurrenceOf(".", true, false).toLowerCase();
        if (ext != ".json" && ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".gif") continue;
        if (e->uncompressedSize > juce::int64(kMaxFile) || total + size_t(e->uncompressedSize) > kMaxTotal) {
            error = "That profile is too big to import";
            return false;
        }
        std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(i));
        if (!in) continue;
        juce::MemoryBlock mb;
        in->readIntoMemoryBlock(mb, (juce::int64) kMaxFile);
        total += mb.getSize();
        out[name] = std::move(mb);
    }
    return out.count("manifest.json") > 0 || (error = "That isn't a Stream Deck profile", false);
}

/** Profiles in the Stream Deck app's own folder (read only). */
var DeckManager::installedProfiles() {
    juce::Array<var> list;
    const juce::File base = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Elgato").getChildFile("StreamDeck");
    for (const char* sub : {"ProfilesV3", "ProfilesV2"})
        for (const auto& e : juce::RangedDirectoryIterator(base.getChildFile(sub), false, "*.sdProfile", juce::File::findDirectories)) {
            const var mf = juce::JSON::parse(e.getFile().getChildFile("manifest.json"));
            if (!mf.isObject()) continue;
            var o = obj();
            put(o, "id", String(sub) + "/" + e.getFile().getFileName());
            put(o, "name", mf["Name"].toString().isNotEmpty() ? mf["Name"].toString().substring(0, 60) : String("Profile"));
            int pages = 0;
            if (auto* pg = mf["Pages"]["Pages"].getArray()) pages = pg->size();
            put(o, "pages", std::max(1, pages));
            list.add(o);
        }
    return list;
}

/** Turns read files into a new layout, saved; returns the command's reply. */
var DeckManager::finishImport(const Files& files, const String& model) {
    juce::StringArray skipped;
    int keys = 0;
    const var p = importProfile(files, model, skipped, keys);
    var o = obj();
    if (p.isVoid()) {
        put(o, "ok", false);
        put(o, "error", "Nothing in that profile could be read");
        return o;
    }
    cfg["profiles"].getArray()->add(p);
    save();
    emitView();
    juce::Array<var> sk;
    for (auto& s : skipped) if (sk.size() < 60) sk.add(s);
    put(o, "ok", true);
    put(o, "id", p["id"]);
    put(o, "name", p["name"]);
    put(o, "keys", keys);
    put(o, "skipped", sk);
    return o;
}

} // namespace jm::deck
