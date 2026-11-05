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

- **Mixer:** mute, volume up/down, set a volume, effects on/off, Voice FX (on/off or while held), apply a preset, headphones/speakers switch
- **Pages:** next/previous/go to a page, folders (the top-left key of a folder always goes back)
- **Computer:** hotkeys (tap or while held, so push-to-talk works), type text, open a website/app/file, media keys
- **More:** multi-actions (up to 30 steps with waits), countdown timer, deck brightness

Dials turn volume, brightness or pages, and their press can be any key action. By default a volume dial's press mutes that channel.

Switch the Deck page to **Use** to click keys on screen like a dashboard.

## Security

- Deck control is off until you switch it on, and only ticked decks are opened.
- Decks are opened in shared mode, never exclusively.
- Deck keys can only use mixer commands from a fixed list: levels, mutes, presets, effects on/off, voices, and the output switch. Nothing that comes in through the pipe can change deck settings.
- **Open** only accepts an `http(s)://` address or a full path to something that exists, and it never runs a command line.
- Key pictures are re-encoded as small PNGs before they're stored.

## Where the protocol details came from

The driver is written for Jimmy Mixer. No code was copied; the byte layouts come from these public notes:

- Elgato: [docs.elgato.com/streamdeck/hid](https://docs.elgato.com/streamdeck/hid), node-elgato-stream-deck (MIT), python-elgato-streamdeck
- Ulanzi: redphx/strmdck (MIT), marcelobrake/ulanzi-linux protocol notes (MIT), kastro5/opendeck-ulanzi-d200
- Ajazz / Mirabox: the mirajazz crate and the OpenDeck AKP153, AKP03 and N1 device plugins (device tables and key numbering)
