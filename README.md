# Jimmy Mixer

A Wave Link style mixer for Windows that works with any audio setup, hosts VST3 effects, runs your stream decks
itself, and controls Key Lights, webcams and OBS. No Elgato, OBSBOT or Logitech software needed.

- **One hub**, laid out like a Windows 11 app: Home (everything at a glance), Mixer, Effects, Deck and Studio down the left. The Mixer shows every mix side by side, as rows (horizontal faders) or strips (vertical faders), one click to switch; each bar is the whole control (level, live meter and mute). Adding a mix adds a column, nothing else. Click a channel for its details and its effects chain, with knobs, under the faders.
- **Channels** for your mic, other inputs and apps (up to 16). Apps are captured one by one; drag them between channels.
- **Mixes**: Me (what you hear) and Stream (what OBS, Discord or Zoom hear), plus up to three more, each with its own level and mute per channel and up to 3 output devices.
- **Effects**: 32 built-in effects (noise removal, EQ, compressor, de-esser, limiter, a 25-effect vocal library and a 21-voice voice changer) and any VST3 plugin. Each channel's effects run in their own process, so a crashing plugin never takes the mixer down. See [docs/EFFECTS.md](docs/EFFECTS.md).
- **Voice assistant**: record 30 seconds, pick a vibe, and it sets your level and builds the effects chain. Nothing leaves your PC.
- **Presets** and **backups** of the whole setup.
- **Decks**: Elgato Stream Decks (every USB model), Ulanzi D200 and Ajazz / Mirabox decks, run by Jimmy Mixer itself. Macros, soundboard, long press, two-state keys, 6,000+ icons, pages that follow an app, and Stream Deck profile import. See [docs/DECKS.md](docs/DECKS.md).
- **Key Lights**, **cameras** and **OBS**: lights on/off, brightness and warmth; any webcam's picture, pan, tilt and zoom, with saved looks put back automatically when it's plugged in; OBS scenes, recording, streaming and sources; and mixes sent straight into OBS with no virtual cable. See [docs/STUDIO.md](docs/STUDIO.md).
- **Hardware control**: RØDECaster Duo / Pro II faders and mutes, MIDI, game controllers and button boxes, OSC and serial boards. See [docs/CONTROLLERS.md](docs/CONTROLLERS.md).
- **No driver of its own.** Apps are captured with Windows' per-app capture (Windows 10 build 20348+ / Windows 11).

## What you need

| Role | What to pick | Example |
|---|---|---|
| Apps play into | A playback device nobody listens to directly | An unused output, or VB-CABLE "CABLE Input" (free) |
| Me | Your headphones or speakers | Headphones |
| Stream (optional) | A virtual device; pick its recording side as the mic in Discord or Zoom | VB-CABLE "CABLE Input". OBS can take mixes directly instead |

## Install

Download the latest build from the repo's **Actions** tab, unzip it, and double-click `INSTALL.bat`.
It checks every file against `SHA256SUMS.txt`, installs for your account only (no admin), and adds shortcuts.
Uninstall: `powershell -File "%LOCALAPPDATA%\Programs\JimmyMixer\Install-JimmyMixer.ps1" -Uninstall`

## Security

- The window's page is compiled into the .exe and served without a web server; it can't navigate anywhere else. Strict Content-Security-Policy.
- Every outside way in gets a short, fixed list of commands. The local pipe, MIDI, OSC, serial and game controllers can change levels, mutes, presets, effects on/off, the output switch and Voice FX voices. Deck keys can also change Key Lights and run the listed OBS actions. Settings only change from the app window.
- Off until you switch them on: deck control (only ticked decks are opened), Key Light control (only ticked lights, home network addresses only), camera control (only ticked cameras, standard settings only), OBS control (this PC only), OSC (this PC only unless you allow your home network) and sharing mixes with OBS (memory only your Windows account can open). Serial ports open only when picked. The RØDECaster is read, never written.
- Apps: any program can be put on a channel (Add an app). "Send through" on an app playing on another device changes only that app's output device in Windows, the same setting as Windows' Volume mixer, and only when you click it.
- The OBS password is encrypted for your Windows account (DPAPI) and only used for OBS's challenge-response login.
- Plugins load only from the standard VST3 folder (admin-only to write) and folders you add, and each new one is checked in a separate process first.
- Every input from the window, the pipe, the network and the settings files is validated (names, ids, addresses, ranges, sizes).
- Builds come from GitHub Actions with pinned dependencies (JUCE, RNNoise and OBS's headers by commit, actions by commit, SDL by release hash, npm packages by lockfile) and SHA-256 checksums for every file.

## Memory

Jimmy Mixer aims for about 500 MB in Task Manager. Settings, About shows what it is using right now, part by part.

- The window (WebView2) only exists while it's open. Closed to the tray, it shuts down after 30 seconds and comes back when you open it.
- Each channel with effects gets its own small helper process. Built-in effects take a few MB. Plugins (VST3) use what their makers built them to use, and can push the total over on their own: About names them.
- MIDI inputs and game controllers are only opened while a mapping uses them or the Hardware controls page is listening.
- Decks, lights, cameras, OBS, OSC and serial do nothing until switched on.

## Build

UI: `engine/ui` is plain HTML/CSS/JS with no framework. `kit.js` holds the controls every page uses (buttons, switches, dropdowns, message bars), all native elements. `icons.js`, `iconpack.js` and the Archivo font files (`archivo.woff2`, `archivo2.woff2`) are generated from Tabler Icons (MIT) and Archivo (SIL OFL 1.1) by `cd ui-src && npm ci && npm run build`; the generated files are committed so the app build needs no Node. `tests/ui/layout.mjs` checks every page at common window sizes, runs axe-core (WCAG 2.2 AA) and clicks through the main jobs.

Windows: Visual Studio 2022, CMake 3.22+, and the WebView2 SDK NuGet package (see `.github/workflows/build.yml`). The OBS source builds when `-DJM_OBS_HEADERS=<obs-studio>/libobs` is given.
Linux (engine tests with fake devices): `cmake -S . -B build -G Ninja -DJM_TESTS=ON && cmake --build build --target EngineTest && xvfb-run build/EngineTest_artefacts/Debug/EngineTest`
UI layout tests: `cd tests/ui && npm ci && node layout.mjs`

Built with [JUCE](https://juce.com) 8.0.9. JUCE is dual licensed (AGPLv3 or a JUCE licence; the free Starter tier covers small projects). Check the JUCE licence terms before distributing builds. The OBS source (`obs-plugin/`) is GPL-2.0-or-later, like OBS.
