# Lights and OBS

Jimmy Mixer controls Elgato Key Lights and OBS itself. No Elgato software is needed.

## Key Lights

Works with Key Light, Key Light Air, Key Light Mini and Ring Light: anything that Elgato's Control Center talks to over Wi-Fi.

1. Open **Settings > Lights**.
2. Switch on **Control my Key Lights**. Jimmy Mixer looks for lights on your network.
3. Tick each light you want it to control. Unticked lights are never sent anything.
4. Click **Open lights**, or the **Lights** button at the top of the mixer, for on/off, brightness and warmth.

If a light isn't found, type its address under **Add by address** (your router's device list shows it). **Flash it** blinks a light so you can tell which one is which.

The lights need to be on your Wi-Fi already. Jimmy Mixer doesn't do the first-time Wi-Fi setup of a brand-new or reset light.

Deck keys and Stream Deck + dials can control the lights too (**Studio > Light** in the Deck page).

### How it works

Each light serves a small control page on your home network (port 9123). Jimmy Mixer finds lights with Windows' own network discovery (`_elg._tcp`), then reads and sets their power, brightness and warmth there. A light changed somewhere else (its button, your phone) shows up within a few seconds.

### Safety

- Off until you switch it on. Only ticked lights are ever changed.
- Only addresses on your home network are used (10.x, 172.16-31.x, 192.168.x, 169.254.x), even if something on the network announces another address.
- Only the lights' own fixed control paths are used. Replies are size-limited and every request times out after 1.5 seconds.
- Deck keys can change a light but can't change light settings. Nothing outside the app window can.

## OBS

Needs OBS 28 or later (its WebSocket server is built in).

1. In OBS: **Tools > WebSocket Server Settings**. Tick **Enable WebSocket server**. Click **Show Connect Info** and copy the password.
2. In Jimmy Mixer: **Settings > OBS**. Switch on **Control OBS** and paste the password.
3. Status says **Connected**. Deck keys can now switch scenes, record, pause, stream, run the virtual camera and replay buffer, save a replay, mute an OBS source, and show or hide a source in a scene.

### Mixes straight into OBS (no virtual cable)

1. **Settings > OBS > Send my mixes to OBS**: on.
2. **Add to OBS** (close OBS first). If Windows asks for permission, click Yes.
3. Start OBS. In a scene: **+ > Jimmy Mixer mix**, then pick a mix (Stream, Me, or any you've added).

Add one source per mix you want. Each is its own track in OBS, so you can record a separate VOD or music track.

**Remove** in the same place takes it out of OBS again.

### Safety

- Off until you switch it on. Only ever connects to OBS on this PC (127.0.0.1).
- The password is encrypted for your Windows account (DPAPI) before it's saved, never shown again, and only used for OBS's challenge-response login, so it never travels as typed.
- Deck keys can only ask for the OBS actions listed above. OBS settings can only be changed from the app window.
- The mixes are shared through memory that only your Windows account can open; OBS opens it read-only and only reads audio from it.
- The OBS part (`OBS\jimmy-mixer.dll`) is built by the same pinned, checksummed build as the app, against OBS 30.0.0's headers (pinned by commit). It's checked against the build's checksums when installed and again before it's copied into OBS's plugin folder (`C:\ProgramData\obs-studio\plugins\jimmy-mixer`).

## Where the details came from

- Key Light control: the lights' local HTTP interface as documented by community projects (the Dart `elgato_keylight_api` package, `pcgeek86/elgato` PowerShell module). No code was copied.
- OBS: the obs-websocket 5 protocol (built into OBS) and RFC 6455 (WebSocket). The OBS source uses OBS's public plugin API.
