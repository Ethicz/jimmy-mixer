# Decks

Jimmy Mixer runs stream controllers itself. No Elgato software is needed.

## Turning it on

1. Open the **Deck** page (the grid button on the left).
2. Click **Decks off** at the top right.
3. Switch on **Run my decks with Jimmy Mixer**.
4. Tick each deck you want Jimmy Mixer to run. Unticked decks are never opened.

Quit Elgato's Stream Deck app first, or the two will fight over the deck. The Decks window warns you if it's open.

## Supported hardware

| Family | Models |
| --- | --- |
| Elgato | Stream Deck (original, 2017), MK.2, XL, Mini, +, + XL, Neo, Studio, Pedal, 6/15/32 Modules, Corsair Galleon K100 SD |
| Ulanzi | D200, D200X, D200H |
| Ajazz / Mirabox | AKP153 (all revisions), AKP03 (all revisions), Mirabox N1, N3 and HSV293S, plus re-badges sold by Mars Gaming, Mad Dog, Risemode, Soomfon, TMICE, Womier, Monstargear, TreasLin, Redragon and Streonor |

The Stream Deck + touch strip shows each dial's name and level. Tapping a segment presses that dial, and swiping changes the page. The Neo's screen shows the page name and the time.

The Ulanzi D200 only accepts whole sets of pictures, so its keys update about every 1.5 seconds instead of instantly.

## What keys can do

- **Mixer:** mute, volume up/down, set a volume, effects on/off, Voice FX (on/off or while held), apply a preset, headphones/speakers switch, change the Windows output device
- **Studio:** cameras (apply a look, go to a position, home, zoom, pan, tilt, autofocus and auto exposure on/off; dials for any camera setting), Key Lights (on/off, brighter, dimmer, warmer, cooler, or a set look, for one light or all of them) and OBS (switch scene, record, pause, stream, virtual camera, replay buffer, save replay, mute a source, show or hide a source). Keys light up to show what OBS and the lights are doing.
- **Sound:** play a sound on you, the stream or both (play, play/stop, while held, or loop), stop all sounds. Sounds are copied into Jimmy Mixer, so moving the original doesn't break the key.
- **Computer:** hotkeys (tap or while held, so push-to-talk works), macros, type text, open a website, app link (`spotify:`, `ms-settings:` and other known apps), program or file, close an app, media keys, web requests (GET, POST, PUT), lock the PC or turn the screens off
- **Show:** clock, CPU or RAM use, a counter, a stopwatch, a countdown timer
- **Pages:** next/previous/go to a page, folders (the top-left key of a folder always goes back), switch to another layout
- **More:** multi-actions (up to 30 steps with waits), two-state keys (each press does the next action, with its own second look), random keys, deck brightness, put the deck to sleep

Any key can also have a **long press**: hold it for half a second to do something else. Counters and stopwatches use the long press to reset.

Dials turn volume, deck brightness, pages, or a light's brightness or warmth, and their press can be any key action. By default a volume dial's press mutes that channel.

Switch the Deck page to **Use** to click keys on screen like a dashboard.

### Macros

Macros use the same codes as BarRaider's Super Macro, so macros copied from it work as they are:

| Code | Does |
| --- | --- |
| `{{ctrl}{c}}` | presses keys together |
| `{{enter}}` | presses one key |
| `{{pause:500}}` | waits half a second |
| `{{keydown:shift}}`, `{{keyup:shift}}` | holds or lets go of a key |
| `{{keypress:a:3:100}}` | presses a key 3 times, 100 ms apart |
| `{{mleftclick}}`, `{{mscrollup:2}}` | mouse clicks and scrolling |
| `{{//}}` | the rest of the line is a note |

Anything else is typed as text. A new line presses Enter unless you switch that off. **Record keys** in the editor turns the next keys you press into a code.

### Looks

Every key has a title, icon, colour and picture. Titles can sit at the top, middle or bottom, in three sizes and any of several colours.

The icon picker has Jimmy Mixer's own icons plus the full [Tabler](https://tabler.io/icons) set (MIT licence): over 5,000 outline and 1,000 filled icons, searchable by name or tag and filterable by kind.

### Pages that follow an app

Right-click a page tab and choose **Follow an app**. While that program is in front (for example `obs64.exe`), the deck shows that page, and it goes back when you leave it.

### Sleep

In **Decks**, each deck can go dark after a few minutes without a press. The first press wakes it and doesn't do anything else.

## Importing Stream Deck profiles

Open the layout menu (the **...** next to the layout name) and choose **Import Stream Deck profile**. Profiles from the Stream Deck app on this PC are listed, or you can choose an exported `.streamDeckProfile` file.

Jimmy Mixer brings over pages, folders, pictures, titles (with their position, size and colour) and these actions: hotkeys, open/website, type text, media keys, multi-actions, page and folder keys, soundboard, BarRaider Super Macro (with long press, toggle and push-to-talk) and the old Jimmy Mixer plugin keys. After importing it lists anything it left out.

Importing only reads the profile. It never changes the Stream Deck app's own files.

## Security

- Deck control is off until you switch it on, and only ticked decks are opened.
- Decks are opened in shared mode, never exclusively.
- Deck keys can only use mixer commands from a fixed list: levels, mutes, presets, effects on/off, voices, and the output switch. Nothing that comes in through the pipe can change deck settings.
- **Open** only accepts an `http(s)://` address, a known app link, a plain program name or a full path to something that exists, and it never runs a command line.
- **Close app** only takes a plain `.exe` name and asks the app's windows to close, like clicking X. It never closes Jimmy Mixer.
- **Web request** only goes to `http(s)://` addresses.
- Key pictures are re-encoded as small PNGs before they're stored. Sounds are copied into Jimmy Mixer's own folder (50 MB each at most) and keys can only point at those copies.
- Imported profiles are size-limited and every imported key goes through the same checks as one you set up by hand.

## Where the protocol details came from

The driver is written for Jimmy Mixer. No code was copied; the byte layouts come from these public notes:

- Elgato: [docs.elgato.com/streamdeck/hid](https://docs.elgato.com/streamdeck/hid), node-elgato-stream-deck (MIT), python-elgato-streamdeck
- Ulanzi: redphx/strmdck (MIT), marcelobrake/ulanzi-linux protocol notes (MIT), kastro5/opendeck-ulanzi-d200
- Ajazz / Mirabox: the mirajazz crate and the OpenDeck AKP153, AKP03 and N1 device plugins (device tables and key numbering)
