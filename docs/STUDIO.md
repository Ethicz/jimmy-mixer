# Lights, cameras and OBS

Jimmy Mixer controls Elgato Key Lights, any webcam's settings, and OBS itself. No Elgato, OBSBOT or Logitech software is needed.

## Key Lights

Works with Key Light, Key Light Air, Key Light Mini and Ring Light: anything that Elgato's Control Center talks to over Wi-Fi.

1. Open **Settings > Lights**.
2. Switch on **Control my Key Lights**. Jimmy Mixer looks for lights on your network.
3. Tick each light you want it to control. Unticked lights are never sent anything.
4. Use them on the **Studio** page (or the **Lights** button, the bulb at the top right): on/off, brightness and warmth.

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

## Cameras

Works with any webcam: OBSBOT, Elgato Facecam, Logitech, Razer, Insta360, a laptop camera. It uses the standard USB camera settings every webcam has, through Windows itself.

1. Open **Settings > Cameras**.
2. Switch on **Control my cameras**, then tick each camera you want to control. Unticked cameras are never changed.
3. Click **Open Studio**. Everything you use day to day is on the **Studio** page:
   - **The picture.** Click the eye to show the preview (it stays on next time). **Drag** the picture to aim a gimbal camera like the OBSBOT Tiny, **scroll** to zoom, **double-click** to centre. The zoom slider sits on the right edge. The arrow keys, + and - and Home do the same when the picture is selected.
   - **Positions** sit on top of the picture: one click to go there. **+ Position** saves where it points now.
   - **Looks**: one click applies one. **Save look** saves the current settings. The star puts that look back by itself whenever the camera is plugged in or Jimmy Mixer starts, because webcams often forget their settings.
   - **Settings, grouped by what they change:** Light (exposure, brightness, backlight, gain), Color (white balance, saturation, hue), Focus, Detail (contrast, sharpness, gamma). Only the ones your camera has are shown. Each shows the camera's real value (in K, seconds or %), follows the camera while it's on screen (auto exposure and the camera's own buttons change them too), and has **Auto** where the camera can do it. Double-click a slider, or click the arrow next to its value, to put it back. **Reset all** puts everything back to how the camera came.
4. Settings > Cameras keeps the setup: which cameras, removing looks and positions, and OBSBOT Center.

### OBSBOT extras (AI tracking, auto framing, sleep)

These aren't standard camera settings, so they go through OBSBOT Center's own remote control. OBSBOT Center has to be open; everything above works without it.

1. In OBSBOT Center: open its settings, find **OSC**, switch it on, and leave the port at 16284.
2. In Jimmy Mixer: **Settings > Cameras**, pick your OBSBOT camera, and switch on **Use OBSBOT Center** (in **OBSBOT extras**). Status says **Connected**.
3. On the Studio page, next to the picture. **Tiny series:** AI tracking mode (no tracking, tracking, upper body, close-up, headless, lower body, desk, whiteboard) and tracking style (headroom, standard, motion). **Meet series:** auto framing (off, just me, group). **Both:** sleep and wake.

Deck keys can switch tracking on and off (it comes back in the last mode you picked), pick a mode or style, set auto framing, or put the camera to sleep.

With two OBSBOT cameras, Jimmy Mixer picks the right one in OBSBOT Center (by name) before each command.

Not covered: gesture control, Elgato Facecam's on-camera memory, Logitech RightLight. They need each maker's own protocol.

### Safety

- Off until you switch it on. Only ticked cameras are ever changed.
- Only the standard camera settings are used (Windows' DirectShow camera and picture controls). Nothing is sent to a camera that it doesn't list itself, and every value is kept inside the camera's own range.
- Settings, looks and positions change from the app window only. Deck keys can only apply what's saved, move or zoom, and switch auto modes.
- The preview only runs while it's on screen, in this window, and stops as soon as you leave the page.
- OBSBOT extras are off until you switch them on, only ever talk to OBSBOT Center on this PC (127.0.0.1), only send the fixed commands listed above, and only accept replies from this PC.

## OBS

Needs OBS 28 or later (its WebSocket server is built in).

1. In OBS: **Tools > WebSocket Server Settings**. Tick **Enable WebSocket server**. Click **Show Connect Info** and copy the password.
2. In Jimmy Mixer: **Settings > OBS**. Switch on **Control OBS** and paste the password.
3. Status says **Connected**. The top right of every page now has three icons: the dot to record, the broadcast mark to go live, and the camera for OBS's virtual camera. Stopping a recording or a stream asks first. The **Studio** page adds the sources in the current scene and OBS's audio inputs. Deck keys can now switch scenes, record, pause, stream, run the virtual camera and replay buffer, save a replay, mute an OBS source, and show or hide a source in a scene.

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

- OBSBOT extras: OBSBOT Center's OSC commands as used by the community libraries ObsbotSharp (MIT) and the OBSBOT Streamer.bot extension. No code was copied.
- Key Light control: the lights' local HTTP interface as documented by community projects (the Dart `elgato_keylight_api` package, `pcgeek86/elgato` PowerShell module). No code was copied.
- OBS: the obs-websocket 5 protocol (built into OBS) and RFC 6455 (WebSocket). The OBS source uses OBS's public plugin API.
