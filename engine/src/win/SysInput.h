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
/** App links Windows hands to an installed app ("spotify:", "ms-settings:", ...). Only these known schemes. */
bool isAppLink(const juce::String& target);
/** A plain program name Windows can find by itself ("mspaint", "notepad.exe"), no paths or arguments. */
bool isProgramName(const juce::String& target);

/** One key by name, as in combos or Super Macro ("VK_A", "lctrl", "enter", "f13", "oem_plus"). 0 if unknown. */
int keyCodeOf(const juce::String& name);
/** The combo spelling of a virtual-key code ("Ctrl", "M", "F13"), or "" if it has none. */
juce::String keyNameOf(int vk);

/** Mouse: "left", "right", "middle", "x1", "x2" clicks; "leftdown" ... "middleup"; "leftdouble", "rightdouble";
    "scroll" (n clicks, + is up), "hscroll"; "move" (relative x, y); "moveto" (absolute screen x, y). */
void mouse(const juce::String& what, int x, int y);

/** Asks every window of a running program to close, like clicking its X. False if it isn't running. */
bool closeApp(const juce::String& exe);
void lockPc();
void screensOff();
/** The program in front, lower-case ("chrome.exe"), or "" if unknown. */
juce::String foregroundExe();
/** 0..100, measured since the last call (CPU) or now (memory). */
float cpuPercent();
float ramPercent();

} // namespace jm::win
