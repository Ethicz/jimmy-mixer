// Everything the mixer window uses from Fluent UI (Microsoft's design system for Windows 11).
// Bundled at build time into engine/ui/fluent.js; nothing is loaded from the network.
import { setTheme } from "@fluentui/web-components";
import { webDarkTheme } from "@fluentui/tokens";
import "@fluentui/web-components/button.js";
import "@fluentui/web-components/toggle-button.js";
import "@fluentui/web-components/switch.js";
import "@fluentui/web-components/checkbox.js";
import "@fluentui/web-components/dropdown.js";
import "@fluentui/web-components/listbox.js";
import "@fluentui/web-components/option.js";
import "@fluentui/web-components/text-input.js";
import "@fluentui/web-components/tablist.js";
import "@fluentui/web-components/tab.js";
import "@fluentui/web-components/message-bar.js";
import "@fluentui/web-components/counter-badge.js";
import "@fluentui/web-components/badge.js";
import "@fluentui/web-components/divider.js";
import "@fluentui/web-components/spinner.js";

setTheme(webDarkTheme);
