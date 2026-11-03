#pragma once
// The mixer window: a WebView2 page served from inside the .exe (no web server, no network).
// The page talks to the engine through one native function, jm(request) -> Promise<result>.

#include <JuceHeader.h>

#include "Engine.h"

namespace jm {

class MixerBrowser;

class MainWindow : public juce::DocumentWindow {
public:
    explicit MainWindow(Engine& e);
    ~MainWindow() override;
    void closeButtonPressed() override; // hides to the tray
    void showAndFocus();

private:
    Engine& engine;
    std::unique_ptr<MixerBrowser> browser;
};

/** Tray icon: left click opens the mixer, right click shows Open / Quit. */
class TrayIcon : public juce::SystemTrayIconComponent {
public:
    explicit TrayIcon(std::function<void()> open);
    void mouseDown(const juce::MouseEvent& e) override;

private:
    std::function<void()> onOpen;
};

} // namespace jm
