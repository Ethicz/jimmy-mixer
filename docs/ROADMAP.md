# Jimmy Mixer roadmap

Goal: the mixer people switch to because it never crashes, with a simple surface and depth underneath.
Status key: Done, Next, Planned, Changed (why).

## 1. Stability (the reason people leave Wave Link, Voicemeeter, Sonar)

| Item | Status | Notes |
|---|---|---|
| Plugin sandboxing | Done | One host process per channel's effects (like Chrome tabs). Audio goes through shared memory, so there's no added latency. If a plugin crashes or hangs (no answer for 2 s), only that channel's effects stop: its dry audio keeps flowing, the plugin that was running is named, and "Reload" restarts the chain with that plugin switched off. Switching it back on tries it again. Hosts for different channels run in parallel, which also spreads CPU across cores. Tested with a plugin that crashes and one that hangs. |
| Smart driver recovery | Changed | Jimmy Mixer installs no driver at all (per-app capture uses a built-in Windows API), so there's no driver of ours to hang. Device streams already reopen by themselves when a device disappears or comes back. Third-party virtual cables (VB-CABLE etc.) can't be restarted without admin rights; planned: a "Repair audio" button that asks for admin once and restarts the Windows audio service. |

## 2. Simple surface, deep undercurrent

| Item | Status | Notes |
|---|---|---|
| Drag-and-drop routing | Done | Drag an app onto a channel, in the mixer or the Apps panel. |
| Channel "deep dive" drawer | Done | Click a channel name: device, input meter, trim, Stereo / Mono / Left only / Right only, phase invert, which mixes it feeds, effects summary, its apps, and details (capture status, format, effects host health, late blocks). |
| App auto-tracking | Done | An app that plays sound for the first time gets a card: "VALORANT. New app. Send it to Game?" with Send, Other channel, or Keep on System. Each app is only asked about once. Smart guesses: chat apps to Chat, music players to Music, browsers to Browser, anything installed by Steam, Epic, Riot, Xbox, GOG, EA or Ubisoft to Game. Can be turned off in Settings. |

## 3. Plugins

| Item | Status | Notes |
|---|---|---|
| VST3 | Done | |
| CLAP | Planned | JUCE doesn't host CLAP, so this needs a small CLAP host using the official MIT-licensed SDK. After sandboxing, so CLAP plugins are isolated from day one. |
| Built-in effects with visual editors | Done | EQ (8 bands, draggable curve over a live analyzer), Gate, Compressor, Limiter, each with presets and live meters, inline in the effects panel. Designs, tests and sources: docs/EFFECTS.md. |
| FX on mixes and outputs | Planned | e.g. a limiter on the Stream mix, an EQ profile on your headphones. |
| Delay compensation | Planned | Plugins report their latency; other channels get matching micro-delays so every mix stays in sync. |

## 4. Competitive moat

| Item | Status | Notes |
|---|---|---|
| Hardware agnostic | Done | Any mic, interface, headset, capture card, virtual cable. |
| Unlimited channels and submixes | Planned | Today: 16 channels, 2 mixes (Monitor, Stream). Moving to any number of mixes, each with its own output device(s), levels, mutes and FX. Covers per-app submixes, e.g. game + music to stream, game only to Discord. |
| Profile backup / restore | Done | Settings, Backup: Export saves the whole studio (channels, apps, levels, effects with their settings, presets) as one .jimmymix file; Import loads one, keeping your own devices if the file came from another PC. The setup being replaced is backed up first (last 10 kept). For "cloud", save the file in OneDrive or Google Drive. No account or server. |

## 5. UI direction

References: per-app rows with inline meters and an expandable 10-band EQ; Bitwig-style FX columns with mini visualizations of each effect; a hardware-style control panel with knobs; a console-style parametric EQ with draggable band nodes over an RTA.
Done (2.0, "Faceplate"): RØDE Central / UNIFY layout with Universal Audio warmth and Slate-style modules. One signal color (red by default, picked in Settings, General) means on, live and recording everywhere; text on it switches between black and white by itself, and a hard-to-see pick gets a warning. Channels are strips with a color cap and the full name, one fader per mix and a mute pad under each. Each mix has an output card with a VU meter and its master fader. The selected channel's settings and effects sit under the mixer (the dock): Simple shows each effect's main knobs as tiles, Advanced shows the chain and the full editor. Cream faceplates only on hardware-modelled effects (Saturation, Exciter) and the VU meters. Archivo is the one typeface, bundled. Native controls only (no Fluent UI). Removing an effect can be undone. Short windows scroll as one column instead of squashing. Every page is checked at six window sizes with axe-core (WCAG 2.2 AA) in CI.

## Stream Deck plugin (streamdeck/)
Runs inside Elgato's Stream Deck app (not Wave Link). Talks to the mixer over the private per-user pipe,
one request per connection, with `{"json": true}` replies. Actions: Volume (key or Stream Deck + dial,
any channel or a mix output, in any mix), Mute (one mix or everywhere), Output switch, Preset, Effects
on/off. Keys and dials refresh from the read-only `deck.state` command 4 times a second. Built and
zipped as JimmyMixer.streamDeckPlugin in CI; Settings > Stream Deck > Add to Stream Deck opens it.
