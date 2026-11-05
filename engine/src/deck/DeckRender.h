#pragma once
// Draws deck keys, Stream Deck + dial segments and the Neo info screen, in Jimmy Mixer's own look.
// The same pictures go to the hardware and to the Deck page, so what you see on screen is what the deck shows.

#include <JuceHeader.h>

namespace jm::deck {

struct Look {
    enum State { Normal, On, Muted, Dim, Alert };
    juce::String title, value, icon;
    juce::Colour color;       // accent (a channel's colour); transparent = the default teal
    State state = Normal;
    float level = -1.0f;      // 0..1 bar along the bottom (volume), < 0 for none
    juce::Image image;        // a custom picture filling the key
    juce::String imageId;     // identifies `image` for change detection
    bool hideTitle = false;
    bool empty = false;       // nothing assigned
    int titlePos = 2;         // 0 top, 1 middle, 2 bottom
    float titleScale = 1.0f;
    juce::Colour titleColour; // transparent = default

    /** Changes whenever anything that affects the picture changes. */
    juce::String signature() const;
};

juce::Image drawKey(const Look& look, int w, int h);
juce::Image drawSegment(const Look& look, int w, int h);
juce::Image drawInfo(const juce::String& top, const juce::String& bottom, int w, int h);
/** Big number on a key, used by "identify" so you can tell keys apart. */
juce::Image drawNumber(int n, int w, int h);

/** The full icon pack (Tabler, MIT): "t:name" outline and "tf:name" filled icons, from engine/ui/iconpack.js. */
void setIconPack(const juce::String& packJs);
/** True for a built-in icon name or a pack icon. */
bool iconKnown(const juce::String& name);

/** A PNG data URI of an image (for the Deck page). */
juce::String dataUri(const juce::Image& img);

} // namespace jm::deck
