# Jimmy Mixer

A Wave Link style mixer for Windows that works with any audio setup and hosts VST3 effects.

- **Channels** for your mic, other inputs, and apps. Drag app chips between channels.
- **Two mixes**: Monitor (what you hear) and Stream (what OBS / Discord / Zoom hear), each with its own level and mute per channel.
- **VST3 effects** on every channel (RNNoise, TDR Nova, anything VST3), with their own windows. Settings are saved.
- **Presets** save everything: levels, mutes, effects and their settings, and app routing. A preset never changes your mic mute.
- **Stream Deck / Companion** through `jmctl.exe`.
- **No hardware lock-in and no driver of its own.** Apps are captured one by one with Windows' per-app capture (Windows 10 build 20348+ / Windows 11).

## What you need

| Role | What to pick | Example |
|---|---|---|
| Apps play into | A virtual playback device nobody listens to directly | VB-CABLE "CABLE Input" (free), or a virtual device from your interface |
| Monitor | Your headphones or speakers | Headphones |
| Stream (optional) | A second virtual device; pick its recording side as the mic in OBS/Discord | "CABLE-A Input" |

## Install

Download the latest build from the repo's **Actions** tab, unzip it, and double-click `INSTALL.bat`.
It verifies every file against `SHA256SUMS.txt`, installs for your account only (no admin), and adds shortcuts.
Uninstall: `powershell -File "%LOCALAPPDATA%\Programs\JimmyMixer\Install-JimmyMixer.ps1" -Uninstall`

## Stream Deck / Companion

Use Companion's "System: Run shell path" action with `%LOCALAPPDATA%\Programs\JimmyMixer\jmctl.exe` and store the output in a variable to show on the key.

| Key | Command | Shows |
|---|---|---|
| Mic mute (what others hear) | `jmctl mute mic stream` | MUTED / LIVE |
| Hear myself | `jmctl mute mic monitor` | MUTED / LIVE |
| Music up / down | `jmctl level music +2` / `jmctl level music -2` | +0.0 dB |
| Noise removal on/off | `jmctl fx mic RNNoise` | ON / OFF |
| Move Brave to next channel | `jmctl app brave.exe` | CHANNEL |
| Apply a preset | `jmctl preset Therapy` | THERAPY |
| Open the mixer | `jmctl show` | OK |

## Security

- The window's page is compiled into the .exe and served without a web server; it cannot navigate anywhere else. Strict Content-Security-Policy.
- Stream Deck control uses a named pipe that only your Windows account can open (remote connections refused); `jmctl` checks the pipe belongs to your account before sending anything. Only level/mute/preset/app/effect-toggle commands are allowed over the pipe.
- Plugins load only from the standard VST3 folder (admin-only to write) and folders you add. Each new plugin is inspected in a separate process first.
- Every input from the UI, the pipe and the settings files is validated (names, app names, device ids, ranges, sizes).
- Builds come from GitHub Actions with pinned dependencies (JUCE by commit, actions by commit) and SHA-256 checksums.

## Build

UI: `engine/ui` is plain HTML/CSS/JS. `fluent.js` and `icons.js` are generated from Microsoft Fluent UI (MIT) by `cd ui-src && npm ci && npm run build`; the generated files are committed so the app build needs no Node.


Windows: Visual Studio 2022, CMake 3.22+, and the WebView2 SDK NuGet package (see `.github/workflows/build.yml`).
Linux (engine tests with fake devices): `cmake -S . -B build -G Ninja -DJM_TESTS=ON && cmake --build build --target EngineTest && xvfb-run build/EngineTest_artefacts/Debug/EngineTest`

Built with [JUCE](https://juce.com) 8.0.9. JUCE is dual licensed (AGPLv3 or a JUCE licence; the free Starter tier covers small projects). Check the JUCE licence terms before distributing builds.
