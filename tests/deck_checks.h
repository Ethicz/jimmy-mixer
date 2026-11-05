// Checks the deck wire formats (engine/src/deck/DeckProtocol.*) against the byte layouts in the public protocol notes.
// Included by engine_test.cpp (uses its CHECK macro).
#pragma once

#include "deck/DeckProtocol.h"

namespace deckcheck {
using namespace jm::deck;

inline const Model& M(const char* id) { return *findModel(juce::String(id)); }

/** 16 x 16 red block in the top-left corner of an otherwise black square. */
inline juce::Image cornerImage(int size) {
    juce::Image img(juce::Image::ARGB, size, size, true);
    juce::Graphics g(img);
    g.fillAll(juce::Colours::black);
    g.setColour(juce::Colours::red);
    g.fillRect(0, 0, size / 4, size / 4);
    return img;
}
/** Red at (x, y) of a BMP made by encodeKey (rows stored in the order given, BGR). */
inline bool bmpRed(const Bytes& b, int w, int x, int y) {
    const size_t at = 54 + (size_t(y) * size_t(w) + size_t(x)) * 3;
    return at + 2 < b.size() && b[at + 2] > 200 && b[at] < 50;
}

inline void run() {
    std::printf("\n== Deck protocols\n");

    // ---- model table
    bool allIds = true;
    for (auto& u : usbIds()) allIds = allIds && findModel(juce::String(u.model)) != nullptr;
    CHECK(allIds, "every USB id maps to a known model");
    CHECK(findModel(0x0FD9, 0x0080) && juce::String(findModel(0x0FD9, 0x0080)->id) == "mk2", "Stream Deck MK.2 (0fd9:0080) is recognised");
    CHECK(findModel(0x0FD9, 0x0084) && findModel(0x0FD9, 0x0084)->dials == 4, "Stream Deck + has four dials");
    CHECK(findModel(0x2207, 0x0019) && juce::String(findModel(0x2207, 0x0019)->id) == "d200", "Ulanzi D200 (2207:0019) is recognised");
    CHECK(findModel(0x0300, 0x3003) && juce::String(findModel(0x0300, 0x3003)->id) == "akp03v3", "Ajazz AKP03R rev. 2 is recognised");
    CHECK(findModel(0x1234, 0x5678) == nullptr, "unknown devices are ignored");
    CHECK(M("d200").screenKeys() == 14 && M("d200").keyCount() == 16, "D200: 14 screens (one wide) plus 2 side buttons");

    // ---- key numbering
    CHECK(wireKey(M("original"), 0) == 4 && wireKey(M("original"), 4) == 0 && wireKey(M("original"), 7) == 7, "original Stream Deck numbers keys right to left");
    bool round = true;
    for (int k = 0; k < 18; ++k) round = round && logicalKey(M("akp153"), wireKey(M("akp153"), k)) == k;
    CHECK(round, "AKP153 key numbering round-trips");
    CHECK(keySize(M("akp153v3"), 5).getWidth() == 82 && keySize(M("akp153v3"), 4).getWidth() == 95, "AKP153 rev. 2 right column is drawn smaller");

    // ---- images
    {
        Model t = M("akp03v3");
        t.format = ImageFormat::Bmp;
        const Bytes b = encodeKey(t, 0, cornerImage(64));
        CHECK(b.size() == 54 + 64 * 64 * 3 && b[0] == 'B' && b[1] == 'M', "BMP has a 54-byte header and 24-bit pixels");
        CHECK(bmpRed(b, 64, 56, 8) && !bmpRed(b, 64, 8, 8), "AKP03 rev. 2 image is turned a quarter clockwise");
        Model mi = M("mini");
        const Bytes c = encodeKey(mi, 0, cornerImage(80));
        CHECK(bmpRed(c, 80, 8, 70) && !bmpRed(c, 80, 8, 8), "Mini image is turned a quarter anticlockwise");
        Model mk = M("mk2");
        mk.format = ImageFormat::Bmp;
        const Bytes d = encodeKey(mk, 0, cornerImage(72));
        CHECK(bmpRed(d, 72, 64, 64) && !bmpRed(d, 72, 4, 4), "MK.2 image is turned upside down");
        const Bytes j = encodeKey(M("mk2"), 0, cornerImage(72));
        CHECK(j.size() > 100 && j[0] == 0xFF && j[1] == 0xD8, "MK.2 keys get JPEG");
        const Bytes p = encodeKey(M("d200"), 0, cornerImage(196));
        CHECK(p.size() > 8 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G', "D200 keys get PNG");
    }
    {
        const Bytes img(2000, 0xAB);
        const Reports r = keyImage(M("mk2"), 3, img);
        CHECK(r.size() == 2 && r[0].bytes.size() == 1024, "gen2 image splits into 1024-byte reports");
        CHECK(r[0].bytes[0] == 0x02 && r[0].bytes[1] == 0x07 && r[0].bytes[2] == 3 && r[0].bytes[3] == 0
                  && r[0].bytes[4] == (1016 & 0xFF) && r[0].bytes[5] == (1016 >> 8) && r[0].bytes[6] == 0,
              "gen2 first report header: 02 07 key last=0 len=1016 part=0");
        CHECK(r[1].bytes[3] == 1 && (r[1].bytes[4] | (r[1].bytes[5] << 8)) == 984 && r[1].bytes[6] == 1, "gen2 last report: last=1, 984 bytes, part 1");
        const Reports o = keyImage(M("original"), 0, Bytes(54 + 72 * 72 * 3, 1));
        CHECK(o.size() == 2 && o[0].bytes.size() == 8191 && o[0].bytes[2] == 1 && o[1].bytes[2] == 2 && o[1].bytes[4] == 1 && o[0].bytes[5] == 5,
              "original Stream Deck: two 8191-byte halves, key numbered from the right");
        const Reports mb = keyImage(M("akp03"), 2, Bytes(1500, 7));
        CHECK(mb.size() == 3 && mb[0].bytes.size() == 1025, "Mirabox image: BAT command plus two 1024-byte data reports");
        const Bytes bat{0x00, 'C', 'R', 'T', 0, 0, 'B', 'A', 'T', 0, 0, 0x05, 0xDC, 3};
        CHECK(std::equal(bat.begin(), bat.end(), mb[0].bytes.begin()), "Mirabox BAT: length big-endian and key + 1");
        const Reports v1 = keyImage(M("akp153"), 0, Bytes(600, 7));
        CHECK(v1[0].bytes.size() == 513 && v1[0].bytes[13] == 13, "AKP153 (protocol 1) uses 512-byte packets and its own key numbers");
        const Reports strip = screenImage(M("plus"), 200, 0, 200, 100, Bytes(1500, 1));
        CHECK(strip.size() == 2 && strip[0].bytes[1] == 0x0C && strip[0].bytes[2] == 200 && strip[0].bytes[6] == 200 && strip[0].bytes[8] == 100 && strip[1].bytes[10] == 1,
              "Stream Deck + strip: 02 0C x y w h, last flag on the final part");
    }
    {
        const Reports b = brightness(M("mk2"), 50);
        CHECK(b.size() == 1 && b[0].feature && b[0].bytes.size() == 32 && b[0].bytes[0] == 3 && b[0].bytes[1] == 8 && b[0].bytes[2] == 50, "gen2 brightness is feature report 03 08 pct");
        const Reports g1 = brightness(M("mini"), 40);
        CHECK(g1[0].feature && g1[0].bytes.size() == 17 && g1[0].bytes[0] == 5 && g1[0].bytes[5] == 40, "gen1 brightness is feature report 05 55 AA D1 01 pct");
        const Reports ub = brightness(M("d200"), 75);
        CHECK(ub[0].bytes[1] == 0x7C && ub[0].bytes[4] == 0x0A && ub[0].bytes[5] == 2 && ub[0].bytes[9] == '7' && ub[0].bytes[10] == '5', "Ulanzi brightness is ASCII digits");
        const Reports h = hello(M("n1"), 60);
        bool hasMode = false;
        for (auto& r : h) hasMode = hasMode || (r.bytes[6] == 'M' && r.bytes[7] == 'O' && r.bytes[8] == 'D' && r.bytes[11] == '3');
        CHECK(hasMode, "Mirabox N1 is switched out of numpad mode on connect");
    }

    // ---- input
    {
        InputState st;
        uint8_t d[20] = {0x00, 0x0F, 0x00};
        d[3 + 2] = 1;
        auto e = parseInput(M("mk2"), 0x01, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].kind == Event::KeyDown && e[0].index == 2, "gen2 key report: key 3 down");
        d[3 + 2] = 0;
        e = parseInput(M("mk2"), 0x01, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].kind == Event::KeyUp && e[0].index == 2, "gen2 key report: key 3 up");
        e = parseInput(M("mk2"), 0x01, d, sizeof d, st);
        CHECK(e.empty(), "repeated state gives no events");
    }
    {
        InputState st;
        const uint8_t rot[12] = {0x03, 0x05, 0x00, 0x01, 0x00, 0xFF, 0x00, 0x03};
        auto e = parseInput(M("plus"), 0x01, rot, sizeof rot, st);
        CHECK(e.size() == 2 && e[0].kind == Event::DialTurn && e[0].index == 1 && e[0].delta == -1 && e[1].index == 3 && e[1].delta == 3, "Stream Deck + dials turn with signed clicks");
        const uint8_t press[12] = {0x03, 0x05, 0x00, 0x00, 0x00, 0x00, 0x01};
        e = parseInput(M("plus"), 0x01, press, sizeof press, st);
        CHECK(e.size() == 1 && e[0].kind == Event::DialDown && e[0].index == 2, "Stream Deck + dial 3 pressed");
        const uint8_t tap[16] = {0x02, 0x0E, 0x00, 0x01, 0x00, 0x2C, 0x01, 0x32, 0x00};
        e = parseInput(M("plus"), 0x01, tap, sizeof tap, st);
        CHECK(e.size() == 1 && e[0].kind == Event::Tap && e[0].x == 300 && e[0].y == 50, "Stream Deck + touch strip tap at (300, 50)");
    }
    {
        InputState st;
        uint8_t d[16] = {};
        d[0] = 1; // wire key 0 is the top-right key
        auto e = parseInput(M("original"), 0x01, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].index == 4, "original Stream Deck: wire key 0 is logical key 5");
    }
    {
        InputState st;
        uint8_t d[512] = {'A', 'C', 'K'};
        d[9] = 0x91;
        auto e = parseInput(M("akp03v3"), 0, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].kind == Event::DialTurn && e[0].index == 0 && e[0].delta == 1, "AKP03: left dial turned right");
        d[9] = 3;
        d[10] = 1;
        e = parseInput(M("akp03v3"), 0, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].kind == Event::KeyDown && e[0].index == 2, "AKP03 rev. 2: key 3 down");
        d[10] = 0;
        e = parseInput(M("akp03v3"), 0, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].kind == Event::KeyUp, "AKP03 rev. 2: key 3 up");
        d[9] = 13;
        d[10] = 1;
        e = parseInput(M("akp153"), 0, d, sizeof d, st);
        CHECK(e.size() == 2 && e[0].kind == Event::KeyDown && e[0].index == 0 && e[1].kind == Event::KeyUp, "AKP153 (protocol 1): device key 13 is the top-left key, reported as a tap");
        d[0] = 'X';
        CHECK(parseInput(M("akp03v3"), 0, d, sizeof d, st).empty(), "Mirabox reports without ACK are ignored");
    }
    {
        InputState st;
        uint8_t d[1024] = {0x7C, 0x7C, 0x01, 0x01, 4, 0, 0, 0, 0, 5, 1, 1};
        auto e = parseInput(M("d200"), 0, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].kind == Event::KeyDown && e[0].index == 5, "D200: key 6 down");
        d[9] = 18;
        d[10] = 2;
        d[11] = 3;
        e = parseInput(M("d200"), 0, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].kind == Event::DialTurn && e[0].index == 1 && e[0].delta == 1, "D200X: middle dial turned right");
        d[9] = 15;
        d[10] = 1;
        d[11] = 1;
        e = parseInput(M("d200"), 0, d, sizeof d, st);
        CHECK(e.size() == 1 && e[0].index == 14, "D200X: left side button is key 15");
    }

    // ---- Ulanzi bundle
    {
        std::vector<Bytes> pngs;
        for (int i = 0; i < 14; ++i) {
            juce::Image img(juce::Image::RGB, 196, 196, true);
            juce::Graphics g(img);
            g.fillAll(juce::Colour::fromHSV(float(i) / 14.0f, 0.8f, 0.8f, 1.0f));
            g.setColour(juce::Colours::white);
            g.drawText(juce::String(i), img.getBounds(), juce::Justification::centred);
            pngs.push_back(encodeKey(M("d200"), i, img));
        }
        const Bytes zip = ulanziBundle(pngs);
        juce::File::getCurrentWorkingDirectory().getChildFile("d200-bundle.zip").replaceWithData(zip.data(), zip.size()); // CI checks it with Python too
        CHECK(ulanziBundleClean(zip), "D200 bundle avoids 00 / 7C at packet boundaries");
        juce::MemoryInputStream mis(zip.data(), zip.size(), false);
        juce::ZipFile zf(mis);
        const auto* first = zf.getEntry(0);
        const auto* manifest = zf.getEntry("manifest.json");
        CHECK(first && first->filename == "dummy.txt" && manifest != nullptr && zf.getNumEntries() == 14 + 3, "D200 bundle: padding file first, 14 icons, manifest");
        if (manifest) {
            std::unique_ptr<juce::InputStream> in(zf.createStreamForEntry(*manifest));
            const juce::var mj = juce::JSON::parse(in->readEntireStreamAsString());
            CHECK(mj["3_2"]["ViewParam"][0]["Icon"].toString().startsWith("icons/") && mj["0_0"]["State"].isInt(), "D200 manifest is keyed column_row");
        }
        const Reports r = ulanziSend(zip);
        Bytes back;
        back.insert(back.end(), r[0].bytes.begin() + 9, r[0].bytes.end());
        for (size_t i = 1; i < r.size(); ++i) back.insert(back.end(), r[i].bytes.begin() + 1, r[i].bytes.end());
        back.resize(zip.size());
        const uint32_t len = uint32_t(r[0].bytes[5]) | (uint32_t(r[0].bytes[6]) << 8) | (uint32_t(r[0].bytes[7]) << 16) | (uint32_t(r[0].bytes[8]) << 24);
        CHECK(r[0].bytes[4] == 0x01 && len == zip.size() && back == zip, "D200 bundle: header carries the size, chunks rebuild the zip");
    }
}
} // namespace deckcheck

// ---------------------------------------------------------------------------------------------- the deck software
#include "deck/Deck.h"

namespace deckcheck {

/** A pretend deck: records what it was sent, and hands back input reports the test queues. */
struct FakeDeck final : Transport {
    std::mutex lock;
    std::vector<Report> sent;
    std::deque<Bytes> inbox;
    bool send(const Report& r) override {
        std::lock_guard<std::mutex> l(lock);
        sent.push_back(r);
        return true;
    }
    int receive(uint8_t* buf, int cap, int ms) override {
        {
            std::lock_guard<std::mutex> l(lock);
            if (!inbox.empty()) {
                const Bytes b = inbox.front();
                inbox.pop_front();
                const int n = std::min(cap, int(b.size()));
                std::memcpy(buf, b.data(), size_t(n));
                return n;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min(ms, 5)));
        return 0;
    }
    size_t count() {
        std::lock_guard<std::mutex> l(lock);
        return sent.size();
    }
    bool sentFeature(uint8_t a, uint8_t b) {
        std::lock_guard<std::mutex> l(lock);
        return std::any_of(sent.begin(), sent.end(), [&](auto& r) { return r.feature && r.bytes.size() > 2 && r.bytes[0] == a && r.bytes[1] == b; });
    }
    void key(int k, bool down) { // MK.2 key report
        Bytes b(1 + 3 + 15, 0);
        b[0] = 0x01;
        b[1] = 0x00;
        b[2] = 15;
        b[4 + k] = down ? 1 : 0;
        std::lock_guard<std::mutex> l(lock);
        inbox.push_back(b);
    }
};

inline juce::var o(std::initializer_list<std::pair<const char*, juce::var>> kv) {
    auto* d = new juce::DynamicObject();
    for (auto& [k, v] : kv) d->setProperty(k, v);
    return juce::var(d);
}

template <class F>
bool waitFor(DeckManager& dm, F cond, int ms = 3000) {
    for (int t = 0; t < ms; t += 10) {
        dm.tick();
        if (cond()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

/** A sheet of sample keys and strip segments, saved as deck-keys.png for a visual check. */
inline void drawSamples() {
    const int k = 144;
    juce::Image sheet(juce::Image::ARGB, k * 5 + 60, k * 2 + 120 + 40, true);
    juce::Graphics g(sheet);
    g.fillAll(juce::Colour(0xFF05080F));
    std::vector<Look> looks(5);
    looks[0].title = "Mic"; looks[0].icon = "mic"; looks[0].color = juce::Colour(0xFFFF5566);
    looks[1].title = "Mic"; looks[1].icon = "muted"; looks[1].state = Look::Muted;
    looks[2].title = "Music"; looks[2].icon = "vol3"; looks[2].value = "-6.0 dB"; looks[2].level = 0.82f; looks[2].color = juce::Colour(0xFF22CCAA);
    looks[3].title = "Robot"; looks[3].icon = "masks"; looks[3].state = Look::On;
    looks[4].title = "Ctrl+Shift+M"; looks[4].icon = "ptt";
    for (int i = 0; i < 5; ++i) g.drawImageAt(drawKey(looks[size_t(i)], k, k), 10 + i * (k + 10), 10);
    std::vector<Look> more(5);
    more[0].icon = "stopwatch"; more[0].value = "4:59"; more[0].state = Look::On;
    more[1].icon = "stopwatch"; more[1].value = "0:00"; more[1].state = Look::Alert;
    more[2].title = "Games"; more[2].icon = "folder";
    more[3].title = "Effects"; more[3].icon = "fx"; more[3].state = Look::Dim;
    more[4].empty = true;
    for (int i = 0; i < 5; ++i) g.drawImageAt(drawKey(more[size_t(i)], k, k), 10 + i * (k + 10), 20 + k);
    Look seg;
    seg.title = "Music"; seg.icon = "music"; seg.value = "-12.5 dB"; seg.level = 0.6f;
    Look segMuted = seg;
    segMuted.state = Look::Muted;
    g.drawImageAt(drawSegment(seg, 200, 100), 10, 40 + 2 * k);
    g.drawImageAt(drawSegment(segMuted, 200, 100), 220, 40 + 2 * k);
    g.drawImageAt(drawInfo("Main", "21:30", 248, 58), 430, 40 + 2 * k);
    juce::File::getCurrentWorkingDirectory().getChildFile("deck-keys.png").deleteFile();
    juce::FileOutputStream out(juce::File::getCurrentWorkingDirectory().getChildFile("deck-keys.png"));
    juce::PNGImageFormat().writeImageToStream(sheet, out);
    CHECK(out.getStatus().wasOk(), "sample key pictures drawn (deck-keys.png)");
}

inline void runManager() {
    drawSamples();
    std::printf("\n== Deck software\n");
    const juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("jm-deck-test");
    tmp.deleteRecursively();
    tmp.createDirectory();

    std::vector<juce::var> ran;
    std::vector<std::pair<bool, bool>> keyEvents;
    std::vector<juce::String> opened;
    Host host;
    host.run = [&](const juce::var& r) { ran.push_back(r); return o({{"ok", true}}); };
    host.state = [] {
        juce::Array<juce::var> chans;
        auto lv = o({{"monitor", o({{"db", -6.0}, {"mute", false}})}, {"stream", o({{"db", 0.0}, {"mute", false}})}});
        chans.add(o({{"id", "mic"}, {"name", "Mic"}, {"color", "#ff5566"}, {"icon", "mic"}, {"levels", lv}, {"voice", "off"}, {"fx", 2}, {"fxOn", 2}}));
        chans.add(o({{"id", "music"}, {"name", "Music"}, {"color", "#22ccaa"}, {"icon", "music"}, {"levels", lv}, {"fx", 0}, {"fxOn", 0}}));
        return o({{"channels", chans}, {"mixes", juce::Array<juce::var>()}, {"voices", juce::Array<juce::var>()}, {"presets", juce::Array<juce::var>()}, {"me", "Headphones (USB)"}});
    };
    host.keys = [&](const std::vector<int>&, bool d, bool u) { keyEvents.push_back({d, u}); };
    host.open = [&](const juce::String& t) { opened.push_back(t); return true; };

    FakeDeck* fake = nullptr;
    DeckManager dm(tmp, host, false);
    dm.scanner = [] {
        Found f;
        f.key = "mk2:TEST1";
        f.serial = "TEST1";
        f.model = findModel("mk2");
        return std::vector<Found>{f};
    };
    dm.opener = [&](const Found&) -> std::unique_ptr<Transport> {
        auto t = std::make_unique<FakeDeck>();
        fake = t.get();
        return t;
    };

    dm.scanNow();
    CHECK(dm.connectedCount() == 0 && fake == nullptr, "a deck is left alone until deck control is switched on");
    const juce::var v0 = dm.view();
    CHECK(v0["devices"].size() == 1 && !bool(v0["devices"][0]["on"]) && v0["devices"][0]["name"].toString() == "Stream Deck MK.2", "the deck is listed, unticked");
    dm.command("deck.enable", o({{"on", true}}));
    dm.scanNow();
    CHECK(dm.connectedCount() == 0, "switching deck control on still leaves unticked decks alone");
    dm.command("deck.device", o({{"key", "mk2:TEST1"}, {"on", true}}));
    CHECK(dm.connectedCount() == 1 && fake != nullptr, "ticking a deck connects it");
    CHECK(waitFor(dm, [&] { return fake->count() >= 1 + 15; }) && fake->sentFeature(0x03, 0x08), "it gets its brightness and every key picture");

    // Default layout: key 1 mutes the first channel.
    const juce::var view = dm.view();
    const juce::String prof = view["profiles"][0]["id"].toString(), page = view["profiles"][0]["pages"][0]["id"].toString();
    CHECK(view["profiles"][0]["model"].toString() == "mk2" && view["profiles"][0]["pages"][0]["keys"]["0"]["a"]["t"].toString() == "mute", "a starter layout is made for the deck");
    fake->key(0, true);
    fake->key(0, false);
    CHECK(waitFor(dm, [&] { return !ran.empty(); }) && ran[0]["cmd"].toString() == "channel.mute" && ran[0]["id"].toString() == "mic", "pressing key 1 mutes the Mic");

    // Push to talk: a hotkey held for as long as the key is.
    dm.command("deck.set", o({{"profile", prof}, {"page", page}, {"index", 1}, {"value", o({{"a", o({{"t", "hotkey"}, {"keys", "ctrl+shift+m"}, {"hold", true}})}})}}));
    CHECK(dm.view()["profiles"][0]["pages"][0]["keys"]["1"]["a"]["keys"].toString() == "Ctrl+Shift+M", "hotkeys are stored in a standard spelling");
    fake->key(1, true);
    CHECK(waitFor(dm, [&] { return keyEvents.size() == 1; }) && keyEvents[0].first && !keyEvents[0].second, "hold hotkey: key down presses it");
    fake->key(1, false);
    CHECK(waitFor(dm, [&] { return keyEvents.size() == 2; }) && !keyEvents[1].first && keyEvents[1].second, "hold hotkey: key up releases it");

    // Folders, through the on-screen deck.
    dm.command("deck.set", o({{"profile", prof}, {"page", page}, {"index", 2}, {"value", o({{"title", "Games"}, {"a", o({{"t", "folder"}})}})}}));
    const juce::var r1 = dm.command("deck.press", o({{"profile", prof}, {"page", page}, {"index", 2}, {"down", true}}));
    CHECK(r1["page"].toString() != page && r1["page"].toString().isNotEmpty(), "a folder key opens its folder");
    const juce::var r2 = dm.command("deck.press", o({{"profile", prof}, {"page", r1["page"]}, {"index", 0}, {"down", true}}));
    CHECK(r2["page"].toString() == page, "the folder's top-left key goes back");
    CHECK(!bool(dm.command("deck.set", o({{"profile", prof}, {"page", r1["page"]}, {"index", 0}, {"value", o({{"a", o({{"t", "switch"}})}})}}))["ok"]),
          "the folder's back key can't be replaced");

    // Inputs are checked.
    dm.command("deck.set", o({{"profile", prof}, {"page", page}, {"index", 3}, {"value", o({{"a", o({{"t", "open"}, {"target", "cmd /c del *"}})}})}}));
    CHECK(dm.view()["profiles"][0]["pages"][0]["keys"]["3"]["a"]["target"].toString().isEmpty(), "Open only accepts a web address or a full path");
    dm.command("deck.set", o({{"profile", prof}, {"page", page}, {"index", 4}, {"value", o({{"a", o({{"t", "open"}, {"target", "https://example.com/x"}})}})}}));
    dm.command("deck.press", o({{"profile", prof}, {"page", page}, {"index", 4}, {"down", true}}));
    CHECK(opened.size() == 1 && opened[0] == "https://example.com/x", "Open passes a web address on");
    dm.command("deck.set", o({{"profile", prof}, {"page", page}, {"index", 5}, {"value", o({{"a", o({{"t", "rm -rf"}})}})}}));
    CHECK(!dm.view()["profiles"][0]["pages"][0]["keys"].hasProperty("5"), "unknown actions are dropped");
    CHECK(!bool(dm.command("deck.image", o({{"data", "data:text/html;base64,PHNjcmlwdD4="}}))["ok"]), "only pictures are accepted as key images");

    // Settings survive a restart.
    {
        DeckManager again(tmp, host, false);
        const juce::var v = again.view();
        CHECK(bool(v["enabled"]) && bool(v["devices"][0]["on"]) && v["profiles"][0]["pages"][0]["keys"]["1"]["a"]["t"].toString() == "hotkey",
              "deck settings are saved");
    }

    // A Ulanzi D200 gets one bundle of every picture, built off the UI thread.
    {
        const juce::File t2 = tmp.getSiblingFile("jm-deck-test-2");
        t2.deleteRecursively();
        FakeDeck* d200 = nullptr;
        DeckManager um(t2, host, false);
        um.scanner = [] {
            Found f;
            f.key = "d200:U1";
            f.model = findModel("d200");
            return std::vector<Found>{f};
        };
        um.opener = [&](const Found&) -> std::unique_ptr<Transport> {
            auto t = std::make_unique<FakeDeck>();
            d200 = t.get();
            return t;
        };
        um.command("deck.enable", o({{"on", true}}));
        um.scanNow();
        um.command("deck.device", o({{"key", "d200:U1"}, {"on", true}}));
        auto bundleSent = [&] {
            if (!d200) return false;
            std::lock_guard<std::mutex> l(d200->lock);
            return std::any_of(d200->sent.begin(), d200->sent.end(), [](auto& r) { return r.bytes.size() == 1025 && r.bytes[1] == 0x7C && r.bytes[3] == 0x00 && r.bytes[4] == 0x01; });
        };
        CHECK(waitFor(um, bundleSent, 5000), "D200: connecting sends a full picture bundle");
        t2.deleteRecursively();
    }
    {
        const juce::File t3 = tmp.getSiblingFile("jm-deck-test-3");
        t3.deleteRecursively();
        DeckManager nm(t3, host, false);
        nm.command("deck.profile.add", o({{"model", "neo"}}));
        const juce::var keys = nm.view()["profiles"][0]["pages"][0]["keys"];
        CHECK(keys["8"]["a"]["to"].toString() == "prev" && keys["9"]["a"]["to"].toString() == "next", "Neo: the touch points change pages by default");
        t3.deleteRecursively();
    }

    // Unticking lets go and puts the deck back to its own screen.
    dm.command("deck.device", o({{"key", "mk2:TEST1"}, {"on", false}}));
    CHECK(dm.connectedCount() == 0, "unticking a deck lets go of it");
    tmp.deleteRecursively();
}
} // namespace deckcheck

// ---------------------------------------------------------------------------------------------- Build 56 features
#include "deck/DeckMacro.h"

namespace deckcheck {

inline Bytes pngBytes(juce::Colour c) {
    juce::Image img(juce::Image::RGB, 144, 144, true);
    juce::Graphics(img).fillAll(c);
    juce::MemoryOutputStream out;
    juce::PNGImageFormat().writeImageToStream(img, out);
    const auto* d = static_cast<const uint8_t*>(out.getData());
    return Bytes(d, d + out.getDataSize());
}

inline void runFeatures() {
    std::printf("\n== Deck features\n");
    setIconPack(juce::File(JM_SOURCE_DIR "/engine/ui/iconpack.js").loadFileAsString());
    CHECK(iconKnown("t:brand-twitch") || iconKnown("t:heart"), "the full icon pack loads");
    CHECK(iconKnown("tf:heart") && !iconKnown("t:no-such-icon"), "filled pack icons are known, made-up ones aren't");
    {
        Look l;
        l.icon = "tf:heart";
        l.title = "Love";
        const juce::Image img = drawKey(l, 96, 96);
        const juce::Image::BitmapData bd(img, juce::Image::BitmapData::readOnly);
        int bright = 0;
        for (int y = 20; y < 60; ++y)
            for (int x = 30; x < 66; ++x) bright += bd.getPixelColour(x, y).getBrightness() > 0.8f ? 1 : 0;
        CHECK(bright > 200, "a filled pack icon is drawn filled");
    }

    // ---- macros (Super Macro syntax)
    {
        const auto m = parseMacro("{{win}{e}}{{pause:400}}{{alt}{d}}c:\\Program Files\\{{enter}}");
        CHECK(m.size() == 5 && m[0].kind == MacroStep::Chord && m[0].vks.size() == 2 && m[0].vks[0] == 0x5B && m[0].vks[1] == 'E', "macro: {{win}{e}} is Win+E");
        CHECK(m[1].kind == MacroStep::Pause && m[1].ms == 400 && m[3].kind == MacroStep::Text && m[3].text == "c:\\Program Files\\" && m[4].vks[0] == 0x0D,
              "macro: pause, typed text and {{enter}}");
        const auto n = parseMacro("hi\nthere{{//}} note\n{{keypress:c:3:100}}{{mscrollup:2}}{{VK_A}}");
        int chords = 0, pauses = 0;
        for (auto& s : n) { chords += s.kind == MacroStep::Chord ? 1 : 0; pauses += s.kind == MacroStep::Pause ? 1 : 0; }
        CHECK(n[0].text == "hi" && n[1].vks[0] == 0x0D && n[2].text == "there", "macro: a new line presses Enter, comments are skipped");
        CHECK(chords == 1 + 3 + 1 && pauses == 2, "macro: keypress repeats with waits between");
        CHECK(parseMacro("{{nonsense}{zz}}ok").size() == 1, "macro: unknown keys are skipped, not typed");
        {
            const auto ms = parseMacro("{{mleftclick}}{{mscrollup:2}}");
            CHECK(ms.size() == 2 && ms[0].kind == MacroStep::Mouse && ms[0].text == "left" && ms[1].text == "scroll" && ms[1].x == 2, "macro: mouse clicks and scrolling");
        }
        CHECK(macroDuration(parseMacro("{{pause:250}}{{pause:250}}")) == 500, "macro duration adds its pauses");
    }

    // ---- Stream Deck profile import (made-up profile in the real format)
    const juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("jm-deck-features");
    tmp.deleteRecursively();
    std::vector<juce::var> ran;
    std::vector<std::vector<int>> vks;
    std::vector<juce::String> opened;
    std::vector<juce::String> sounds;
    juce::String fg = "explorer.exe";
    Host host;
    host.run = [&](const juce::var& r) { ran.push_back(r); return o({{"ok", true}}); };
    host.state = [] { return o({{"channels", juce::Array<juce::var>()}}); };
    host.keys = [&](const std::vector<int>& v, bool, bool) { vks.push_back(v); };
    host.open = [&](const juce::String& t) { opened.push_back(t); return true; };
    host.foreground = [&] { return fg; };
    host.playSound = [&](const juce::File& f, float, const juce::String& mix, bool) { sounds.push_back(f.getFileName() + "|" + mix); return 3; };
    host.soundPlaying = [](int) { return false; };
    DeckManager dm(tmp, host, false);
    {
        DeckManager::Files files;
        auto putJson = [&](const juce::String& path, const juce::String& json) { files[path] = juce::MemoryBlock(json.toRawUTF8(), json.getNumBytesAsUTF8()); };
        putJson("manifest.json", R"({"Device":{"Model":"20GAA9902"},"Name":"Gaming","Pages":{"Current":"aaaa","Pages":["aaaa","bbbb"]},"Version":"3.0"})");
        putJson("Profiles/AAAA/manifest.json", R"({"Controllers":[{"Type":"Keypad","Actions":{
            "2,0":{"UUID":"com.elgato.streamdeck.system.hotkey","Settings":{"Hotkeys":[{"KeyCmd":true,"KeyCtrl":false,"KeyModifiers":9,"KeyOption":false,"KeyShift":true,"VKeyCode":83},{"VKeyCode":-1}]},"State":0,"States":[{"Image":"Images/A.png","Title":"Screen\n\n\nShot","ShowTitle":true,"TitleAlignment":"top","TitleColor":"#ff0000","FontSize":16}]},
            "0,0":{"UUID":"com.elgato.streamdeck.profile.openchild","Settings":{"ProfileUUID":"cccc"},"States":[{"Title":"Apps"}]},
            "0,2":{"UUID":"com.elgato.streamdeck.system.multimedia","Settings":{"actionIdx":5},"States":[{}]},
            "1,1":{"UUID":"com.elgato.streamdeck.system.text","Settings":{"pastedText":"gg","isSendingEnter":true},"States":[{}]},
            "1,0":{"UUID":"com.elgato.streamdeck.system.website","Settings":{"path":"https://twitch.tv","openInBrowser":true},"States":[{}]},
            "3,0":{"UUID":"com.barraider.supermacro","Settings":{"inputText":"{{ctrl}{c}}","longPressInputText":"{{ctrl}{v}}"},"States":[{}]},
            "4,0":{"UUID":"com.pixelslasher.jimmymixer.mute","Settings":{"channel":"mic","mix":"all"},"States":[{}]},
            "4,1":{"UUID":"com.barraider.keystrokeptt","Settings":{"command":"{{f13}}"},"States":[{}]},
            "4,2":{"UUID":"com.someone.weather","Name":"Weather","Settings":{},"States":[{}]},
            "9,9":{"UUID":"com.elgato.streamdeck.system.text","Settings":{"pastedText":"x"},"States":[{}]}}}],"Name":""})");
        files["Profiles/AAAA/Images/A.png"] = [&] { const Bytes b = pngBytes(juce::Colours::orange); return juce::MemoryBlock(b.data(), b.size()); }();
        putJson("Profiles/BBBB/manifest.json", R"({"Controllers":[{"Type":"Keypad","Actions":{"0,2":{"UUID":"com.elgato.streamdeck.page.previous","Settings":{},"States":[{}]}}}],"Name":""})");
        putJson("Profiles/CCCC/manifest.json", R"({"Controllers":[{"Type":"Keypad","Actions":{"0,0":{"UUID":"com.elgato.streamdeck.profile.backtoparent","Settings":{},"States":[{}]},
            "1,1":{"UUID":"com.elgato.streamdeck.system.open","Settings":{"path":"mspaint"},"States":[{}]}}}],"Name":""})");
        juce::StringArray skipped;
        int keys = 0;
        const juce::var p = dm.importProfile(files, {}, skipped, keys);
        CHECK(p.isObject() && p["model"].toString() == "mk2" && p["name"].toString() == "Gaming", "import: an MK.2 profile becomes an MK.2 layout");
        auto* pages = p["pages"].getArray();
        CHECK(pages && pages->size() == 3, "import: two pages and the folder");
        if (pages && pages->size() == 3) {
            const juce::var k = (*pages)[0]["keys"];
            CHECK(k["2"]["a"]["keys"].toString() == "Shift+Win+S" || k["2"]["a"]["keys"].toString() == "Win+Shift+S", "import: hotkey Win+Shift+S");
            CHECK(k["2"]["img"].toString().length() == 16 && k["2"]["title"].toString() == "Screen Shot" && k["2"]["tpos"] == "top" && k["2"]["tcolor"] == "#ff0000"
                      && k["2"]["tsize"] == "l",
                  "import: picture, title (one line), its position, colour and size");
            CHECK(k["10"]["a"]["key"].toString() == "volup" && k["6"]["a"]["text"].toString() == "gg" && bool(k["6"]["a"]["enter"]), "import: media key and text");
            CHECK(k["1"]["a"]["target"].toString() == "https://twitch.tv", "import: website");
            CHECK(k["3"]["a"]["t"].toString() == "macro" && k["3"]["h"]["script"].toString() == "{{ctrl}{v}}", "import: Super Macro, with its long press");
            CHECK(k["9"]["a"]["t"].toString() == "hotkey" && k["9"]["a"]["keys"].toString() == "F13" && bool(k["9"]["a"]["hold"]), "import: Keystroke PTT is a held hotkey");
            CHECK(k["4"]["a"]["t"].toString() == "mute" && k["4"]["a"]["ch"].toString() == "mic", "import: Jimmy Mixer's old plugin keys keep working");
            const juce::String folder = k["0"]["a"]["page"].toString();
            CHECK((*pages)[2]["id"].toString() == folder && (*pages)[2]["parent"] == (*pages)[0]["id"] && (*pages)[2]["keys"]["6"]["a"]["target"].toString() == "mspaint",
                  "import: folder page, opened from its key, with an app opened by name");
            CHECK((*pages)[1]["keys"]["10"]["a"]["to"].toString() == "prev", "import: previous page key");
        }
        CHECK(skipped.joinIntoString("|").contains("Weather") && skipped.joinIntoString("|").contains("doesn't fit"), "import: says what it couldn't bring over");
    }

    // ---- long press, two-state keys, counters, smart pages, sounds (through the on-screen deck)
    const juce::var r = dm.command("deck.profile.add", o({{"model", "mk2"}}));
    const juce::String prof = r["id"].toString();
    auto profOf = [&] { for (auto& p : *dm.view()["profiles"].getArray()) if (p["id"].toString() == prof) return p; return juce::var(); };
    const juce::String page = profOf()["pages"][0]["id"].toString();
    auto set = [&](int i, const juce::var& v) { return dm.command("deck.set", o({{"profile", prof}, {"page", page}, {"index", i}, {"value", v}})); };
    auto press = [&](int i, bool down) { return dm.command("deck.press", o({{"profile", prof}, {"page", page}, {"index", i}, {"down", down}})); };
    auto key = [&](int i) { return profOf()["pages"][0]["keys"][juce::Identifier(juce::String(i))]; };

    set(0, o({{"a", o({{"t", "hotkey"}, {"keys", "f13"}})}, {"h", o({{"t", "hotkey"}, {"keys", "f14"}})}, {"tpos", "middle"}, {"tsize", "xl"}, {"tcolor", "red"}}));
    CHECK(key(0)["tpos"] == "middle" && !key(0).hasProperty("tsize") && !key(0).hasProperty("tcolor"), "title style: good values kept, bad ones dropped");
    vks.clear();
    press(0, true);
    press(0, false);
    CHECK(vks.size() == 1 && vks[0][0] == 0x7C, "long-press key: a short press runs the main action");
    press(0, true);
    waitFor(dm, [&] { return !vks.empty() && vks.size() == 2; }, 1500);
    press(0, false);
    CHECK(vks.size() == 2 && vks[1][0] == 0x7D, "long-press key: holding runs the long one (and only that)");

    set(1, o({{"a", o({{"t", "switch2"}, {"a1", o({{"t", "hotkey"}, {"keys", "f15"}})}, {"a2", o({{"t", "hotkey"}, {"keys", "f16"}})}})}}));
    vks.clear();
    for (int i = 0; i < 3; ++i) { press(1, true); press(1, false); }
    CHECK(vks.size() == 3 && vks[0][0] == 0x7E && vks[1][0] == 0x7F && vks[2][0] == 0x7E, "two-state key alternates its two actions");

    set(2, o({{"a", o({{"t", "counter"}, {"step", 2}})}}));
    for (int i = 0; i < 3; ++i) { press(2, true); press(2, false); }
    auto count = [&] { return int(dm.view()["profiles"].isArray() ? 0 : 0) + 0; };
    juce::ignoreUnused(count);
    press(2, true);
    waitFor(dm, [&] { return false; }, 700);
    press(2, false);
    set(3, o({{"a", o({{"t", "counter"}})}}));
    for (int i = 0; i < 2; ++i) { press(3, true); press(3, false); }
    {
        const juce::var st = juce::JSON::parse(tmp.getChildFile("decks.json"));
        juce::ignoreUnused(st);
    }
    // the counter values are drawn on the keys; check them through the saved state after a save
    dm.command("deck.page.rename", o({{"profile", prof}, {"page", page}, {"name", "Main"}})); // forces a save
    {
        const juce::var st = juce::JSON::parse(tmp.getChildFile("decks.json"))["state"]["counters"];
        CHECK(int(st[juce::Identifier(prof + "/" + page + "/2")]) == 0 && int(st[juce::Identifier(prof + "/" + page + "/3")]) == 2,
              "counter counts up, and a long press resets it");
    }

    set(4, o({{"a", o({{"t", "open"}, {"target", "ms-settings:sound"}})}}));
    set(5, o({{"a", o({{"t", "open"}, {"target", "javascript:alert(1)"}})}}));
    CHECK(key(4)["a"]["target"].toString() == "ms-settings:sound" && key(5)["a"]["target"].toString().isEmpty(), "Open: known app links yes, other schemes no");
    set(6, o({{"a", o({{"t", "close"}, {"exe", "Discord.exe"}})}}));
    set(7, o({{"a", o({{"t", "close"}, {"exe", "..\\evil.exe"}})}}));
    CHECK(key(6)["a"]["exe"].toString() == "discord.exe" && key(7)["a"]["exe"].toString().isEmpty(), "Close app: only a plain .exe name");
    set(8, o({{"a", o({{"t", "http"}, {"method", "POST"}, {"url", "file:///c:/x"}})}}));
    CHECK(key(8)["a"]["url"].toString().isEmpty(), "web request: only http(s) addresses");

    tmp.getChildFile("deck-sounds").createDirectory();
    tmp.getChildFile("deck-sounds").getChildFile("0123456789abcdef.wav").replaceWithText("not really audio");
    set(9, o({{"a", o({{"t", "sound"}, {"file", "0123456789abcdef.wav"}, {"mix", "stream"}})}}));
    set(10, o({{"a", o({{"t", "sound"}, {"file", "../../secrets.wav"}})}}));
    press(9, true);
    press(9, false);
    CHECK(sounds.size() == 1 && sounds[0] == "0123456789abcdef.wav|stream", "sound key plays its file on the mix it's set to");
    CHECK(key(10)["a"]["file"].toString().isEmpty(), "sound keys only point at their own copies");

    // Smart page: a page that follows an app, on a connected deck.
    const juce::String game = dm.command("deck.page.add", o({{"profile", prof}, {"name", "Game"}}))["id"].toString();
    CHECK(bool(dm.command("deck.page.app", o({{"profile", prof}, {"page", game}, {"app", "Game.exe"}}))["ok"]), "a page can follow an app");
    CHECK(!bool(dm.command("deck.page.app", o({{"profile", prof}, {"page", game}, {"app", "c:\\x\\game.exe"}}))["ok"]), "...by its .exe name only");
    FakeDeck* fake = nullptr;
    dm.scanner = [] { Found f; f.key = "mk2:F1"; f.model = findModel("mk2"); return std::vector<Found>{f}; };
    dm.opener = [&](const Found&) -> std::unique_ptr<Transport> { auto t = std::make_unique<FakeDeck>(); fake = t.get(); return t; };
    dm.command("deck.enable", o({{"on", true}}));
    dm.scanNow();
    dm.command("deck.device", o({{"key", "mk2:F1"}, {"on", true}, {"profile", prof}}));
    dm.command("deck.device", o({{"key", "mk2:F1"}, {"profile", prof}}));
    auto devPage = [&] { return dm.view()["devices"][0]["page"].toString(); };
    CHECK(devPage() == page, "the deck starts on the first page");
    fg = "game.exe";
    CHECK(waitFor(dm, [&] { return devPage() == game; }, 2000), "the game's page shows while the game is in front");
    fg = "explorer.exe";
    CHECK(waitFor(dm, [&] { return devPage() == page; }, 2000), "...and the deck goes back when it isn't");
    tmp.deleteRecursively();
}
} // namespace deckcheck
