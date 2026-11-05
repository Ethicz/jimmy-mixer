#pragma once
// USB HID wire formats for stream controllers ("decks"): every Elgato Stream Deck that connects over USB,
// the Ulanzi D200 and the Ajazz / Mirabox family. Written for Jimmy Mixer from public protocol notes:
//   Elgato   docs.elgato.com/streamdeck/hid and the MIT-licensed node-elgato-stream-deck / python-elgato-streamdeck
//   Ulanzi   redphx/strmdck (MIT) and marcelobrake/ulanzi-linux docs/protocol.md (MIT)
//   Mirabox  the mirajazz crate and the OpenDeck device plugins (device tables only)
// No code is copied from any of them; only the facts of the wire format.
//
// Everything here is pure: bytes in, bytes out. The Windows HID layer (win/Hid.*) moves them and the
// DeckManager (Deck.*) decides what to draw. That keeps this file fully testable on Linux.

#include <JuceHeader.h>

#include <cstdint>
#include <string>
#include <vector>

namespace jm::deck {

using Bytes = std::vector<uint8_t>;

enum class Family {
    ElgatoOriginal, // first Stream Deck (2017): BMP images split over two 8 KB reports
    ElgatoMini,     // Mini and 6 Module: BMP images, gen1 reports
    ElgatoGen2,     // MK.2, XL, +, + XL, Neo, Studio, Modules, Galleon K100 SD: JPEG images
    ElgatoPedal,    // three pedals, no screens
    Mirabox,        // Ajazz AKP153 / AKP03, Mirabox N3, Soomfon, Mars Gaming and other re-badges
    Ulanzi,         // Ulanzi D200 / D200X / D200H
};

enum class ImageFormat { None, Bmp, Jpeg, Png };

/** Pixel transform from the drawn (upright) key to what the panel wants, in node-elgato-stream-deck's terms:
    flip x, flip y, then swap x and y. */
struct Transform {
    bool xFlip = false, yFlip = false, transpose = false;
};

/** A side screen: the Stream Deck + touch strip, the Neo info screen, the Galleon's panel. */
enum class Screen { None, PlusStrip, NeoInfo };

struct Model {
    const char* id;    // stable, saved in profiles ("mk2", "plus", ...)
    const char* name;  // what the UI shows
    Family family;
    int cols = 0, rows = 0;  // screen keys, row-major from top left
    int keyW = 0, keyH = 0;  // pixels each key image is drawn at
    ImageFormat format = ImageFormat::None;
    Transform tf;
    int buttons = 0;         // keys without a screen (Neo touch points, Mirabox side keys, Ulanzi side buttons, pedals)
    int dials = 0;
    Screen screen = Screen::None;
    int screenW = 0, screenH = 0;
    Transform screenTf;
    int wideKey = -1;        // Ulanzi: this key spans two cells (the one after it doesn't exist)
    int pv = 0;              // Mirabox protocol version (1..3)
    bool rtl = false;        // Original: keys are numbered right to left on the wire
    int bmpPpm = 0;
    bool smallKeysAt5 = false; // Mirabox AKP153 rev. 2: the right column is drawn smaller
    int mmap = 0;            // Mirabox key numbering: 1 AKP153 family, 2 AKP03 family, 3 N1
    int mode = -1;           // Mirabox: switch into this mode after waking it (the N1 boots as a numpad)

    int screenKeys() const { return cols * rows - (wideKey >= 0 ? 1 : 0); }
    int keyCount() const { return screenKeys() + buttons; }
    bool hasImages() const { return format != ImageFormat::None; }
};

struct UsbId {
    uint16_t vid, pid;
    const char* model;
};

/** Every known model, and the USB ids that map to them. */
const std::vector<Model>& models();
const std::vector<UsbId>& usbIds();
const Model* findModel(const juce::String& id);
const Model* findModel(uint16_t vid, uint16_t pid);
/** Vendor ids worth opening during a scan. */
bool knownVendor(uint16_t vid);

// ---------------------------------------------------------------------------------------------- input
struct Event {
    enum Kind { KeyDown, KeyUp, DialTurn, DialDown, DialUp, Tap, Swipe } kind;
    int index = 0;  // key or dial (keys: 0..screenKeys-1 then buttons)
    int delta = 0;  // DialTurn: clicks (+ is clockwise)
    int x = 0, y = 0, x2 = 0, y2 = 0; // Tap / Swipe on the touch strip, in strip pixels
};

/** Tracks key/dial state between reports, because Elgato sends the whole state each time. */
struct InputState {
    std::vector<bool> keys, dials;
};

/** Decode one input report. `reportId` is the first byte Windows hands back; `data` is everything after it. */
std::vector<Event> parseInput(const Model& m, uint8_t reportId, const uint8_t* data, size_t n, InputState& st);

// ---------------------------------------------------------------------------------------------- output
/** One HID transfer. `feature` reports go through HidD_SetFeature, others through WriteFile.
    bytes[0] is the report id (0 when the device has none). The HID layer pads to the report length. */
struct Report {
    Bytes bytes;
    bool feature = false;
};
using Reports = std::vector<Report>;

/** Physical key position for a logical key index (Original numbers right to left, Mirabox scrambles). */
int wireKey(const Model& m, int key);
/** Logical key index from the device's number for it, or -1. */
int logicalKey(const Model& m, int wire);

/** Pixel size the key's image is drawn at (Mirabox rev. 2 has a smaller right column). */
juce::Rectangle<int> keySize(const Model& m, int key);

/** Encode an upright key image for the panel (resize, transform, BMP/JPEG/PNG). */
Bytes encodeKey(const Model& m, int key, const juce::Image& upright);

/** Reports that put encoded image bytes on a key. Ulanzi takes whole bundles instead (see ulanziBundle). */
Reports keyImage(const Model& m, int key, const Bytes& encoded);
/** Encode an upright side-screen picture (any size up to the screen) as the JPEG the screen wants. */
Bytes encodeScreen(const Model& m, const juce::Image& upright);
/** Reports that draw a JPEG into the side screen at (x, y). */
Reports screenImage(const Model& m, int x, int y, int w, int h, const Bytes& jpeg);
Reports brightness(const Model& m, int percent);
/** What to send right after opening (Mirabox wake-up, Ulanzi screen mode). */
Reports hello(const Model& m, int percent);
/** Sent every keepAliveMs while idle, so the deck doesn't fall back to its own logo. 0 = not needed. */
int keepAliveMs(const Model& m);
Reports keepAlive(const Model& m, int percent);
/** Mirabox: commits the images sent since the last flush. */
Reports flush(const Model& m);
/** Put the deck back to its own idle screen when Jimmy Mixer lets go of it. */
Reports goodbye(const Model& m);

// ---------------------------------------------------------------------------------------------- Ulanzi
/** The D200 only takes a ZIP of every icon plus a manifest. `pngs[i]` is key i's PNG (empty = black).
    `salt` changes the padding file so the bytes at packet boundaries can be moved off 0x00 / 0x7C. */
Bytes ulanziZip(const std::vector<Bytes>& pngs, int salt);
/** A bundle whose bytes at every packet boundary avoid the values the firmware chokes on. */
Bytes ulanziBundle(const std::vector<Bytes>& pngs);
bool ulanziBundleClean(const Bytes& zip);
Reports ulanziSend(const Bytes& zip);
/** One Ulanzi command packet (header, command, little-endian length, payload). */
Report ulanziPacket(uint16_t cmd, const Bytes& payload, uint32_t length);

} // namespace jm::deck
