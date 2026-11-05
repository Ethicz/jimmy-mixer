#include "MainWindow.h"

#include "BinaryData.h"
#include "BuildInfo.h"
#include "deck/DeckRender.h"

namespace jm {

namespace {

std::optional<juce::WebBrowserComponent::Resource> resource(const juce::String& url) {
    // Only files compiled into the .exe are ever served. Unknown paths get nothing.
    static const std::map<juce::String, std::pair<const char*, const char*>> files{
        {"/", {"index_html", "text/html"}},
        {"/index.html", {"index_html", "text/html"}},
        {"/app.js", {"app_js", "text/javascript"}},
        {"/app.css", {"app_css", "text/css"}},
        {"/fluent.js", {"fluent_js", "text/javascript"}},
        {"/icons.js", {"icons_js", "text/javascript"}},
        {"/dsp.js", {"dsp_js", "text/javascript"}},
        {"/fxui.js", {"fxui_js", "text/javascript"}},
        {"/controls.js", {"controls_js", "text/javascript"}},
        {"/voice.js", {"voice_js", "text/javascript"}}, {"/deck.js", {"deck_js", "text/javascript"}},
        {"/iconpack.js", {"iconpack_js", "text/javascript"}}, {"/studio.js", {"studio_js", "text/javascript"}},
        {"/fonts/barlow400.woff2", {"barlow400_woff2", "font/woff2"}},
        {"/fonts/barlow500.woff2", {"barlow500_woff2", "font/woff2"}},
        {"/fonts/barlow600.woff2", {"barlow600_woff2", "font/woff2"}},
        {"/fonts/barlow700.woff2", {"barlow700_woff2", "font/woff2"}},
        {"/fonts/barlowsc500.woff2", {"barlowsc500_woff2", "font/woff2"}},
        {"/fonts/barlowsc600.woff2", {"barlowsc600_woff2", "font/woff2"}},
        {"/fonts/barlowsc700.woff2", {"barlowsc700_woff2", "font/woff2"}},
    };
    const juce::String path = url.upToFirstOccurrenceOf("?", false, false);
    const auto it = files.find(path);
    if (it == files.end()) return std::nullopt;
    int size = 0;
    const char* data = BinaryData::getNamedResource(it->second.first, size);
    if (!data) return std::nullopt;
    juce::WebBrowserComponent::Resource r;
    r.data.resize(size_t(size));
    std::memcpy(r.data.data(), data, size_t(size));
    r.mimeType = it->second.second;
    return r;
}

juce::Image trayImage() {
    juce::Image img(juce::Image::ARGB, 64, 64, true);
    juce::Graphics g(img);
    g.setColour(juce::Colour(0xff7c5cff));
    g.fillRoundedRectangle(2, 2, 60, 60, 14);
    g.setColour(juce::Colours::white);
    const float heights[] = {22, 38, 30, 44};
    for (int i = 0; i < 4; ++i) g.fillRoundedRectangle(12.0f + i * 11.0f, 52.0f - heights[i], 7.0f, heights[i], 3.0f);
    return img;
}

} // namespace

class MixerBrowser : public juce::WebBrowserComponent {
public:
    using juce::WebBrowserComponent::WebBrowserComponent;
    bool pageAboutToLoad(const juce::String& url) override {
        // Never navigate anywhere except our own embedded page.
        return url.startsWith(getResourceProviderRoot());
    }
    void newWindowAttemptingToLoad(const juce::String&) override {}
};

/** Hands the engine the deck icon pack compiled into the .exe, so it can draw any pack icon on deck keys. */
static void loadIconPack() {
    int size = 0;
    if (const char* d = BinaryData::getNamedResource("iconpack_js", size)) deck::setIconPack(juce::String::fromUTF8(d, size));
}

MainWindow::MainWindow(Engine& e)
    : juce::DocumentWindow(juce::String("Jimmy Mixer  -  ") + JM_BUILD_LABEL, juce::Colour(0xff0f0f13), juce::DocumentWindow::allButtons), engine(e) {
    loadIconPack(); // before the engine starts: deck settings that use pack icons are checked against it
    // Each build gets its own WebView2 profile, so an update never shows the previous build's cached page.
    const juce::String build = juce::String(__DATE__ "-" __TIME__).retainCharacters("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-");
    const juce::File webDir = engine.dataDir().getChildFile("webview-" + build);
    for (auto& old : engine.dataDir().findChildFiles(juce::File::findDirectories, false, "webview*"))
        if (old != webDir) old.deleteRecursively();
    using Options = juce::WebBrowserComponent::Options;
    auto opts = Options()
                    .withBackend(Options::Backend::webview2)
                    .withWinWebView2Options(Options::WinWebView2()
                                                .withUserDataFolder(webDir)
                                                .withStatusBarDisabled()
                                                .withBuiltInErrorPageDisabled()
                                                .withBackgroundColour(juce::Colour(0xff0f0f13)))
                    .withNativeIntegrationEnabled()
                    .withKeepPageLoadedWhenBrowserIsHidden()
                    .withResourceProvider([](const juce::String& url) { return resource(url); })
                    .withNativeFunction("jm", [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion done) {
                        juce::var req = args.isEmpty() ? juce::var() : args[0];
                        if (req.isString() && req.toString().length() < 1024 * 1024) req = juce::JSON::parse(req.toString());
                        done(engine.command(req, Engine::Origin::Ui));
                    });
    browser = std::make_unique<MixerBrowser>(opts);
    setUsingNativeTitleBar(true);
    setContentNonOwned(browser.get(), false);
    setResizable(true, false);
    setResizeLimits(960, 620, 10000, 10000);
    centreWithSize(1360, 860);

    engine.emit = [this](const juce::String& ev, const juce::var& data) {
        if (browser && isVisible()) browser->emitEventIfBrowserIsVisible(ev, data);
    };
    browser->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
}

MainWindow::~MainWindow() {
    engine.emit = nullptr;
    clearContentComponent();
    browser.reset();
}

void MainWindow::closeButtonPressed() {
    engine.setMetersWanted(false);
    setVisible(false);
}

void MainWindow::showAndFocus() {
    setVisible(true);
    setMinimised(false);
    toFront(true);
    if (browser) browser->emitEventIfBrowserIsVisible("state", engine.view());
}

TrayIcon::TrayIcon(std::function<void()> open) : onOpen(std::move(open)) {
    const auto img = trayImage();
    setIconImage(img, img);
    setIconTooltip("Jimmy Mixer");
}

void TrayIcon::mouseDown(const juce::MouseEvent& e) {
    if (!e.mods.isPopupMenu()) {
        if (onOpen) onOpen();
        return;
    }
    juce::PopupMenu m;
    m.addItem(1, "Open Jimmy Mixer");
    m.addSeparator();
    m.addItem(2, "Quit");
    m.showMenuAsync(juce::PopupMenu::Options(), [this](int r) {
        if (r == 1 && onOpen) onOpen();
        if (r == 2) juce::JUCEApplication::getInstance()->systemRequestedQuit();
    });
}

} // namespace jm
