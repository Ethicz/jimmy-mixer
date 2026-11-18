#pragma once
// The mixer window: a WebView2 page served from inside the .exe (no web server, no network).
// The page talks to the engine through one native function, jm(request) -> Promise<result>.

#include <JuceHeader.h>

#include "Engine.h"

namespace jm {

class MixerBrowser;

// The page (WebView2: a browser process, a GPU process, a renderer and helpers, a few hundred MB together) only
// exists while the window is open. Closed to the tray, it's shut down after 30 seconds, and opening the window
// starts it again in about a second. Started at login with --hidden, it isn't started at all until it's opened.
class MainWindow : public juce::DocumentWindow, private juce::Timer {
public:
    explicit MainWindow(Engine& e);
    ~MainWindow() override;
    void closeButtonPressed() override; // hides to the tray
    void showAndFocus();

private:
    void makeBrowser();
    void timerCallback() override; // closed long enough: let the page go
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
