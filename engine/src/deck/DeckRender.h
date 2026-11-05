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

    /** Changes whenever anything that affects the picture changes. */
    juce::String signature() const;
};

juce::Image drawKey(const Look& look, int w, int h);
juce::Image drawSegment(const Look& look, int w, int h);
juce::Image drawInfo(const juce::String& top, const juce::String& bottom, int w, int h);
/** Big number on a key, used by "identify" so you can tell keys apart. */
juce::Image drawNumber(int n, int w, int h);

/** A PNG data URI of an image (for the Deck page). */
juce::String dataUri(const juce::Image& img);

} // namespace jm::deck
