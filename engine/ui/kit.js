// Faceplate component kit: the plain building blocks every page uses (buttons, switches, dropdowns, text boxes,
// message bars, segmented controls). Native elements only, styled by app.css, so they work with the keyboard and
// Narrator the way Windows controls do. Text is only ever set with textContent, never parsed as HTML.
import { ICON_PATHS } from "./icons.js";

export const SVGNS = "http://www.w3.org/2000/svg";

/** Make an element. attrs: class, text, style ({prop | --var: value}), on* handlers, anything else as attributes. */
export function h(tag, attrs = {}, ...kids) {
  const el = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (v === undefined || v === null || v === false) continue;
    if (k === "class") el.className = v;
    else if (k === "text") el.textContent = v;
    else if (k.startsWith("on")) el.addEventListener(k.slice(2), v);
    else if (k === "style") for (const [sk, sv] of Object.entries(v)) { if (sk.startsWith("--")) el.style.setProperty(sk, sv); else el.style[sk] = sv; }
    else el.setAttribute(k, v === true ? "" : v);
  }
  for (const kid of kids.flat()) if (kid !== null && kid !== undefined && kid !== false) el.append(kid instanceof Node ? kid : document.createTextNode(String(kid)));
  return el;
}

/** A 24 px outline icon (Tabler). Unknown names fall back to the app icon. */
export function icon(name) {
  const s = document.createElementNS(SVGNS, "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.setAttribute("class", "i");
  s.setAttribute("aria-hidden", "true");
  for (const d of ICON_PATHS[name] || ICON_PATHS.app) {
    const p = document.createElementNS(SVGNS, "path");
    p.setAttribute("d", d);
    s.append(p);
  }
  return s;
}

/** A button with words. appearance: primary (the signal colour) | secondary | subtle | danger. */
export function button(label, onclick, { appearance = "secondary", ic, title, disabled } = {}) {
  return h("button", { type: "button", class: "btn " + appearance, title, disabled: !!disabled, onclick },
    ic ? icon(ic) : null, label ? h("span", { class: "bl", text: label }) : null);
}

/** A round icon-only button; label is its tooltip and its name for Narrator. pressed: a toggle's state. */
export function iconButton(ic, label, onclick, { appearance = "subtle", pressed, disabled } = {}) {
  return h("button", { type: "button", class: "ibtn " + appearance + (pressed ? " pressed" : ""), title: label, "aria-label": label,
    "aria-pressed": pressed === undefined ? null : String(!!pressed), disabled: !!disabled, onclick }, icon(ic));
}

/** A dropdown (native, so its list is the Windows one). options: [{ value, text }]. onchange(value). */
export function dropdown(options, value, onchange, { label, placeholder, cls } = {}) {
  const s = h("select", { class: "dd" + (cls ? " " + cls : ""), "aria-label": label, title: null });
  const has = options.some((o) => o.value === value);
  if (placeholder && !has) s.append(h("option", { value: "", disabled: true, selected: true, text: placeholder }));
  for (const o of options) {
    const opt = h("option", { value: o.value, text: o.text });
    if (o.value === value) opt.selected = true;
    s.append(opt);
  }
  // A dropdown can't wrap a long name (a device, say), so its full text is always in its tooltip too.
  const tip = () => { const o = s.options[s.selectedIndex]; if (o) s.title = o.textContent; };
  tip();
  s.addEventListener("change", () => { tip(); if (onchange) onchange(s.value); });
  return s;
}

/** On/off switch. .checked reads and sets it; a "change" event fires when it's clicked. */
export function fswitch(checked, onchange, label) {
  const s = h("button", { type: "button", class: "sw", role: "switch", "aria-label": label, title: label });
  let on = !!checked;
  const show = () => s.setAttribute("aria-checked", String(on));
  Object.defineProperty(s, "checked", { get: () => on, set: (v) => { on = !!v; show(); } });
  show();
  s.addEventListener("click", () => { on = !on; show(); s.dispatchEvent(new Event("change")); });
  if (onchange) s.addEventListener("change", () => onchange(on));
  return s;
}

/** A checkbox, for lists where you tick several things. */
export function fcheck(checked, onchange, label) {
  const c = h("input", { type: "checkbox", class: "cb", "aria-label": label });
  c.checked = !!checked;
  if (onchange) c.addEventListener("change", () => onchange(c.checked));
  return c;
}

/** A one-line text box. */
export function textInput({ value = "", placeholder, label, maxlength, oninput, onenter, type = "text" } = {}) {
  const t = h("input", { type, class: "tin", placeholder, "aria-label": label, maxlength, spellcheck: "false", autocomplete: "off" });
  t.value = value;
  if (oninput) t.addEventListener("input", () => oninput(t.value));
  if (onenter) t.addEventListener("keydown", (e) => { if (e.key === "Enter") onenter(t.value); });
  return t;
}

/** A message bar: warning, error or info, with optional action buttons. */
export function msgBar(intent, text, ...acts) {
  const kind = intent === "error" ? "error" : intent === "info" ? "info" : "warning";
  return h("div", { class: "msg " + kind, role: kind === "error" ? "alert" : "status" },
    icon(kind === "info" ? "info" : "alert"), h("div", { class: "msgt" }, ...[].concat(text)), acts.filter(Boolean).length ? h("div", { class: "msga" }, ...acts) : null);
}

/**
 * Segmented control: one choice out of a few, side by side (a radio group to Narrator).
 * items: [{ value, label, ic? }]. Returns the element; .set(value) moves the choice without firing.
 */
export function segmented(label, items, value, onpick, { small } = {}) {
  const box = h("div", { class: "seg" + (small ? " sm" : ""), role: "radiogroup", "aria-label": label });
  let cur = value;
  const btns = items.map((it) => h("button", { type: "button", class: "segb", role: "radio", "aria-label": it.ic ? it.label : null, title: it.title || (it.ic ? it.label : null),
    onclick: () => { if (it.value !== cur) { box.set(it.value); onpick(it.value); } } }, it.ic ? icon(it.ic) : null, it.ic && !it.text ? null : h("span", { text: it.text || it.label })));
  box.append(...btns);
  box.set = (v) => { cur = v; items.forEach((it, i) => { const on = it.value === v; btns[i].setAttribute("aria-checked", String(on)); btns[i].tabIndex = on ? 0 : -1; }); };
  box.addEventListener("keydown", (e) => {
    const d = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 }[e.key];
    if (!d) return;
    e.preventDefault();
    const i = Math.max(0, items.findIndex((it) => it.value === cur));
    const next = items[(i + d + items.length) % items.length];
    box.set(next.value);
    onpick(next.value);
    btns[items.indexOf(next)].focus();
  });
  box.set(value);
  if (!items.some((it) => it.value === value) && btns[0]) btns[0].tabIndex = 0;
  return box;
}

/** Black or white, whichever reads better on a colour (WCAG relative luminance). */
export function inkFor(hex) {
  const m = /^#?([0-9a-f]{6})$/i.exec(String(hex).trim());
  if (!m) return "#ffffff";
  const ch = [0, 2, 4].map((i) => parseInt(m[1].slice(i, i + 2), 16) / 255).map((c) => (c <= 0.03928 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4)));
  const L = 0.2126 * ch[0] + 0.7152 * ch[1] + 0.0722 * ch[2];
  return (L + 0.05) / 0.05 > 1.05 / (L + 0.05) ? "#111111" : "#ffffff";
}
/** Contrast ratio between two colours (1 to 21). */
export function contrast(a, b) {
  const lum = (hex) => {
    const m = /^#?([0-9a-f]{6})$/i.exec(String(hex).trim());
    if (!m) return 0;
    const ch = [0, 2, 4].map((i) => parseInt(m[1].slice(i, i + 2), 16) / 255).map((c) => (c <= 0.03928 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4)));
    return 0.2126 * ch[0] + 0.7152 * ch[1] + 0.0722 * ch[2];
  };
  const [x, y] = [lum(a), lum(b)].sort((p, q) => q - p);
  return (x + 0.05) / (y + 0.05);
}
