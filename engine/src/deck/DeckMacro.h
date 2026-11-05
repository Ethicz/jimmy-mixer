#pragma once
// Macros: plain text plus {{...}} commands, in Super Macro's syntax so imported Super Macro keys keep working.
//   {{ctrl}{shift}{a}}   a chord (modifiers held, last key tapped)
//   {{enter}}            one key
//   {{pause:400}}        wait, in ms
//   {{keydown:lshift}} / {{keyup:lshift}}
//   {{keypress:c:5:200}} press c five times, 200 ms apart
//   {{lbutton}} {{rbutton}} {{mbutton}} {{mleftdblclick}} {{mleftdown}} ... {{mscrollup:3}} {{mousemove:10,-5}} {{mousexy:500,300}}
//   {{//}} comment to the end of the line
// Anything else is typed as text. Pure: parsing only; the deck runs the steps.

#include <JuceHeader.h>

#include <vector>

namespace jm::deck {

struct MacroStep {
    enum Kind { Text, Chord, Down, Up, Pause, Mouse } kind = Text;
    juce::String text;    // Text; Mouse: what (see win::mouse)
    std::vector<int> vks; // Chord / Down / Up
    int ms = 0, x = 0, y = 0;
};

/** `newlineIsEnter`: a line break presses Enter (Super Macro's default). Limited to 500 steps. */
std::vector<MacroStep> parseMacro(const juce::String& script, bool newlineIsEnter = true);

/** Total time the macro waits (ms), for "is it still running". */
int macroDuration(const std::vector<MacroStep>& steps);

} // namespace jm::deck
