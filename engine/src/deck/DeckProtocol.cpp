#include "DeckProtocol.h"

#include <algorithm>
#include <cstring>

namespace jm::deck {

namespace {
constexpr uint16_t kElgato = 0x0FD9, kCorsair = 0x1B1C, kUlanzi = 0x2207;

Model elgato(const char* id, const char* name, Family f, int cols, int rows, int px, ImageFormat fmt, Transform tf) {
    Model m{id, name, f};
    m.cols = cols;
    m.rows = rows;
    m.keyW = m.keyH = px;
    m.format = fmt;
    m.tf = tf;
    return m;
}

std::vector<Model> buildModels() {
    std::vector<Model> v;
    const Transform none{}, rot180{true, true, false}, ccw{false, true, true}, cw{true, false, true};

    // ---- Elgato
    auto original = elgato("original", "Stream Deck (original)", Family::ElgatoOriginal, 5, 3, 72, ImageFormat::Bmp, {true, false, false});
    original.rtl = true;
    original.bmpPpm = 3780;
    v.push_back(original);
    auto mini = elgato("mini", "Stream Deck Mini", Family::ElgatoMini, 3, 2, 80, ImageFormat::Bmp, ccw);
    mini.bmpPpm = 2835;
    v.push_back(mini);
    v.push_back(elgato("mk2", "Stream Deck MK.2", Family::ElgatoGen2, 5, 3, 72, ImageFormat::Jpeg, rot180));
    v.push_back(elgato("xl", "Stream Deck XL", Family::ElgatoGen2, 8, 4, 96, ImageFormat::Jpeg, rot180));
    auto plus = elgato("plus", "Stream Deck +", Family::ElgatoGen2, 4, 2, 120, ImageFormat::Jpeg, none);
    plus.dials = 4;
    plus.screen = Screen::PlusStrip;
    plus.screenW = 800;
    plus.screenH = 100;
    v.push_back(plus);
    auto plusXl = elgato("plusxl", "Stream Deck + XL", Family::ElgatoGen2, 9, 4, 112, ImageFormat::Jpeg, ccw);
    plusXl.dials = 6;
    plusXl.screen = Screen::PlusStrip;
    plusXl.screenW = 1200;
    plusXl.screenH = 100;
    plusXl.screenTf = ccw;
    v.push_back(plusXl);
    auto neo = elgato("neo", "Stream Deck Neo", Family::ElgatoGen2, 4, 2, 96, ImageFormat::Jpeg, rot180);
    neo.buttons = 2;
    neo.screen = Screen::NeoInfo;
    neo.screenW = 248;
    neo.screenH = 58;
    neo.screenTf = rot180;
    v.push_back(neo);
    auto studio = elgato("studio", "Stream Deck Studio", Family::ElgatoGen2, 16, 2, 144, ImageFormat::Jpeg, none);
    studio.keyH = 112;
    studio.dials = 2;
    v.push_back(studio);
    auto pedal = elgato("pedal", "Stream Deck Pedal", Family::ElgatoPedal, 0, 0, 0, ImageFormat::None, none);
    pedal.buttons = 3;
    v.push_back(pedal);
    auto k100 = elgato("k100", "Corsair Galleon K100 SD", Family::ElgatoGen2, 3, 4, 160, ImageFormat::Jpeg, none);
    k100.dials = 2;
    k100.screen = Screen::PlusStrip;
    k100.screenW = 720;
    k100.screenH = 384;
    v.push_back(k100);

    // ---- Ulanzi
    auto d200 = elgato("d200", "Ulanzi D200", Family::Ulanzi, 5, 3, 196, ImageFormat::Png, none);
    d200.wideKey = 13;
    d200.buttons = 2;
    d200.dials = 3;
    v.push_back(d200);

    // ---- Ajazz / Mirabox family
    auto akp153 = elgato("akp153", "Ajazz AKP153", Family::Mirabox, 6, 3, 85, ImageFormat::Jpeg, ccw);
    akp153.pv = 1;
    akp153.mmap = 1;
    v.push_back(akp153);
    auto akp153v3 = akp153;
    akp153v3.id = "akp153v3";
    akp153v3.name = "Ajazz AKP153 (rev. 2)";
    akp153v3.pv = 3;
    akp153v3.keyW = akp153v3.keyH = 95;
    akp153v3.smallKeysAt5 = true;
    v.push_back(akp153v3);
    auto akp03 = elgato("akp03", "Ajazz AKP03", Family::Mirabox, 3, 2, 60, ImageFormat::Jpeg, none);
    akp03.pv = 2;
    akp03.mmap = 2;
    akp03.buttons = 3;
    akp03.dials = 3;
    v.push_back(akp03);
    auto akp03v3 = akp03;
    akp03v3.id = "akp03v3";
    akp03v3.name = "Ajazz AKP03 (rev. 2)";
    akp03v3.pv = 3;
    akp03v3.keyW = akp03v3.keyH = 64;
    akp03v3.tf = cw;
    v.push_back(akp03v3);
    auto n1 = elgato("n1", "Mirabox N1", Family::Mirabox, 3, 5, 108, ImageFormat::Jpeg, none);
    n1.keyH = 104;
    n1.pv = 3;
    n1.mmap = 3;
    n1.mode = 3;
    n1.buttons = 2;
    n1.dials = 1;
    v.push_back(n1);
    return v;
}

std::vector<UsbId> buildIds() {
    return {
        {kElgato, 0x0060, "original"}, {kElgato, 0x0063, "mini"}, {kElgato, 0x0090, "mini"}, {kElgato, 0x00B3, "mini"},
        {kElgato, 0x00B8, "mini"}, // 6 Module
        {kElgato, 0x006D, "mk2"}, {kElgato, 0x0080, "mk2"}, {kElgato, 0x00A5, "mk2"}, {kElgato, 0x00B9, "mk2"}, {kElgato, 0x00E4, "mk2"},
        {kElgato, 0x006C, "xl"}, {kElgato, 0x008F, "xl"}, {kElgato, 0x00BA, "xl"},
        {kElgato, 0x0084, "plus"}, {kElgato, 0x00C6, "plusxl"}, {kElgato, 0x009A, "neo"}, {kElgato, 0x00AA, "studio"},
        {kElgato, 0x0086, "pedal"}, {kCorsair, 0x2B18, "k100"},
        {kUlanzi, 0x0019, "d200"},
        // AKP153 and its re-badges (3 x 6)
        {0x5548, 0x6670, "akp153"}, {0x5548, 0x6674, "akp153"}, {0x0300, 0x1010, "akp153"}, {0x0300, 0x1020, "akp153"},
        {0x0B00, 0x1000, "akp153"}, {0x0C00, 0x1000, "akp153"}, {0x0A00, 0x1001, "akp153"}, {0x0500, 0x1001, "akp153"},
        {0x0600, 0x1000, "akp153"}, {0x0400, 0x1000, "akp153"},
        {0x6603, 0x1014, "akp153v3"}, {0x6603, 0x1005, "akp153v3"}, {0x0300, 0x3010, "akp153v3"}, {0x0300, 0x3011, "akp153v3"},
        {0x0B00, 0x1005, "akp153v3"}, {0x1500, 0x3003, "akp153v3"}, {0x1500, 0x3005, "akp153v3"},
        // AKP03 and its re-badges (2 x 3, three side keys, three dials)
        {0x0300, 0x1001, "akp03"}, {0x0300, 0x1002, "akp03"}, {0x0300, 0x1003, "akp03"}, {0x6602, 0x1000, "akp03"},
        {0x6602, 0x1002, "akp03"}, {0x0B00, 0x1001, "akp03"},
        {0x0300, 0x3002, "akp03v3"}, {0x0300, 0x3003, "akp03v3"}, {0x6603, 0x1002, "akp03v3"}, {0x6603, 0x1003, "akp03v3"},
        {0x1500, 0x3001, "akp03v3"}, {0x5548, 0x1001, "akp03v3"}, {0x0200, 0x2000, "akp03v3"},
        {0x6603, 0x1000, "n1"}, {0x0300, 0x3007, "n1"},
    };
}

// AKP153: logical (row-major 3 x 6) -> the device's key number, and back (from the OpenDeck AKP153 plugin's tables).
constexpr int kAkp153ToWire[18] = {12, 9, 6, 3, 0, 15, 13, 10, 7, 4, 1, 16, 14, 11, 8, 5, 2, 17};
constexpr int kAkp153FromWire[18] = {4, 10, 16, 3, 9, 15, 2, 8, 14, 1, 7, 13, 0, 6, 12, 5, 11, 17};

void put16(Bytes& b, size_t at, unsigned v) {
    b[at] = uint8_t(v & 0xFF);
    b[at + 1] = uint8_t((v >> 8) & 0xFF);
}

/** Mirabox command: report id 0, "CRT\0\0", then the command; one full packet. */
Report crt(const Model& m, std::initializer_list<uint8_t> cmd) {
    Report r;
    r.bytes = {0x00, 'C', 'R', 'T', 0x00, 0x00};
    r.bytes.insert(r.bytes.end(), cmd);
    r.bytes.resize(size_t(1 + (m.pv >= 2 ? 1024 : 512)), 0);
    return r;
}

Report feature(std::initializer_list<uint8_t> b, size_t len) {
    Report r;
    r.feature = true;
    r.bytes = b;
    r.bytes.resize(len, 0);
    return r;
}

/** RGB pixels of `img` drawn at w x h, then flipped / swapped the way the panel wants. */
std::vector<uint8_t> transformed(const juce::Image& src, int w, int h, Transform tf, int& outW, int& outH) {
    juce::Image fit(juce::Image::RGB, w, h, true);
    {
        juce::Graphics g(fit);
        g.fillAll(juce::Colours::black);
        if (src.isValid()) {
            g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
            g.drawImage(src, juce::Rectangle<float>(0, 0, float(w), float(h)));
        }
    }
    outW = tf.transpose ? h : w;
    outH = tf.transpose ? w : h;
    std::vector<uint8_t> px(size_t(outW * outH * 3));
    const juce::Image::BitmapData bd(fit, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < outH; ++y)
        for (int x = 0; x < outW; ++x) {
            int x2 = tf.xFlip ? outW - x - 1 : x;
            int y2 = tf.yFlip ? outH - y - 1 : y;
            if (tf.transpose) std::swap(x2, y2);
            const juce::Colour c = bd.getPixelColour(x2, y2);
            uint8_t* d = px.data() + (size_t(y) * size_t(outW) + size_t(x)) * 3;
            d[0] = c.getRed();
            d[1] = c.getGreen();
            d[2] = c.getBlue();
        }
    return px;
}

Bytes toJpeg(const std::vector<uint8_t>& rgb, int w, int h, float quality = 0.9f) {
    juce::Image img(juce::Image::RGB, w, h, false);
    {
        juce::Image::BitmapData bd(img, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint8_t* s = rgb.data() + (size_t(y) * size_t(w) + size_t(x)) * 3;
                bd.setPixelColour(x, y, juce::Colour(s[0], s[1], s[2]));
            }
    }
    juce::MemoryOutputStream out;
    juce::JPEGImageFormat jpg;
    jpg.setQuality(quality);
    jpg.writeImageToStream(img, out);
    const auto* d = static_cast<const uint8_t*>(out.getData());
    return Bytes(d, d + out.getDataSize());
}

/** 24-bit BMP exactly as the gen1 firmware wants it: BGR, rows in the order given, positive height. */
Bytes toBmp(const std::vector<uint8_t>& rgb, int w, int h, int ppm) {
    const size_t body = size_t(w * h * 3);
    Bytes b(54 + body, 0);
    auto le32 = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + size_t(i)] = uint8_t((v >> (8 * i)) & 0xFF); };
    b[0] = 'B';
    b[1] = 'M';
    le32(2, uint32_t(body + 54));
    le32(10, 54);
    le32(14, 40);
    le32(18, uint32_t(w));
    le32(22, uint32_t(h));
    b[26] = 1;
    b[28] = 24;
    le32(34, uint32_t(body));
    le32(38, uint32_t(ppm));
    le32(42, uint32_t(ppm));
    for (size_t i = 0; i < size_t(w * h); ++i) {
        b[54 + i * 3] = rgb[i * 3 + 2];
        b[54 + i * 3 + 1] = rgb[i * 3 + 1];
        b[54 + i * 3 + 2] = rgb[i * 3];
    }
    return b;
}

/** Image bytes split into 1024-byte reports, each starting with `header` (built per part). */
template <class HeaderFn>
Reports chunked(const Bytes& data, size_t headerLen, size_t reportLen, HeaderFn header) {
    Reports out;
    const size_t room = reportLen - headerLen;
    size_t left = data.size(), part = 0;
    do {
        const size_t n = std::min(left, room);
        Report r;
        r.bytes.assign(reportLen, 0);
        header(r.bytes, part, left <= room, n);
        const size_t from = data.size() - left;
        if (n) std::memcpy(r.bytes.data() + headerLen, data.data() + from, n);
        out.push_back(std::move(r));
        left -= n;
        ++part;
    } while (left > 0);
    return out;
}

uint64_t fnv1a(const Bytes& b) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t c : b) h = (h ^ c) * 1099511628211ull;
    return h;
}
} // namespace

const std::vector<Model>& models() {
    static const std::vector<Model> v = buildModels();
    return v;
}
const std::vector<UsbId>& usbIds() {
    static const std::vector<UsbId> v = buildIds();
    return v;
}
const Model* findModel(const juce::String& id) {
    for (auto& m : models())
        if (id == m.id) return &m;
    return nullptr;
}
const Model* findModel(uint16_t vid, uint16_t pid) {
    for (auto& u : usbIds())
        if (u.vid == vid && u.pid == pid) return findModel(juce::String(u.model));
    return nullptr;
}
bool knownVendor(uint16_t vid) {
    for (auto& u : usbIds())
        if (u.vid == vid) return true;
    return false;
}

// ---------------------------------------------------------------------------------------------- keys
int wireKey(const Model& m, int key) {
    if (m.rtl && key < m.cols * m.rows) return (key / m.cols) * m.cols + (m.cols - 1 - key % m.cols);
    if (m.mmap == 1 && key >= 0 && key < 18) return kAkp153ToWire[key];
    return key;
}
int logicalKey(const Model& m, int wire) {
    if (m.rtl && wire >= 0 && wire < m.cols * m.rows) return (wire / m.cols) * m.cols + (m.cols - 1 - wire % m.cols);
    if (m.mmap == 1) return wire >= 0 && wire < 18 ? kAkp153FromWire[wire] : -1;
    return wire >= 0 && wire < m.keyCount() ? wire : -1;
}
juce::Rectangle<int> keySize(const Model& m, int key) {
    if (m.smallKeysAt5 && (key == 5 || key == 11 || key == 17)) return {0, 0, 82, 82};
    return {0, 0, m.keyW, m.keyH};
}

Bytes encodeKey(const Model& m, int key, const juce::Image& upright) {
    const auto sz = keySize(m, key);
    int w = 0, h = 0;
    const auto px = transformed(upright, sz.getWidth(), sz.getHeight(), m.tf, w, h);
    switch (m.format) {
        case ImageFormat::Bmp: return toBmp(px, w, h, m.bmpPpm);
        case ImageFormat::Jpeg: return toJpeg(px, w, h);
        case ImageFormat::Png: {
            juce::Image img(juce::Image::RGB, w, h, false);
            juce::Image::BitmapData bd(img, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const uint8_t* s = px.data() + (size_t(y) * size_t(w) + size_t(x)) * 3;
                    bd.setPixelColour(x, y, juce::Colour(s[0], s[1], s[2]));
                }
            juce::MemoryOutputStream out;
            juce::PNGImageFormat().writeImageToStream(img, out);
            const auto* d = static_cast<const uint8_t*>(out.getData());
            return Bytes(d, d + out.getDataSize());
        }
        case ImageFormat::None: break;
    }
    return {};
}

Bytes encodeScreen(const Model& m, const juce::Image& upright) {
    if (!upright.isValid()) return {};
    int w = 0, h = 0;
    const auto px = transformed(upright, upright.getWidth(), upright.getHeight(), m.screenTf, w, h);
    return toJpeg(px, w, h);
}

Reports keyImage(const Model& m, int key, const Bytes& img) {
    const int wire = wireKey(m, key);
    switch (m.family) {
        case Family::ElgatoOriginal: {
            // Two 8191-byte reports, each carrying half of the BMP.
            const size_t half = img.size() / 2;
            Reports out;
            for (int part = 1; part <= 2; ++part) {
                Report r;
                r.bytes.assign(8191, 0);
                r.bytes[0] = 0x02;
                r.bytes[1] = 0x01;
                r.bytes[2] = uint8_t(part);
                r.bytes[4] = part == 2 ? 1 : 0;
                r.bytes[5] = uint8_t(wire + 1);
                const size_t from = part == 1 ? 0 : half, n = part == 1 ? half : img.size() - half;
                std::memcpy(r.bytes.data() + 16, img.data() + from, std::min<size_t>(n, 8191 - 16));
                out.push_back(std::move(r));
            }
            return out;
        }
        case Family::ElgatoMini:
            return chunked(img, 16, 1024, [&](Bytes& b, size_t part, bool last, size_t) {
                b[0] = 0x02;
                b[1] = 0x01;
                b[2] = uint8_t(part);
                b[4] = last ? 1 : 0;
                b[5] = uint8_t(wire + 1);
            });
        case Family::ElgatoGen2:
            return chunked(img, 8, 1024, [&](Bytes& b, size_t part, bool last, size_t n) {
                b[0] = 0x02;
                b[1] = 0x07;
                b[2] = uint8_t(wire);
                b[3] = last ? 1 : 0;
                put16(b, 4, unsigned(n));
                put16(b, 6, unsigned(part));
            });
        case Family::Mirabox: {
            const size_t pkt = m.pv >= 2 ? 1024 : 512;
            Reports out;
            out.push_back(crt(m, {'B', 'A', 'T', 0, 0, uint8_t((img.size() >> 8) & 0xFF), uint8_t(img.size() & 0xFF), uint8_t(wire + 1)}));
            for (size_t at = 0; at < img.size(); at += pkt) {
                Report r;
                r.bytes.assign(pkt + 1, 0);
                std::memcpy(r.bytes.data() + 1, img.data() + at, std::min(pkt, img.size() - at));
                out.push_back(std::move(r));
            }
            return out;
        }
        case Family::ElgatoPedal:
        case Family::Ulanzi: break;
    }
    return {};
}

Reports screenImage(const Model& m, int x, int y, int w, int h, const Bytes& jpeg) {
    if (m.screen == Screen::PlusStrip)
        return chunked(jpeg, 16, 1024, [&](Bytes& b, size_t part, bool last, size_t n) {
            b[0] = 0x02;
            b[1] = 0x0C;
            put16(b, 2, unsigned(x));
            put16(b, 4, unsigned(y));
            put16(b, 6, unsigned(w));
            put16(b, 8, unsigned(h));
            b[10] = last ? 1 : 0;
            put16(b, 11, unsigned(part));
            put16(b, 13, unsigned(n));
        });
    if (m.screen == Screen::NeoInfo)
        return chunked(jpeg, 8, 1024, [&](Bytes& b, size_t part, bool last, size_t n) {
            b[0] = 0x02;
            b[1] = 0x0B;
            b[3] = last ? 1 : 0;
            put16(b, 4, unsigned(n));
            put16(b, 6, unsigned(part));
        });
    return {};
}

Reports brightness(const Model& m, int pct) {
    pct = std::clamp(pct, 0, 100);
    switch (m.family) {
        case Family::ElgatoOriginal:
        case Family::ElgatoMini: return {feature({0x05, 0x55, 0xAA, 0xD1, 0x01, uint8_t(pct)}, 17)};
        case Family::ElgatoGen2: return {feature({0x03, 0x08, uint8_t(pct)}, 32)};
        case Family::Mirabox: return {crt(m, {'L', 'I', 'G', 0, 0, uint8_t(pct)})};
        case Family::Ulanzi: {
            const auto s = std::to_string(pct);
            return {ulanziPacket(0x000A, Bytes(s.begin(), s.end()), uint32_t(s.size()))};
        }
        case Family::ElgatoPedal: break;
    }
    return {};
}

Reports hello(const Model& m, int pct) {
    Reports out;
    if (m.family == Family::Mirabox) {
        out.push_back(crt(m, {'D', 'I', 'S'}));
        out.push_back(crt(m, {'L', 'I', 'G', 0, 0, uint8_t(std::clamp(pct, 0, 100))}));
        if (m.mode >= 0) out.push_back(crt(m, {'M', 'O', 'D', 0, 0, uint8_t('0' + m.mode)}));
        out.push_back(crt(m, {'C', 'L', 'E', 0, 0, 0, 0xFF}));
        if (m.pv >= 2) out.push_back(crt(m, {'S', 'T', 'P'}));
        return out;
    }
    out = brightness(m, pct);
    if (m.family == Family::Ulanzi) {
        // Wide screen in picture mode: Jimmy Mixer draws it like any other key.
        const std::string s = "2|0|0|00:00:00|0";
        out.push_back(ulanziPacket(0x0006, Bytes(s.begin(), s.end()), uint32_t(s.size())));
    }
    return out;
}

int keepAliveMs(const Model& m) {
    if (m.family == Family::Mirabox) return 10000;
    if (m.family == Family::Ulanzi) return 5000;
    return 0;
}
Reports keepAlive(const Model& m, int pct) {
    if (m.family == Family::Mirabox) return {crt(m, {'C', 'O', 'N', 'N', 'E', 'C', 'T'})};
    if (m.family == Family::Ulanzi) return brightness(m, pct);
    return {};
}
Reports flush(const Model& m) {
    if (m.family == Family::Mirabox) return {crt(m, {'S', 'T', 'P'})};
    return {};
}
Reports goodbye(const Model& m) {
    switch (m.family) {
        case Family::ElgatoOriginal:
        case Family::ElgatoMini: return {feature({0x0B, 0x63}, 17)};
        case Family::ElgatoGen2: return {feature({0x03, 0x02}, 32)};
        case Family::Mirabox: return {crt(m, {'C', 'L', 'E', 0, 0, 'D', 'C'}), crt(m, {'H', 'A', 'N'})};
        case Family::Ulanzi: return brightness(m, 0);
        case Family::ElgatoPedal: break;
    }
    return {};
}

// ---------------------------------------------------------------------------------------------- input
std::vector<Event> parseInput(const Model& m, uint8_t reportId, const uint8_t* d, size_t n, InputState& st) {
    std::vector<Event> out;
    const int keys = m.keyCount();
    if (int(st.keys.size()) != keys) st.keys.assign(size_t(keys), false);
    if (int(st.dials.size()) != m.dials) st.dials.assign(size_t(m.dials), false);
    auto setKey = [&](int k, bool down) {
        if (k < 0 || k >= keys || st.keys[size_t(k)] == down) return;
        st.keys[size_t(k)] = down;
        out.push_back({down ? Event::KeyDown : Event::KeyUp, k});
    };
    auto setDial = [&](int k, bool down) {
        if (k < 0 || k >= m.dials || st.dials[size_t(k)] == down) return;
        st.dials[size_t(k)] = down;
        out.push_back({down ? Event::DialDown : Event::DialUp, k});
    };
    auto releaseAll = [&] {
        for (int k = 0; k < keys; ++k) setKey(k, false);
        for (int k = 0; k < m.dials; ++k) setDial(k, false);
    };
    auto u16 = [&](size_t at) { return at + 1 < n ? int(d[at]) | (int(d[at + 1]) << 8) : 0; };

    switch (m.family) {
        case Family::ElgatoOriginal:
        case Family::ElgatoMini: {
            if (reportId != 0x01) break;
            for (int w = 0; w < m.cols * m.rows && size_t(w) < n; ++w) setKey(logicalKey(m, w), d[w] != 0);
            break;
        }
        case Family::ElgatoPedal: {
            if (reportId != 0x01) break;
            for (int w = 0; w < keys && size_t(3 + w) < n; ++w) setKey(w, d[3 + w] != 0);
            break;
        }
        case Family::ElgatoGen2: {
            if (reportId != 0x01 || n < 4) break;
            if (d[0] == 0x00) {
                for (int w = 0; w < keys && size_t(3 + w) < n; ++w) setKey(w, d[3 + w] != 0);
            } else if (d[0] == 0x03) {
                for (int k = 0; k < m.dials && size_t(4 + k) < n; ++k) {
                    if (d[3] == 0x00) setDial(k, d[4 + k] != 0);
                    else if (d[3] == 0x01 && d[4 + k] != 0) out.push_back({Event::DialTurn, k, int(int8_t(d[4 + k]))});
                }
            } else if (d[0] == 0x02 && n >= 13) {
                Event e{d[3] == 3 ? Event::Swipe : Event::Tap, 0};
                e.x = u16(5);
                e.y = u16(7);
                if (d[3] == 3) {
                    e.x2 = u16(9);
                    e.y2 = u16(11);
                }
                if (d[3] >= 1 && d[3] <= 3) out.push_back(e);
            }
            break;
        }
        case Family::Mirabox: {
            if (n < 11) break;
            if (m.pv > 0 && !(d[0] == 'A' && d[1] == 'C' && d[2] == 'K')) break;
            const int code = d[9];
            const bool both = m.pv > 2;
            const int state = both ? d[10] : 1;
            auto key = [&](int k) {
                if (k < 0) return;
                if (both) setKey(k, state == 1);
                else { setKey(k, true); setKey(k, false); } // older firmware only reports presses
            };
            auto dialPress = [&](int k) {
                if (both) { if (state <= 1) setDial(k, state == 1); }
                else { setDial(k, true); setDial(k, false); }
            };
            if (code == 0) { releaseAll(); break; }
            if (m.mmap == 1) key(code >= 1 && code <= 18 ? kAkp153FromWire[code - 1] : -1);
            else if (m.mmap == 2) {
                if (code >= 1 && code <= 6) key(code - 1);
                else if (code == 0x25) key(6);
                else if (code == 0x30) key(7);
                else if (code == 0x31) key(8);
                else if (code == 0x90 || code == 0x91) out.push_back({Event::DialTurn, 0, code == 0x91 ? 1 : -1});
                else if (code == 0x50 || code == 0x51) out.push_back({Event::DialTurn, 1, code == 0x51 ? 1 : -1});
                else if (code == 0x60 || code == 0x61) out.push_back({Event::DialTurn, 2, code == 0x61 ? 1 : -1});
                else if (code == 0x33) dialPress(0);
                else if (code == 0x35) dialPress(1);
                else if (code == 0x34) dialPress(2);
            } else if (m.mmap == 3) {
                if (code >= 1 && code <= 15) key(code - 1);
                else if (code == 0x1E) key(15);
                else if (code == 0x1F) key(16);
                else if (code == 0x32 || code == 0x33) out.push_back({Event::DialTurn, 0, code == 0x33 ? 1 : -1});
                else if (code == 0x23) dialPress(0);
            }
            break;
        }
        case Family::Ulanzi: {
            if (n < 12 || d[0] != 0x7C || d[1] != 0x7C) break;
            const int cmd = (int(d[2]) << 8) | d[3];
            if (cmd != 0x0101 && cmd != 0x0102) break;
            const uint8_t* b = d + 8;
            const int idx = b[1];
            if ((idx >= 17 && idx <= 19) || b[2] == 2) {
                const int dial = idx - 17;
                if (dial < 0 || dial >= m.dials) break;
                if (b[3] == 0 || b[3] == 1) setDial(dial, b[3] == 1);
                else if (b[3] == 2 || b[3] == 3) out.push_back({Event::DialTurn, dial, b[3] == 3 ? 1 : -1});
            } else if (idx <= 13) setKey(idx, b[3] == 1);
            else if (idx == 15 || idx == 16) setKey(m.screenKeys() + (idx - 15), b[3] == 1);
            break;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------------------------- Ulanzi
Report ulanziPacket(uint16_t cmd, const Bytes& payload, uint32_t length) {
    Report r;
    r.bytes.assign(1025, 0); // report id 0 + 1024
    r.bytes[1] = 0x7C;
    r.bytes[2] = 0x7C;
    r.bytes[3] = uint8_t(cmd >> 8);
    r.bytes[4] = uint8_t(cmd & 0xFF);
    for (int i = 0; i < 4; ++i) r.bytes[size_t(5 + i)] = uint8_t((length >> (8 * i)) & 0xFF);
    std::memcpy(r.bytes.data() + 9, payload.data(), std::min<size_t>(payload.size(), 1016));
    return r;
}

Bytes ulanziZip(const std::vector<Bytes>& pngs, int salt) {
    juce::ZipFile::Builder zb;
    const juce::Time when(2026, 0, 1, 0, 0); // fixed, so identical icons give identical bundles
    auto add = [&](const juce::String& path, const void* data, size_t n) {
        zb.addEntry(new juce::MemoryInputStream(data, n, true), 1, path, when); // PNGs are already compressed: fast is enough
    };
    juce::String pad = "init";
    for (int i = 0; i < salt; ++i) pad << juce::String::charToString(juce::juce_wchar('a' + (i * 7 + salt) % 26));
    add("dummy.txt", pad.toRawUTF8(), pad.getNumBytesAsUTF8());

    auto* manifest = new juce::DynamicObject();
    std::vector<juce::String> written;
    for (int i = 0; i < 14; ++i) {
        auto* vp = new juce::DynamicObject();
        vp->setProperty("Text", "");
        if (size_t(i) < pngs.size() && !pngs[size_t(i)].empty()) {
            const auto& png = pngs[size_t(i)];
            const juce::String name = "icons/" + juce::String::toHexString(juce::int64(fnv1a(png))).paddedLeft('0', 16) + ".png";
            if (std::find(written.begin(), written.end(), name) == written.end()) {
                add(name, png.data(), png.size());
                written.push_back(name);
            }
            vp->setProperty("Icon", name);
        }
        juce::Array<juce::var> params;
        params.add(juce::var(vp));
        auto* entry = new juce::DynamicObject();
        entry->setProperty("State", 0);
        entry->setProperty("ViewParam", params);
        manifest->setProperty(juce::String(i % 5) + "_" + juce::String(i / 5), juce::var(entry));
    }
    const juce::String mj = juce::JSON::toString(juce::var(manifest), true);
    add("manifest.json", mj.toRawUTF8(), mj.getNumBytesAsUTF8());
    add("sentinel.txt", "", 0); // some firmware drops the last entry

    juce::MemoryOutputStream out;
    zb.writeToStream(out, nullptr);
    const auto* d = static_cast<const uint8_t*>(out.getData());
    return Bytes(d, d + out.getDataSize());
}

bool ulanziBundleClean(const Bytes& zip) {
    for (size_t i = 1016; i < zip.size(); i += 1024)
        if (zip[i] == 0x00 || zip[i] == 0x7C) return false;
    return true;
}

Bytes ulanziBundle(const std::vector<Bytes>& pngs) {
    Bytes zip;
    for (int salt = 0; salt < 200; ++salt) {
        zip = ulanziZip(pngs, salt);
        if (ulanziBundleClean(zip)) break;
    }
    return zip;
}

Reports ulanziSend(const Bytes& zip) {
    Reports out;
    const Bytes first(zip.begin(), zip.begin() + std::ptrdiff_t(std::min<size_t>(1016, zip.size())));
    out.push_back(ulanziPacket(0x0001, first, uint32_t(zip.size())));
    for (size_t at = 1016; at < zip.size(); at += 1024) {
        Report r;
        r.bytes.assign(1025, 0);
        std::memcpy(r.bytes.data() + 1, zip.data() + at, std::min<size_t>(1024, zip.size() - at));
        out.push_back(std::move(r));
    }
    return out;
}

} // namespace jm::deck
