#pragma once
// What deck keys can do outside the mixer: press hotkeys, type text, media keys, open an app, file or web page.
// Only ever driven by keys the user set up in the Deck page (never by the pipe or anything remote).

#include <JuceHeader.h>

#include <vector>

namespace jm::win {

/** Windows virtual-key codes for "Ctrl+Shift+M" style text; empty if any part isn't a key. Works on every OS. */
std::vector<int> parseCombo(const juce::String& combo);
/** The canonical spelling of a combo ("ctrl+shift+m" -> "Ctrl+Shift+M"), or "" if it doesn't parse. */
juce::String comboText(const juce::String& combo);

/** Press (down) and/or release (up) a combo: modifiers first, released in reverse. */
void sendKeys(const std::vector<int>& vks, bool down, bool up);
void typeText(const juce::String& text);
/** "playpause", "next", "previous", "stop", "volup", "voldown", "mute". */
bool mediaKey(const juce::String& which);
/** Opens an http(s) address in the browser, or an existing file, folder or program. Nothing else. */
bool openTarget(const juce::String& target);
bool isWebAddress(const juce::String& target);

} // namespace jm::win
