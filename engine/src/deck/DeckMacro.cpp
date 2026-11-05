#include "DeckMacro.h"
#include "../win/SysInput.h"

namespace jm::deck {

namespace {
bool mouseWord(const juce::String& w, MacroStep& s) {
    static const std::pair<const char*, const char*> map[] = {
        {"lbutton", "left"}, {"rbutton", "right"}, {"mbutton", "middle"}, {"xbutton1", "x1"}, {"xbutton2", "x2"},
        {"mleftclick", "left"}, {"mrightclick", "right"}, {"mmiddleclick", "middle"},
        {"mleftdblclick", "leftdouble"}, {"mrightdblclick", "rightdouble"}, {"mleftdown", "leftdown"}, {"mleftup", "leftup"},
        {"mrightdown", "rightdown"}, {"mrightup", "rightup"}, {"mmiddledown", "middledown"}, {"mmiddleup", "middleup"}};
    for (auto& [k, v] : map)
        if (w == k) {
            s.kind = MacroStep::Mouse;
            s.text = v;
            return true;
        }
    return false;
}
} // namespace

std::vector<MacroStep> parseMacro(const juce::String& script, bool newlineIsEnter) {
    std::vector<MacroStep> out;
    juce::String text;
    auto flushText = [&] {
        if (text.isNotEmpty()) out.push_back({MacroStep::Text, text});
        text.clear();
    };
    const juce::String s = script.substring(0, 20000);
    int i = 0;
    const int n = s.length();
    while (i < n && out.size() < 500) {
        if (s[i] == '{' && i + 1 < n && s[i + 1] == '{') {
            const int end = s.indexOf(i + 2, "}}");
            if (end < 0) { text << s.substring(i); break; }
            const juce::String body = s.substring(i + 2, end); // "ctrl}{shift}{a" or "pause:400"
            i = end + 2;
            if (body.startsWith("//")) { // comment: skip to the end of the line
                const int nl = s.indexOfChar(i, '\n');
                i = nl < 0 ? n : nl + 1;
                continue;
            }
            flushText();
            juce::StringArray parts;
            parts.addTokens(body, "}{", "");
            parts.removeEmptyStrings();
            if (parts.isEmpty()) continue;
            const juce::String head = parts[0].trim().toLowerCase();
            const juce::String cmd = head.upToFirstOccurrenceOf(":", false, false), arg = head.fromFirstOccurrenceOf(":", false, false);
            MacroStep st;
            if (parts.size() == 1 && cmd == "pause") {
                st.kind = MacroStep::Pause;
                st.ms = juce::jlimit(0, 60000, arg.getIntValue());
                out.push_back(st);
            } else if (parts.size() == 1 && (cmd == "keydown" || cmd == "keyup")) {
                const int vk = win::keyCodeOf(arg);
                if (!vk) continue;
                st.kind = cmd == "keydown" ? MacroStep::Down : MacroStep::Up;
                st.vks = {vk};
                out.push_back(st);
            } else if (parts.size() == 1 && cmd == "keypress") {
                juce::StringArray a;
                a.addTokens(arg, ":", "");
                const int vk = win::keyCodeOf(a[0]);
                const int times = juce::jlimit(1, 100, a.size() > 1 ? a[1].getIntValue() : 1), gap = juce::jlimit(0, 10000, a.size() > 2 ? a[2].getIntValue() : 0);
                if (!vk) continue;
                for (int k = 0; k < times && out.size() < 500; ++k) {
                    if (k && gap) out.push_back({MacroStep::Pause, {}, {}, gap});
                    out.push_back({MacroStep::Chord, {}, {vk}});
                }
            } else if (parts.size() == 1 && (cmd.startsWith("mscroll"))) {
                st.kind = MacroStep::Mouse;
                const int clicks = arg.isEmpty() ? 1 : juce::jlimit(1, 50, arg.getIntValue());
                if (cmd == "mscrollup") { st.text = "scroll"; st.x = clicks; }
                else if (cmd == "mscrolldown") { st.text = "scroll"; st.x = -clicks; }
                else if (cmd == "mscrollleft") { st.text = "hscroll"; st.x = -clicks; }
                else if (cmd == "mscrollright") { st.text = "hscroll"; st.x = clicks; }
                else continue;
                out.push_back(st);
            } else if (parts.size() == 1 && (cmd == "mousemove" || cmd == "mousexy")) {
                st.kind = MacroStep::Mouse;
                st.text = cmd == "mousemove" ? "move" : "moveto";
                st.x = juce::jlimit(-20000, 20000, arg.upToFirstOccurrenceOf(",", false, false).getIntValue());
                st.y = juce::jlimit(-20000, 20000, arg.fromFirstOccurrenceOf(",", false, false).getIntValue());
                out.push_back(st);
            } else if (parts.size() == 1 && mouseWord(cmd, st)) {
                out.push_back(st);
            } else { // a chord: every part is a key
                st.kind = MacroStep::Chord;
                bool ok = true;
                for (auto& p : parts) {
                    const int vk = win::keyCodeOf(p.trim());
                    if (!vk) { ok = false; break; }
                    st.vks.push_back(vk);
                }
                if (ok && !st.vks.empty() && st.vks.size() <= 6) out.push_back(st);
            }
            continue;
        }
        const juce::juce_wchar c = s[i++];
        if (c == '\r') continue;
        if (c == '\n' && newlineIsEnter) {
            flushText();
            out.push_back({MacroStep::Chord, {}, {0x0D}});
            continue;
        }
        text << juce::String::charToString(c);
    }
    flushText();
    return out;
}

int macroDuration(const std::vector<MacroStep>& steps) {
    int t = 0;
    for (auto& s : steps) t += s.kind == MacroStep::Pause ? s.ms : 0;
    return t;
}

} // namespace jm::deck
