#include "DeckRender.h"
#include "DeckIcons.h"

#include <cmath>
#include <mutex>

namespace jm::deck {

namespace {
const juce::Colour kBg(0xFF0E1525), kBg2(0xFF16203A), kTeal(0xFF2DD4BF), kViolet(0xFF8B5CF6), kRed(0xFFEF4444),
    kAmber(0xFFF59E0B), kText(0xFFF1F5F9), kSub(0xFF94A3B8);

juce::Font font(float h, bool bold) {
    return juce::Font(juce::FontOptions().withHeight(h).withStyle(bold ? "Bold" : "Regular"));
}

std::mutex packLock;
using PackPaths = std::map<std::string, std::vector<std::string>>; // icon name -> SVG path data
PackPaths packO, packF; // outline, filled (plain maps so nothing JUCE-owned outlives the app)

/** Tabler icon paths, parsed once (24 x 24 box). `filled` says whether to fill instead of stroke. */
const juce::Path* iconPath(const juce::String& name, bool& filled) {
    static std::mutex lock;
    static std::map<juce::String, std::pair<juce::Path, bool>> cache;
    std::lock_guard<std::mutex> l(lock);
    if (auto it = cache.find(name); it != cache.end()) {
        filled = it->second.second;
        return &it->second.first;
    }
    juce::Path p;
    filled = false;
    if (name.startsWith("t:") || name.startsWith("tf:")) {
        filled = name.startsWith("tf:");
        std::vector<std::string> paths;
        {
            std::lock_guard<std::mutex> pl(packLock);
            const PackPaths& m = filled ? packF : packO;
            auto it = m.find(name.fromFirstOccurrenceOf(":", false, false).toStdString());
            if (it == m.end()) return nullptr;
            paths = it->second;
        }
        for (auto& d : paths) p.addPath(juce::Drawable::parseSVGPath(juce::String::fromUTF8(d.c_str())));
    } else {
        const auto& all = iconPaths();
        auto it = all.find(name.toStdString());
        if (it == all.end()) return nullptr;
        for (const char* d : it->second) p.addPath(juce::Drawable::parseSVGPath(d));
    }
    auto& slot = cache[name] = {p, filled};
    return &slot.first;
}

void drawIcon(juce::Graphics& g, const juce::String& name, juce::Rectangle<float> box, juce::Colour c) {
    bool filled = false;
    const juce::Path* p = iconPath(name, filled);
    if (!p || box.isEmpty()) return;
    const float s = std::min(box.getWidth(), box.getHeight()) / 24.0f;
    const auto t = juce::AffineTransform::scale(s).translated(box.getCentreX() - 12 * s, box.getCentreY() - 12 * s);
    g.setColour(c);
    if (filled) g.fillPath(*p, t);
    else g.strokePath(*p, juce::PathStrokeType(2.0f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
}

juce::Colour accent(const Look& l) { return l.color.isTransparent() ? kTeal : l.color; }

void background(juce::Graphics& g, const Look& l, juce::Rectangle<float> r) {
    g.setColour(kBg);
    g.fillRect(r);
    if (l.empty) return;
    if (l.state == Look::On) {
        g.setGradientFill(juce::ColourGradient(kTeal, r.getX(), r.getY(), kViolet, r.getRight(), r.getBottom(), false));
        g.fillRect(r);
        return;
    }
    if (l.state == Look::Muted) {
        g.setGradientFill(juce::ColourGradient(kRed.darker(0.1f), r.getX(), r.getY(), kRed.darker(0.9f), r.getX(), r.getBottom(), false));
        g.fillRect(r);
        return;
    }
    if (l.state == Look::Alert) {
        g.setGradientFill(juce::ColourGradient(kAmber, r.getX(), r.getY(), kAmber.darker(0.8f), r.getX(), r.getBottom(), false));
        g.fillRect(r);
        return;
    }
    const juce::Colour a = accent(l);
    g.setGradientFill(juce::ColourGradient(a.withAlpha(l.state == Look::Dim ? 0.10f : 0.32f), r.getX(), r.getY(), kBg2.withAlpha(0.0f),
                                           r.getX(), r.getBottom(), false));
    g.fillRect(r);
}

void fittedText(juce::Graphics& g, const juce::String& s, juce::Rectangle<float> box, float h, bool bold, juce::Colour c, int lines = 1) {
    if (s.isEmpty() || box.isEmpty()) return;
    g.setColour(c);
    float fh = h;
    // Shrink long words to fit instead of cutting them.
    for (int i = 0; i < 6; ++i) {
        juce::GlyphArrangement ga;
        ga.addLineOfText(font(fh, bold), s, 0, 0);
        if (lines > 1 || ga.getBoundingBox(0, -1, true).getWidth() <= box.getWidth() || fh < h * 0.7f) break;
        fh *= 0.9f;
    }
    g.setFont(font(fh, bold));
    g.drawFittedText(s, box.toNearestInt(), juce::Justification::centred, lines, 0.85f);
}
} // namespace

juce::String Look::signature() const {
    return title + "|" + value + "|" + icon + "|" + color.toString() + "|" + juce::String(int(state)) + "|"
           + juce::String(level < 0 ? -1 : int(level * 40)) + "|" + imageId + "|" + (hideTitle ? "h" : "") + (empty ? "e" : "") + "|"
           + juce::String(titlePos) + juce::String(titleScale, 2) + titleColour.toString();
}

void setIconPack(const juce::String& js) {
    // The file is "export default {...};": the JSON between the first "{" and the last "}".
    const int a = js.indexOfChar('{'), b = js.lastIndexOfChar('}');
    PackPaths o, f;
    {
        const juce::var v = a >= 0 && b > a ? juce::JSON::parse(js.substring(a, b + 1)) : juce::var();
        auto fill = [](const juce::var& set, PackPaths& out) {
            if (auto* obj = set.getDynamicObject())
                for (auto& [k, paths] : obj->getProperties())
                    if (auto* arr = paths.getArray()) {
                        auto& slot = out[k.toString().toStdString()];
                        for (auto& d : *arr) slot.push_back(d.toString().toStdString());
                    }
        };
        fill(v["o"], o);
        fill(v["f"], f);
    }
    std::lock_guard<std::mutex> l(packLock);
    packO = std::move(o);
    packF = std::move(f);
}

bool iconKnown(const juce::String& name) {
    if (name.startsWith("t:") || name.startsWith("tf:")) {
        std::lock_guard<std::mutex> l(packLock);
        const PackPaths& m = name.startsWith("tf:") ? packF : packO;
        return m.count(name.fromFirstOccurrenceOf(":", false, false).toStdString()) > 0;
    }
    return iconPaths().count(name.toStdString()) > 0;
}

juce::Image drawKey(const Look& l, int w, int h) {
    juce::Image img(juce::Image::ARGB, w, h, true);
    juce::Graphics g(img);
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    const auto r = img.getBounds().toFloat();
    const float s = std::min(r.getWidth(), r.getHeight());
    background(g, l, r);
    if (l.empty) return img;

    const bool hasTitle = l.title.isNotEmpty() && !l.hideTitle;
    const juce::Colour ink = l.state == Look::Dim ? kText.withAlpha(0.45f) : kText;
    const juce::Colour titleInk = l.titleColour.isTransparent() ? ink : l.titleColour;
    // Title at the top or middle moves the icon out of its way.
    const bool titleTop = hasTitle && l.titlePos == 0, titleMid = hasTitle && l.titlePos == 1;
    if (l.image.isValid()) {
        g.drawImage(l.image, r, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
        if (hasTitle) {
            g.setGradientFill(juce::ColourGradient(juce::Colours::transparentBlack, 0, r.getBottom() - s * 0.42f, juce::Colours::black.withAlpha(0.8f), 0,
                                                   r.getBottom(), false));
            g.fillRect(r.withTop(r.getBottom() - s * 0.42f));
        }
    } else if (l.value.isNotEmpty()) {
        drawIcon(g, l.icon, {r.getCentreX() - s * 0.16f, r.getY() + s * 0.10f, s * 0.32f, s * 0.32f}, ink);
        fittedText(g, l.value, {r.getX() + s * 0.06f, r.getY() + s * 0.44f, r.getWidth() - s * 0.12f, s * 0.22f}, s * 0.19f, true,
                   l.state == Look::Normal ? accent(l).brighter(0.4f) : ink);
    } else if (!titleMid) {
        const float is = hasTitle ? s * 0.44f : s * 0.56f;
        const float cy = !hasTitle ? r.getCentreY() : titleTop ? r.getY() + s * 0.60f : r.getY() + s * 0.40f;
        drawIcon(g, l.icon, {r.getCentreX() - is / 2, cy - is / 2, is, is}, ink);
    } else {
        drawIcon(g, l.icon, {r.getCentreX() - s * 0.3f, r.getCentreY() - s * 0.3f, s * 0.6f, s * 0.6f}, ink.withAlpha(0.25f));
    }
    if (hasTitle) {
        const float th = s * 0.24f * l.titleScale, fh = s * 0.165f * l.titleScale;
        const float y = l.titlePos == 0 ? r.getY() + s * 0.07f : l.titlePos == 1 ? r.getCentreY() - th : r.getBottom() - s * 0.07f - th;
        fittedText(g, l.title, {r.getX() + s * 0.05f, y, r.getWidth() - s * 0.10f, l.titlePos == 1 ? th * 2 : th}, fh, true, titleInk, l.titlePos == 1 ? 2 : 1);
    }
    if (l.level >= 0) {
        const float bh = std::max(2.0f, s * 0.05f);
        g.setColour(juce::Colours::white.withAlpha(0.12f));
        g.fillRect(r.getX(), r.getBottom() - bh, r.getWidth(), bh);
        g.setColour(l.state == Look::Muted ? kRed : accent(l));
        g.fillRect(r.getX(), r.getBottom() - bh, r.getWidth() * juce::jlimit(0.0f, 1.0f, l.level), bh);
    }
    return img;
}

juce::Image drawSegment(const Look& l, int w, int h) {
    juce::Image img(juce::Image::ARGB, w, h, true);
    juce::Graphics g(img);
    const auto r = img.getBounds().toFloat();
    background(g, l, r);
    if (l.empty) return img;
    const juce::Colour ink = l.state == Look::Dim ? kText.withAlpha(0.45f) : kText;
    const float pad = h * 0.12f, is = h * 0.42f;
    drawIcon(g, l.icon, {r.getX() + pad, r.getY() + pad, is, is}, ink);
    fittedText(g, l.title, {r.getX() + pad * 2 + is, r.getY() + pad, r.getWidth() - pad * 3 - is, is}, h * 0.24f, true, ink);
    fittedText(g, l.value, {r.getX() + pad, r.getY() + h * 0.50f, r.getWidth() - pad * 2, h * 0.28f}, h * 0.26f, true,
               l.state == Look::Normal ? accent(l).brighter(0.4f) : ink);
    if (l.level >= 0) {
        const juce::Rectangle<float> bar(r.getX() + pad, r.getBottom() - h * 0.13f, r.getWidth() - pad * 2, h * 0.07f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.fillRoundedRectangle(bar, bar.getHeight() / 2);
        g.setGradientFill(juce::ColourGradient(kTeal, bar.getX(), 0, kViolet, bar.getRight(), 0, false));
        if (l.state == Look::Muted) g.setColour(kRed);
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * juce::jlimit(0.0f, 1.0f, l.level)), bar.getHeight() / 2);
    }
    // Thin divider on the right so the four segments read as four.
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.fillRect(r.getRight() - 1, r.getY() + h * 0.15f, 1.0f, h * 0.7f);
    return img;
}

juce::Image drawInfo(const juce::String& top, const juce::String& bottom, int w, int h) {
    juce::Image img(juce::Image::ARGB, w, h, true);
    juce::Graphics g(img);
    const auto r = img.getBounds().toFloat();
    g.setGradientFill(juce::ColourGradient(kBg2, 0, 0, kBg, 0, r.getBottom(), false));
    g.fillRect(r);
    fittedText(g, top, r.withHeight(h * 0.55f).reduced(4, 2), h * 0.36f, true, kText);
    fittedText(g, bottom, r.withTrimmedTop(h * 0.55f).reduced(4, 0), h * 0.28f, false, kSub);
    return img;
}

juce::Image drawNumber(int n, int w, int h) {
    juce::Image img(juce::Image::ARGB, w, h, true);
    juce::Graphics g(img);
    const auto r = img.getBounds().toFloat();
    g.setGradientFill(juce::ColourGradient(kTeal, 0, 0, kViolet, r.getRight(), r.getBottom(), false));
    g.fillRect(r);
    fittedText(g, juce::String(n), r, std::min(r.getWidth(), r.getHeight()) * 0.5f, true, juce::Colours::white);
    return img;
}

juce::String dataUri(const juce::Image& img) {
    juce::MemoryOutputStream out;
    juce::PNGImageFormat().writeImageToStream(img, out);
    return "data:image/png;base64," + juce::Base64::toBase64(out.getData(), out.getDataSize());
}

} // namespace jm::deck
