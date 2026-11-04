// Jimmy Mixer: a Wave Link style mixer for any Windows audio setup, with VST3 effects.
//   JimmyMixer.exe                 open the mixer (or bring the running one to the front)
//   JimmyMixer.exe --hidden        start in the tray (used at login)
//   JimmyMixer.exe --scan-plugin X internal: inspect one plugin bundle and print what's inside
//   JimmyMixer.exe --fx-host T P   internal: effects sandbox for one channel (T = channel token, P = mixer pid)

#include <JuceHeader.h>

#include <chrono>
#include <future>

#include "Engine.h"
#include "MainWindow.h"
#include "Sandbox.h"
#include "win/PipeServer.h"

namespace jm {

static bool isScanner() { return juce::JUCEApplicationBase::getCommandLineParameterArray().contains("--scan-plugin"); }
static bool isFxHost() { return juce::JUCEApplicationBase::getCommandLineParameterArray().contains("--fx-host"); }

class App : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "Jimmy Mixer"; }
    const juce::String getApplicationVersion() override { return ProjectInfo::versionString; }
    bool moreThanOneInstanceAllowed() override { return isScanner() || isFxHost(); }

    void initialise(const juce::String&) override {
        const auto args = getCommandLineParameterArray();
        win::preciseTimers(); // the mixer and every effects host wait on timers measured in single milliseconds
        if (isScanner()) {
            const int i = args.indexOf("--scan-plugin");
            setApplicationReturnValue(PluginHost::runScanner(args[i + 1]));
            quit();
            return;
        }
        if (isFxHost()) {
            const int i = args.indexOf("--fx-host");
            const uint32_t parent = uint32_t(args[i + 2].getLargeIntValue());
            if (const int rc = sandbox::runHost(args[i + 1], parent, [] { quit(); })) {
                setApplicationReturnValue(rc);
                quit();
            }
            return; // keeps running (no window) until the mixer goes away
        }
        engine = std::make_unique<Engine>();
        window = std::make_unique<MainWindow>(*engine);
        engine->showWindow = [this] { showWindow(); };
        tray = std::make_unique<TrayIcon>([this] { showWindow(); });

        // Stream Deck / Companion requests arrive on the pipe thread and are run on the message thread.
        auto alive = aliveFlag;
        Engine* eng = engine.get();
        pipe = std::make_unique<win::PipeServer>([alive, eng](const std::string& line) -> std::string {
            const juce::var req = juce::JSON::parse(juce::String::fromUTF8(line.data(), int(line.size())));
            if (!req.isObject()) return "ERR bad request";
            auto prom = std::make_shared<std::promise<std::string>>();
            auto fut = prom->get_future();
            juce::MessageManager::callAsync([alive, eng, req, prom] {
                if (!*alive) return prom->set_value("ERR shutting down");
                const juce::var res = eng->command(req, Engine::Origin::Pipe);
                // {"json": true} asks for the whole reply as one line of JSON (the Stream Deck plugin); otherwise
                // "OK <label>" / "ERR <reason>" for simple tools.
                const juce::String text = bool(req["json"]) ? "JSON " + juce::JSON::toString(res, true)
                                        : bool(res["ok"]) ? "OK " + res["label"].toString() : "ERR " + res["error"].toString();
                prom->set_value(text.replaceCharacters("\r\n", "  ").toStdString());
            });
            if (fut.wait_for(std::chrono::seconds(5)) != std::future_status::ready) return "ERR busy";
            return fut.get();
        });

        engine->start();
        if (!args.contains("--hidden")) showWindow();
    }

    void shutdown() override {
        if (!engine) return;
        *aliveFlag = false;
        pipe.reset();
        tray.reset();
        window.reset();
        engine->shutdown();
        engine.reset();
    }

    void anotherInstanceStarted(const juce::String&) override {
        if (engine) showWindow();
    }
    void systemRequestedQuit() override { quit(); }

private:
    void showWindow() {
        if (window) window->showAndFocus();
    }

    std::shared_ptr<bool> aliveFlag = std::make_shared<bool>(true);
    std::unique_ptr<Engine> engine;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<TrayIcon> tray;
    std::unique_ptr<win::PipeServer> pipe;
};

} // namespace jm

START_JUCE_APPLICATION(jm::App)
