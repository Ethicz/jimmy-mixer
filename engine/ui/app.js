// Jimmy Mixer window: a studio workspace (pages along the bottom, inspector on the right, effects chain docked below).
// Controls are Fluent UI web components (bundled into fluent.js), restyled by app.css.
// Talks to the engine through one native function (jm) and two events (state, meters).
// Rule for this file: text from the engine is only ever set with textContent, never parsed as HTML.
import "./fluent.js";
import { ICON_PATHS } from "./icons.js";
import { createEditor, fmtParam } from "./fxui.js";
import { knob } from "./controls.js";
import { voiceAssistant } from "./voice.js";
import { deckPage, mockDeck } from "./deck.js";
import { studio, mockStudio } from "./studio.js";

// ============================================================================ bridge
const backend = window.__JUCE__ && window.__JUCE__.backend;
const pending = new Map();
let nextId = 1;
if (backend) {
  backend.addEventListener("__juce__complete", ({ promiseId, result }) => {
    const done = pending.get(promiseId);
    pending.delete(promiseId);
    if (done) done(result);
  });
}
function call(req) {
  if (!backend) return mock.call(req);
  return new Promise((resolve) => {
    const id = nextId++;
    pending.set(id, resolve);
    backend.emitEvent("__juce__invoke", { name: "jm", params: [req], resultId: id });
  });
}
function on(event, fn) {
  if (backend) backend.addEventListener(event, fn);
  else mock.on(event, fn);
}
/** Send a command; show the engine's message if it says no. */
async function jm(cmd, args = {}) {
  const res = await call({ cmd, ...args });
  if (res && res.ok === false && res.error) toast(res.error, true);
  return res || { ok: false };
}

// ============================================================================ DOM + Fluent helpers
const $ = (id) => document.getElementById(id);
function h(tag, attrs = {}, ...kids) {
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
const pref = {
  get(k, d) { try { const v = localStorage.getItem("jm." + k); return v === null ? d : JSON.parse(v); } catch { return d; } },
  set(k, v) { try { localStorage.setItem("jm." + k, JSON.stringify(v)); } catch { /* per-viewer convenience only */ } },
};
const SVGNS = "http://www.w3.org/2000/svg";
function icon(name, slot) {
  const s = document.createElementNS(SVGNS, "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.setAttribute("class", "i");
  s.setAttribute("aria-hidden", "true");
  if (slot) s.setAttribute("slot", slot);
  for (const d of ICON_PATHS[name] || ICON_PATHS.app) {
    const p = document.createElementNS(SVGNS, "path");
    p.setAttribute("d", d);
    s.append(p);
  }
  return s;
}
/** Fluent button. appearance: primary | secondary | subtle | transparent */
function button(label, onclick, { appearance = "secondary", ic, title, disabled } = {}) {
  return h("fluent-button", { appearance, size: "small", title, disabled: !!disabled, onclick }, ic ? icon(ic, "start") : null, label);
}
function iconButton(ic, label, onclick, { appearance = "subtle", pressed, disabled } = {}) {
  return h("fluent-button", { appearance, size: "small", "icon-only": true, title: label, "aria-label": label, "aria-pressed": pressed === undefined ? null : String(!!pressed), class: pressed ? "pressed" : "", disabled: !!disabled, onclick }, icon(ic));
}
/** Fluent dropdown. options: [{ value, text }]. Calls onchange(value) when the user picks something. */
function dropdown(options, value, onchange, { label, placeholder, cls } = {}) {
  const lb = h("fluent-listbox");
  for (const o of options) {
    const opt = h("fluent-option", { value: o.value }, o.text);
    if (o.value === value) opt.setAttribute("selected", "");
    lb.append(opt);
  }
  const dd = h("fluent-dropdown", { size: "small", "aria-label": label, placeholder, class: cls }, lb);
  dd.addEventListener("change", () => onchange && onchange(dd.value));
  return dd;
}
/** On/off control: a toggle switch. Lists where you tick several things use fcheck instead. */
function fswitch(checked, onchange, label, tag = "fluent-switch") {
  const s = h(tag, { "aria-label": label, title: label });
  s.checked = !!checked;
  s.addEventListener("change", () => onchange(s.checked));
  return s;
}
function fcheck(checked, onchange, label) { return fswitch(checked, onchange, label, "fluent-checkbox"); }
function textInput({ value = "", placeholder, label, maxlength, oninput, onenter } = {}) {
  const t = h("fluent-text-input", { "control-size": "small", placeholder, "aria-label": label, maxlength });
  t.value = value;
  if (oninput) t.addEventListener("input", () => oninput(t.value));
  if (onenter) t.addEventListener("keydown", (e) => { if (e.key === "Enter") onenter(t.value); });
  return t;
}

const CH_ICONS = ["mic", "headset", "headphones", "app", "game", "music", "playlist", "vinyl", "chat", "browser", "system", "video", "movie", "tv", "speaker", "radio", "wave", "guitar", "piano", "bell", "sparkles", "fx"];
const COLORS = ["#e3707a", "#8e86f0", "#3fc1b0", "#e8a23c", "#479ef5", "#c780e8", "#62c46b", "#ee8a4a", "#a8a8b0"];
/** The mixes, in order: Me (what you hear), Stream, then any added ones (Chat, VOD...). */
function mixList() {
  const ms = S && S.model && S.model.mixes && S.model.mixes.length ? S.model.mixes : [{ id: "monitor", name: "Me", icon: "headphones" }, { id: "stream", name: "Stream", icon: "broadcast" }];
  return ms.map((m, i) => ({ ...m, idx: i, short: m.name.split(/\s+/)[0].slice(0, 7) }));
}
/** A channel's level in a mix. */
const lv = (c, id) => (id === "monitor" ? c.monitor : id === "stream" ? c.stream : (c.levels && c.levels[id]) || { db: 0, mute: true });
// ---- Voice FX: ids and icons in the engine's order (engine/src/fx/Vocal.cpp voices()); names come from the effect's spec
const VOICE_IDS = ["off", "robot", "chipmunk", "helium", "deep", "monster", "demon", "alien", "dalek", "telephone", "radio", "walkie", "megaphone", "cave", "cathedral", "echo", "underwater", "drunk", "stadium", "autotune", "choir", "ghost"];
const VOICE_ICONS = ["mic", "robot", "kid", "balloon", "deep", "skull", "flame", "alien", "ufo", "phone", "radio", "antenna", "megaphone", "mountain", "church", "repeat", "ripple", "bottle", "stadium", "music", "choir", "ghost"];
function voiceNames() {
  const spec = (S.builtins || []).find((b) => b.id === "builtin:voicefx");
  const p = spec && spec.params.find((x) => x.id === "voice");
  return p ? p.choices : VOICE_IDS;
}
/** The active voice on a channel (index into VOICE_IDS), 0 when off. */
function voiceOn(c) {
  const p = c && c.plugins.find((x) => x.pluginId === "builtin:voicefx" && !x.bypass);
  return p && p.params ? Math.round(p.params.voice || 0) : 0;
}
const voiceChannels = () => S.model.channels.filter((c) => c.kind === "input");
let voiceChannel = pref.get("voiceChannel", "");
function voiceTarget() { const list = voiceChannels(); return list.find((c) => c.id === voiceChannel) || list[0] || null; }
/** A mix's master level. */
const masterLv = (id) => (id === "monitor" ? S.model.monitor : id === "stream" ? S.model.stream : ((S.model.mixes || []).find((m) => m.id === id) || {}).level || { db: 0, mute: false });

// ============================================================================ dB / fader math
const MIN_DB = -60, MAX_DB = 12;
const TAPER = [[0, -60], [0.22, -30], [0.5, -12], [0.78, 0], [1, 12]];
function posToDb(p) {
  p = Math.min(1, Math.max(0, p));
  for (let i = 1; i < TAPER.length; i++) {
    const [p0, d0] = TAPER[i - 1], [p1, d1] = TAPER[i];
    if (p <= p1) return Math.round((d0 + ((p - p0) / (p1 - p0)) * (d1 - d0)) * 2) / 2;
  }
  return MAX_DB;
}
function posToDbExact(p) {
  p = Math.min(1, Math.max(0, p));
  for (let i = 1; i < TAPER.length; i++) {
    const [p0, d0] = TAPER[i - 1], [p1, d1] = TAPER[i];
    if (p <= p1) return d0 + ((p - p0) / (p1 - p0)) * (d1 - d0);
  }
  return MAX_DB;
}
function dbToPos(db) {
  db = Math.min(MAX_DB, Math.max(MIN_DB, db));
  for (let i = 1; i < TAPER.length; i++) {
    const [p0, d0] = TAPER[i - 1], [p1, d1] = TAPER[i];
    if (db <= d1) return p0 + ((db - d0) / (d1 - d0)) * (p1 - p0);
  }
  return 1;
}
const clampDb = (d) => Math.min(MAX_DB, Math.max(MIN_DB, Math.round(d * 2) / 2));
// Real minus signs and an infinity for "off", like a hardware mixer's display.
const signed = (v) => (v > 0 ? "+" : v < 0 ? "\u2212" : "") + Math.abs(v).toFixed(1);
const fmtDb = (db) => (db <= MIN_DB ? "\u2212\u221E" : signed(db)) + " dB";
const fmtVal = (db) => (db <= MIN_DB ? "\u2212\u221E" : signed(db));
/** Reads a level someone typed: "-6", "−6 dB", "+3", "inf". */
function parseDb(t) {
  const s = String(t).trim().toLowerCase().replace(/\u2212/g, "-").replace(/db$/, "").trim();
  if (/^-?(inf|\u221e|off)$/.test(s)) return MIN_DB;
  const v = Number(s);
  return Number.isFinite(v) ? clampDb(Math.round(v * 10) / 10) : null;
}
const peakToPos = (pk) => (pk <= 0.000001 ? 0 : Math.min(1, Math.max(0, (20 * Math.log10(pk) + 60) / 60)));

// ============================================================================ state
let S = null;                        // latest view from the engine
const PAGES = [["home", "Home", "home"], ["mixer", "Mixer", "sliders"], ["routing", "Routing", "matrix"], ["effects", "Effects", "fxwave"], ["deck", "Deck", "deck"], ["studio", "Studio", "camera"]];
let page = PAGES.some(([id]) => id === pref.get("page", "home")) ? pref.get("page", "home") : "home";
let panel = null;                    // inspector: { kind: "fx" | "voice" | "apps" } | null (the selected channel)
let focusId = pref.get("focusMix", "monitor"); // the mix the Mixer's faders control
let selId = pref.get("selCh", "");   // the channel the inspector and the effects dock show
let browserOpen = pref.get("browser", innerWidth >= 1280);
let dockOpen = pref.get("dock", innerHeight >= 760);
let insertAt = null, picking = false;
let pluginFilter = "", pluginCat = "All types", appFilter = "";
let chainClip = null;
let fxOpen = null;                     // uid of the built-in effect whose editor is expanded
const editors = new Map();             // uid -> editor (kept alive across re-renders so drags survive)
let watched = "";                      // channel whose effect meters the engine is streaming
/** Trim knob for a channel (sends throttled while turning, exact value on release). */
function trimKnob(c, size) {
  let last = 0;
  return knob({ label: "Trim", min: -24, max: 24, step: 0.5, def: 0, value: c.trim, size, color: c.color, format: (v) => (v > 0 ? "+" : "") + v.toFixed(1),
    onChange: (v, final) => { const now = performance.now(); if (final || now - last > 60) { last = now; call({ cmd: "channel.update", id: c.id, trim: v }); } } }).el;
}
const fxUi = () => ({ h, dropdown, button, iconButton, fswitch, toast, knob, icon, send: (uid, params) => jm("fx.set", { uid, params }) });
function builtinSpec(pluginId) { return (S.builtins || []).find((b) => b.id === pluginId); }
function editorFor(p) {
  let ed = editors.get(p.uid);
  const spec = builtinSpec(p.pluginId);
  if (!spec || !p.params) return null;
  if (!ed) { ed = createEditor(spec, p, fxUi()); editors.set(p.uid, ed); }
  return ed;
}
const links = new Set(pref.get("links", []));
let boardSig = "", panelSig = "";
let setupShown = false;
let settingsOpen = false, settingsSig = "", settingsTab = pref.get("settingsTab", "devices"); // the settings window (see "settings window" below)
let appIcons = {}, iconsVersion = -1; // exe -> PNG data URI (from the engine, which reads them from the .exe)
function appIcon(exe, cls = "aico") {
  const uri = appIcons[exe];
  if (!uri || !/^data:image\/png;base64,[A-Za-z0-9+/=]+$/.test(uri)) return null; // only our own PNG data
  return h("img", { class: cls, src: uri, alt: "", "aria-hidden": "true" });
}
const faders = new Map();

// ============================================================================ meters
const meters = new Map(); // key -> Set of { el, horiz, target, shown }
/** LED level meter with peak hold. Ballistics: instant rise, 20 dB per 1.7 s fall (peak programme meter), 1.5 s hold. */
const METER_FALL = (20 / 1.7) / 60; // meter spans 60 dB -> position units per second
/** map: peak (linear) -> 0..1 position. Default: -60..0 dBFS. Level tracks pass the fader taper so the
 *  level lines up with the fader: a full-scale source never rises past the handle. */
function meterEl(key, horiz, map) {
  const lvl = h("i", { class: "lvl" }), pk = h("i", { class: "pk" });
  const el = h("div", { class: "leds" + (horiz ? " h" : "") }, h("i", { class: "unlit" }), lvl, pk);
  if (!meters.has(key)) meters.set(key, new Set());
  meters.get(key).add({ el, lvl, pk, horiz, map: map || peakToPos, target: 0, shown: 0, peak: 0, hold: 0 });
  return el;
}
function setMeter(key, peak) {
  const set = meters.get(key);
  if (set) for (const m of set) m.target = Math.max(m.target, m.map(peak));
}
let lastFrame = performance.now();
function animate(t) {
  const dt = Math.min(0.1, (t - lastFrame) / 1000);
  lastFrame = t;
  for (const [key, set] of meters) {
    for (const m of set) {
      if (!m.el.isConnected) { set.delete(m); continue; }
      m.shown = m.target > m.shown ? m.target : Math.max(m.target, m.shown - dt * METER_FALL);
      m.target = 0;
      if (m.shown >= m.peak) { m.peak = m.shown; m.hold = t + 1500; }
      else if (t > m.hold) m.peak = Math.max(m.shown, m.peak - dt * METER_FALL);
      const rest = ((1 - m.shown) * 100).toFixed(1) + "%";
      m.lvl.style.clipPath = m.horiz ? `inset(0 ${rest} 0 0)` : `inset(${rest} 0 0 0)`;
      const pp = (m.peak * 100).toFixed(1) + "%";
      if (m.horiz) m.pk.style.left = `calc(${pp} - 2px)`; else m.pk.style.bottom = `calc(${pp} - 2px)`;
      m.pk.classList.toggle("on", m.peak > 0.02);
      m.pk.classList.toggle("hot", m.peak > 0.985);
    }
    if (!set.size) meters.delete(key);
  }
  requestAnimationFrame(animate);
}
requestAnimationFrame(animate);

// ============================================================================ faders
const SCALE_MARKS = [12, 6, 0, -6, -12, -20, -30, -40, -60];
/**
 * Hardware-style fader: recessed slot, dB scale, metal cap with a colored stripe, LED meter alongside.
 * Grab the cap to move it from where it is (no jump); click the slot to jump. Shift: fine. Double-click: 0 dB.
 */
function makeFader({ key, label, horizontal, onSet, scale, variant, meter }) {
  const glow = h("i", { class: "glow" });
  const groove = h("div", { class: "groove" }, glow, h("i", { class: "unity" }));
  const cap = h("div", { class: "fcap" }, h("i", { class: "stripe" }));
  const parts = [groove];
  if (!horizontal && scale) parts.unshift(h("div", { class: "scale", "aria-hidden": "true" },
    ...SCALE_MARKS.map((d) => h("span", { class: d === 0 ? "u" : "", style: { "--p": dbToPos(d).toFixed(4) }, text: d === -60 ? "\u221E" : d > 0 ? "+" + d : String(d) }))));
  parts.push(h("div", { class: "meter" }, meterEl(meter || baseKey(key), horizontal, variant === "track" ? (pk) => (pk <= 0.000001 ? 0 : dbToPos(20 * Math.log10(pk))) : null)), cap);
  const el = h("div", { class: variant === "track" ? (horizontal ? "lf h" : "lf") : horizontal ? "hf" : "vf", tabindex: 0, role: "slider", "aria-label": label, "aria-orientation": horizontal ? "horizontal" : "vertical", "aria-valuemin": MIN_DB, "aria-valuemax": MAX_DB, title: `${label}\nDrag, scroll or use the arrow keys. Shift for fine moves, double-click for 0 dB.` }, ...parts);
  const readout = h("div", { class: "val", title: "Click to type a level", role: "button", tabindex: "0", "aria-label": `Type a level for ${label}` });
  let value = 0, drag = null, lastSent = 0, timer = null;
  const typeLevel = () => {
    if (readout.querySelector("input")) return;
    const inp = h("input", { class: "valedit", value: value <= MIN_DB ? "-inf" : value.toFixed(1), "aria-label": `Level for ${label} in dB`, spellcheck: "false" });
    let done = false;
    const finish = (keep) => {
      if (done) return;
      done = true;
      const v = keep ? parseDb(inp.value) : null;
      readout.textContent = fmtVal(value); // the text box goes first, so the new value can show
      if (v !== null) send(v, true);
      else if (keep && inp.value.trim()) toast("Type a level like -6 or +3");
    };
    inp.addEventListener("keydown", (e) => { e.stopPropagation(); if (e.key === "Enter") { finish(true); readout.focus(); } if (e.key === "Escape") { finish(false); readout.focus(); } });
    inp.addEventListener("blur", () => finish(true));
    readout.replaceChildren(inp);
    inp.focus();
    inp.select();
  };
  readout.addEventListener("click", typeLevel);
  readout.addEventListener("keydown", (e) => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); typeLevel(); } });
  function show(db) {
    const p = dbToPos(db);
    el.style.setProperty("--p", p.toFixed(4));
    if (!readout.querySelector("input")) readout.textContent = fmtVal(db);
    el.setAttribute("aria-valuenow", db);
    el.setAttribute("aria-valuetext", fmtDb(db));
  }
  function send(db, final) {
    const prev = value;
    value = db;
    show(db);
    const now = performance.now();
    clearTimeout(timer);
    if (final || now - lastSent > 45) { lastSent = now; onSet(db, prev); }
    else timer = setTimeout(() => { lastSent = performance.now(); onSet(value, prev); }, 50);
  }
  const travel = () => { const r = groove.getBoundingClientRect(); return horizontal ? { a: r.left, len: r.width } : { a: r.bottom, len: r.height }; };
  const posAt = (e) => { const t = travel(); return horizontal ? (e.clientX - t.a) / t.len : (t.a - e.clientY) / t.len; };
  el.addEventListener("pointerdown", (e) => {
    if (e.button !== 0) return;
    el.setPointerCapture(e.pointerId);
    el.focus();
    const onCap = !!e.target.closest(".fcap");
    drag = { start: horizontal ? e.clientX : e.clientY, p0: onCap ? dbToPos(value) : posAt(e), shift: e.shiftKey };
    el.classList.add("drag");
    if (!onCap) send(posToDb(drag.p0), false);
  });
  el.addEventListener("pointermove", (e) => {
    if (!drag) return;
    const cur = horizontal ? e.clientX : e.clientY;
    if (e.shiftKey !== drag.shift) { drag = { start: cur, p0: dbToPos(value), shift: e.shiftKey }; return; }
    const d = (horizontal ? cur - drag.start : drag.start - cur) / travel().len * (e.shiftKey ? 0.2 : 1);
    send(e.shiftKey ? clampDb(Math.round(posToDbExact(drag.p0 + d) * 10) / 10) : posToDb(drag.p0 + d), false);
  });
  const end = () => { if (!drag) return; drag = null; el.classList.remove("drag"); send(value, true); };
  el.addEventListener("pointerup", end);
  el.addEventListener("pointercancel", end);
  el.addEventListener("dblclick", () => send(0, true));
  el.addEventListener("wheel", (e) => { e.preventDefault(); const up = (horizontal ? -e.deltaY - e.deltaX : -e.deltaY) > 0; send(clampDb(value + (up ? 0.5 : -0.5)), true); }, { passive: false });
  el.addEventListener("keydown", (e) => {
    const step = { ArrowUp: 0.5, ArrowRight: 0.5, ArrowDown: -0.5, ArrowLeft: -0.5, PageUp: 3, PageDown: -3 }[e.key];
    if (step) { e.preventDefault(); send(clampDb(value + step), true); }
    else if (e.key === "Home") send(MIN_DB, true);
    else if (e.key === "End") send(MAX_DB, true);
    else if (e.key === "0") send(0, true);
  });
  const ctl = { el, readout, get value() { return value; }, set(db) { if (!drag) { value = db; show(db); } } };
  faders.set(key, ctl);
  return ctl;
}
/** "ins:ch1:monitor" -> "ch1:monitor": the same level shown in another place (inspector, Home). */
const baseKey = (key) => key.replace(/^(ins|home):/, "");
/** The level and mute a fader or button key stands for: "ch:mix" or "master:mix". */
function levelOf(key) {
  const k = baseKey(key);
  if (k.startsWith("master:")) return masterLv(k.slice(7));
  const i = k.lastIndexOf(":");
  const c = S.model.channels.find((x) => x.id === k.slice(0, i));
  return c ? lv(c, k.slice(i + 1)) : null;
}
const MIX_COLORS = ["#2ee6d6", "#9b7bff", "#5aa9ff", "#ffb547", "#f272b6"];
const mixColor = (mx) => MIX_COLORS[mx.idx % MIX_COLORS.length];
function focusMix() { const ms = mixList(); return ms.find((m) => m.id === focusId) || ms[0]; }
function setFocus(id) { focusId = id; pref.set("focusMix", id); boardSig = ""; render(); }
function selected() { const cs = S.model.channels; return cs.find((c) => c.id === selId) || cs[0] || null; }
function selectChannel(c, kind) {
  selId = c.id;
  pref.set("selCh", c.id);
  if (kind !== undefined) panel = kind ? { kind, id: c.id } : null;
  else if (panel && panel.kind === "fx") panel = { kind: "fx", id: c.id };
  else if (panel && panel.kind !== "voice" && panel.kind !== "apps") panel = null;
  insertAt = null; picking = false;
  boardSig = ""; panelSig = ""; dockSig = "";
  render();
}
function channelLevel(c, mix, db, prev) {
  call({ cmd: "channel.level", id: c.id, mix, db });
  if (!links.has(c.id)) return;
  for (const mx of mixList()) { // linked: every other mix moves by the same amount
    if (mx.id === mix) continue;
    const f = faders.get(c.id + ":" + mx.id);
    const next = clampDb((f ? f.value : lv(c, mx.id).db) + (db - prev));
    if (f) f.set(next);
    call({ cmd: "channel.level", id: c.id, mix: mx.id, db: next });
  }
}
function toggleLink(id) {
  if (links.has(id)) links.delete(id); else links.add(id);
  pref.set("links", [...links]);
  boardSig = "";
  render();
}
function muteButton(key, label, onclick, muted) {
  const b = h("button", { class: "mute", "data-mute": key, title: label, "aria-label": label, onclick });
  setMuteBtn(b, muted);
  return b;
}
function setMuteBtn(b, muted) {
  if (b.classList.contains("on") === muted && b.firstChild) return;
  b.classList.toggle("on", muted);
  b.setAttribute("aria-pressed", muted);
  b.replaceChildren(icon(muted ? "muted" : "speaker"));
}

// ============================================================================ render
function render() {
  if (!S || !S.model) return;
  if (panel && panel.id && !S.model.channels.some((c) => c.id === panel.id)) panel = null;
  renderNav();
  renderTop();
  renderBanner();
  renderStatus();
  if (page === "mixer" || page === "routing") renderMixer();
  else if (page === "home") renderHome();
  else if (page === "studio") renderStudioPage();
  else if (page === "deck") renderDeckPage();
  else renderEffectsPage();
  renderBrowser();
  renderPanel();
  renderDock();
  renderDiscover();
  drawAppsPop();
  updateMicBtn();
  if (S.iconsVersion !== undefined && S.iconsVersion !== iconsVersion) {
    iconsVersion = S.iconsVersion;
    call({ cmd: "icons" }).then((r) => { if (r && r.ok) { const { ok, ...icons } = r; appIcons = icons; boardSig = ""; panelSig = ""; browserSig = ""; render(); } });
  }
  if (!S.model.setupDone && !setupShown) { setupShown = true; openWizard(pref.get("wizStep", "welcome")); }
  wizOnState();
  if (settingsOpen && settingsTab !== "controls") { // keep the open settings page in step (devices plugged in, defaults changed)
    const sig = JSON.stringify([settingsTab, S.devices, S.model.sink, S.model.monitorDevice, S.model.streamDevice, S.model.latency, S.model.clipGuard, S.model.askNewApps, S.model.pluginFolders, S.status.autostart, S.status.sink, S.version]);
    if (sig !== settingsSig) { settingsSig = sig; renderSettings(); }
  }
  if (ctl && !ctl.learn) { const sig = JSON.stringify([S.model.midiMaps, S.midiDevices, S.midiBusy, S.controls, S.model.oscPort, S.model.oscLan, S.model.serialPorts, S.model.serialBaud]); if (sig !== ctl.sig) { ctl.sig = sig; drawControllers(); } }
}
// ---- new app prompt: "Discovered VALORANT. Send it to Game?" ----------------------------------
let discoverSig = "";
function renderDiscover() {
  let box = $("discover");
  if (!box) { box = h("div", { id: "discover", class: "discover", role: "region", "aria-label": "New apps" }); document.body.append(box); }
  const list = S.model.setupDone ? (S.newApps || []) : [];
  const targets = S.model.channels.filter((c) => c.kind === "apps");
  const sig = JSON.stringify([list, targets.map((c) => [c.id, c.name, c.color])]);
  if (sig === discoverSig) return;
  discoverSig = sig;
  box.replaceChildren(...list.map((a) => {
    const sug = targets.find((c) => c.id === a.suggest);
    const others = targets.filter((c) => c !== sug).map((c) => ["", c.name, () => jm("app.assign", { exe: a.exe, channel: c.id })]);
    return h("div", { class: "disc", role: "group", "aria-label": `New app ${a.name}` },
      h("div", { class: "dh" }, h("b", { text: a.name }), h("span", { class: "grow" }),
        iconButton("x", `Keep ${a.name} on System`, () => jm("app.dismiss", { exe: a.exe }))),
      h("div", { class: "dt", text: sug ? `New app. Send it to ${sug.name}?` : "New app. It's playing on System. Pick a channel for it?" }),
      h("div", { class: "row-flex" },
        sug ? button(`Send to ${sug.name}`, () => jm("app.assign", { exe: a.exe, channel: sug.id }), { appearance: "primary" }) : null,
        others.length ? button(sug ? "Other" : "Pick channel", (e) => menu(e, [{ header: `Send ${a.name} to` }, ...others]), { ic: "chev" }) : null,
        button("Keep on System", () => jm("app.dismiss", { exe: a.exe }), { appearance: "subtle" })));
  }));
}

function renderNav() {
  if (!$("mark").firstChild) {
    $("mark").append(icon("bars"));
    $("pages").replaceChildren(...PAGES.map(([id, name, ic], i) => h("button", { class: "pgbtn", id: "nav" + id[0].toUpperCase() + id.slice(1), role: "tab", "data-page": id,
      title: `${name} (Ctrl+${i + 1})`, onclick: () => go(id) }, icon(ic), h("span", { text: name }))));
    $("pbRight").replaceChildren(h("button", { class: "pgbtn gear", id: "navSettings", title: "Settings (Ctrl+,)", "aria-label": "Settings", onclick: () => openSettings() }, icon("gear")));
  }
  for (const b of $("pages").children) { const on = b.dataset.page === page; b.classList.toggle("on", on); b.setAttribute("aria-selected", String(on)); }
}
// ---- deck (deck.js) --------------------------------------------------------------------------
let deckUiObj = null;
/** Made on first use: it takes helpers defined further down this file. */
function deckUi() {
  if (!deckUiObj) deckUiObj = deckPage({ h, icon, button, iconButton, dropdown, fswitch, textInput, toast, menu, modal, closeModal, actions, call, jm, pref, askName, confirmBox,
    channels: () => (S ? S.model.channels : []), mixes: () => (S ? mixList() : []), presets: () => (S ? S.presets : []),
    voices: () => VOICE_IDS.map((id, i) => ({ id, name: voiceNames()[i] || id })), outputs: () => (S && S.devices ? S.devices.render || [] : []), active: () => page === "deck",
    lights: () => studioUi().lights(), obs: () => studioUi().obs(), cams: () => studioUi().cams() });
  return deckUiObj;
}
// ---- lights and OBS (studio.js) --------------------------------------------------------------
let studioObj = null;
function studioUi() {
  if (!studioObj) studioObj = studio({ h, icon, button, iconButton, dropdown, fswitch, textInput, toast, modal, closeModal, actions, call, jm, srow, sgroup, askName, confirmBox, pref,
    settingsShowing: (tab) => settingsOpen && settingsTab === tab, rerender: () => renderSettings(), openSettings: (tab) => openSettings(tab),
    leaveSettings: () => { settingsOpen = false; $("modal").classList.remove("settings-win"); },
    changed: () => { if (S) { topSig = ""; renderTop(); if (page === "home") renderHome(); else if (page === "studio") renderStudioPage(); } } });
  return studioObj;
}
let deckSig = "";
function renderDeckPage() {
  // Names and colours the deck page shows come from the mixer; redraw it when they change.
  const sig = JSON.stringify([S.model.channels.map((c) => [c.id, c.name, c.icon, c.kind]), S.presets.map((p) => [p.id, p.name]), mixList().map((m) => [m.id, m.name])]);
  if (boardSig !== "deck") { boardSig = "deck"; deckSig = sig; deckUi().render($("page")); }
  else if (sig !== deckSig) { deckSig = sig; deckUi().refresh(); }
}
function go(p) {
  if (!PAGES.some(([id]) => id === p)) return;
  page = p;
  pref.set("page", p);
  if (p !== "mixer") panel = null;
  boardSig = ""; panelSig = ""; topSig = ""; dockSig = ""; browserSig = "";
  closeAppsPop();
  render();
  $("page").scrollTop = 0;
}
function deviceName(list, id) { const d = (S.devices[list] || []).find((x) => x.id === id); return d ? d.name : ""; }

// ---------------------------------------------------------------------------- top bar
let topSig = "";
function renderTop() {
  const active = S.presets.find((p) => p.id === S.model.activePreset);
  const vt = voiceTarget(), vOn = voiceOn(vt);
  const st = studioObj;
  const lt = st && st.lights(), ob = st && st.obs();
  const lightsSig = lt && lt.enabled ? lt.lights.filter((l) => l.ticked).map((l) => l.power) : [];
  const obsSig = ob ? [ob.enabled, ob.connected, ob.status, ob.scenes, ob.scene, ob.recording, ob.recPaused, ob.streaming, ob.vcam, ob.replay] : null;
  const sig = JSON.stringify([S.presets, S.model.activePreset, S.presetModified, page, panel && panel.kind, browserOpen, S.apps.length, vOn, (S.builtins || []).length, lightsSig, obsSig, S.health && S.health.dropouts, S.model.latency]);
  if (sig === topSig) return;
  topSig = sig;
  const opts = [{ value: "", text: S.presets.length ? "None" : "No presets" }, ...S.presets.map((p) => ({ value: p.id, text: p.name }))];
  $("presets").replaceChildren(...[
    h("span", { class: "lbl", text: "Preset" }),
    dropdown(opts, S.model.activePreset || "", (v) => v && jm("preset.apply", { id: v }), { label: "Preset", cls: "preset-dd" }),
    S.presetModified && active ? h("span", { class: "edited", title: `Changed since ${active.name} was saved` }, h("i"), "Unsaved") : null,
    active ? button("Save", savePreset, { disabled: !S.presetModified, appearance: S.presetModified ? "primary" : "secondary", title: "Save (Ctrl+S)" }) : null,
    button("Save as...", () => askName("Save as new preset", "", "", (name) => jm("preset.save", { name }).then((r) => r.ok && toast(`Saved ${name}`))), { appearance: "subtle" }),
    active ? iconButton("dots", "Rename or delete preset", (e) => presetMenu(e, active)) : null,
  ].filter(Boolean));
  const air = st ? st.onAir() : null;
  $("onair").replaceChildren(...(air ? [air] : []));
  const right = [];
  const lightsBtn = st && st.lightsButton();
  if (lightsBtn) right.push(lightsBtn);
  if (page === "mixer") right.push(h("fluent-toggle-button", { appearance: "subtle", size: "small", class: "appsbtn", pressed: browserOpen ? "" : null, title: "Apps: what's playing and which channel it's on", onclick: () => setBrowser(!browserOpen) },
    icon("apps", "start"), "Apps", h("fluent-counter-badge", { slot: "end", count: S.apps.length, size: "small", appearance: "ghost", "show-zero": "" })));
  const voiceOpen = panel && panel.kind === "voice";
  right.push(h("fluent-toggle-button", { appearance: "subtle", size: "small", class: "voicebtn" + (vOn ? " live" : ""), pressed: voiceOpen ? "" : null,
    title: vOn ? `Voice FX: ${voiceNames()[vOn]} is on${vt ? " (" + vt.name + ")" : ""}` : "Voice FX: fun voices you can switch instantly", onclick: () => { if (page !== "mixer") go("mixer"); togglePanel({ kind: "voice" }); } },
    icon(vOn ? VOICE_ICONS[vOn] || "masks" : "masks", "start"), vOn ? voiceNames()[vOn] : "Voice FX"));
  right.push(h("div", { class: "metrics" }, healthButton(), h("span", { text: (["Low", "Normal", "Safe"][S.model.latency] || "Normal") + " latency" }), h("span", { text: "48 kHz" })));
  right.push(h("button", { class: "micbtn", id: "micBtn", onclick: toggleMic }, icon("mic"), h("span", { class: "mt" })));
  $("topRight").replaceChildren(...right);
  updateMicBtn();
}
/** The big mic button: mutes your mic in every mix at once (nobody hears it, you included). */
function toggleMic() {
  const c = micChannel();
  if (!c) return toast("Add a mic channel first");
  const all = mixList().every((mx) => lv(c, mx.id).mute);
  jm("channel.mute", { id: c.id, mix: "all", mute: !all });
}
function updateMicBtn() {
  const b = $("micBtn");
  if (!b || !S) return;
  const c = micChannel();
  const muted = !!c && mixList().every((mx) => lv(c, mx.id).mute);
  b.classList.toggle("muted", muted);
  b.classList.toggle("none", !c);
  b.setAttribute("aria-pressed", String(muted));
  b.title = !c ? "No mic channel" : muted ? `${c.name} is muted everywhere. Click to unmute.` : `${c.name} is live. Click to mute it everywhere.`;
  b.querySelector(".mt").textContent = !c ? "No mic" : muted ? "Mic muted" : "Mic live";
  b.replaceChild(icon(muted ? "micoff" : "mic"), b.firstChild);
}
function presetMenu(e, p) {
  menu(e, [
    ["edit", "Rename...", () => askName("Rename preset", "", p.name, (name) => jm("preset.rename", { id: p.id, name }))],
    null,
    ["trash", "Delete", () => confirmBox(`Delete ${p.name}?`, "This can't be undone.", "Delete", () => jm("preset.delete", { id: p.id })), "danger"],
  ]);
}

let bannerSig = "";
function renderBanner() {
  const st = S.status;
  let msg = null, action = null, action2 = null;
  if (!S.model.sink) msg = "No device selected for apps to play into.", action = ["Set up", () => openWizard("apps")];
  else if (st.sink === "notDefault") msg = "Windows isn't using the mixer as its default output, so new apps will skip it.", action = ["Make default", () => jm("sink.makeDefault").then((r) => r.ok && toast("Default output changed"))];
  else if (!st.perApp) msg = "Per-app capture needs Windows 11, or Windows 10 build 20348 or newer.";
  else if (st.monitor !== "ok") msg = st.monitor, action = ["Settings", openSettings];
  else if (S.model.setupDone && !S.model.streamDevice && cableInput() && cableInput().id !== S.model.sink && !pref.get("cableOfferDone", false))
    msg = "VB-CABLE is installed. Send the Stream mix to it so OBS, Discord or Zoom can use it as a microphone (CABLE Output).",
    action = ["Use VB-CABLE", () => jm("device.set", { role: "stream", id: cableInput().id }).then((r) => { if (r.ok) { pref.set("cableOfferDone", true); toast("Stream mix goes to VB-CABLE"); } })],
    action2 = ["Not now", () => { pref.set("cableOfferDone", true); bannerSig = ""; renderBanner(); }];
  const sig = msg || "";
  if (sig === bannerSig) return;
  bannerSig = sig;
  const b = $("banner");
  if (!msg) { b.replaceChildren(); b.classList.add("hidden"); return; }
  b.replaceChildren(h("fluent-message-bar", { intent: "warning", layout: "singleline", shape: "square" }, msg,
    action ? h("div", { slot: "actions" }, button(action[0], action[1]), action2 ? button(action2[0], action2[1], { appearance: "subtle" }) : null) : null));
  b.classList.remove("hidden");
}
/** Bottom left: where each mix and the apps are going right now. */
function renderStatus() {
  const st = S.status;
  const seg = (k, v, bad) => h("span", { class: bad ? "bad" : "", title: `${k}: ${v}` }, k ? k + " " : "", h("b", { text: v }));
  $("statusbar").replaceChildren(
    seg("Me", shortDevice(deviceName("render", st.monitorDevice)) || "None", st.monitor !== "ok"),
    seg("Stream", S.model.streamDevice ? shortDevice(deviceName("render", S.model.streamDevice)) || "Disconnected" : "Off", st.stream !== "ok" && st.stream !== "off"),
    seg("Apps into", shortDevice(deviceName("render", S.model.sink)) || "Not set", st.sink !== "ok"));
}

// ---- dropout monitor (status bar) -----------------------------------------------------------------
function healthButton() {
  const n = (S.health && S.health.dropouts) || 0;
  return h("button", { class: "health" + (n ? " bad" : ""), onclick: openHealth, title: "Audio dropouts" },
    h("i", { class: "hdot" }), n ? `${n} dropout${n === 1 ? "" : "s"}` : "No dropouts");
}
const HEALTH_TIPS = {
  output: "Set Latency to Safe in Settings, Audio.",
  effects: "Bypass that channel's effects one at a time to find the heavy one.",
  input: "Plug the mic into a USB port on the PC itself, not a hub.",
};
function openHealth() {
  const hl = S.health || { dropouts: 0, events: [] };
  const kinds = [...new Set(hl.events.map((e) => e.kind))];
  modal(h("h2", { text: "Audio dropouts" }),
    hl.dropouts ? null : h("p", { class: "lead", text: "None since Jimmy Mixer started." }),
    hl.events.length ? h("ol", { class: "hlist" }, ...hl.events.map((e) => h("li", {}, h("span", { class: "ht", text: e.time }), h("span", { class: "hk " + e.kind, text: { output: "Output", effects: "Effects", input: "Input" }[e.kind] || "Audio" }), h("span", { text: e.text })))) : null,
    ...kinds.map((k) => HEALTH_TIPS[k] ? h("div", { class: "htip" }, h("b", { text: { output: "Output ran dry", effects: "Effects were late", input: "Input ran dry" }[k] }), h("p", { text: HEALTH_TIPS[k] })) : null),
    actions(button("Clear", () => jm("health.clear").then(() => closeModal()), { appearance: "secondary", disabled: !hl.dropouts }), button("Close", closeModal, { appearance: "primary" })));
}

// ---------------------------------------------------------------------------- mixer
const appCount = (c) => (c.kind === "apps" || c.kind === "system" ? S.apps.filter((a) => a.channel === c.id).length : 0);
function mixerSignature() {
  const m = S.model;
  return JSON.stringify([page, page === "mixer" ? [focusMix().id, selected() && selected().id] : 0, [...links], m.monitorDevice, m.streamDevice, m.monitorAlt, (m.mixes || []).map((x) => [x.id, x.name, x.icon, x.outputs]), S.status.outputs, S.status.monitorDevice, S.status.monitor, S.status.stream,
    m.channels.map((c) => [c.id, c.name, c.kind, c.color, c.icon, c.device, c.status, c.plugins.map((p) => [p.uid, p.bypass, !!p.error]), !!c.fxCrashed, appCount(c), channelSub(c), voiceOn(c)]), iconsVersion,
    S.devices.render.map((d) => d.id + d.name), appsPop && appsPop.id]);
}
function renderMixer() {
  const sig = mixerSignature();
  if (sig !== boardSig) {
    boardSig = sig;
    for (const k of [...faders.keys()]) if (!k.startsWith("ins:")) faders.delete(k);
    $("page").replaceChildren(page === "routing" ? routingView() : mixerView());
  }
  syncLevels();
}
/** Moves every fader, mute button and mix chip on screen to the engine's levels (no rebuilds, so drags survive). */
function syncLevels() {
  for (const [key, f] of faders) { if (!f.el.isConnected) { faders.delete(key); continue; } const v = levelOf(key); if (v) f.set(v.db); }
  for (const b of document.querySelectorAll("[data-mute]")) { const v = levelOf(b.dataset.mute); if (v) setMuteBtn(b, v.mute); }
  for (const el of document.querySelectorAll("[data-cell]")) { const v = levelOf(el.dataset.cell); if (v) el.classList.toggle("off", v.mute); }
  for (const b of document.querySelectorAll("[data-in]")) { const v = levelOf(b.dataset.in); if (v) { b.classList.toggle("in", !v.mute); b.setAttribute("aria-pressed", String(!v.mute)); } }
  for (const b of document.querySelectorAll("[data-muteall]")) { const c = S.model.channels.find((x) => x.id === b.dataset.muteall); if (c) setMuteBtn(b, mixList().every((mx) => lv(c, mx.id).mute)); }
  for (const el of document.querySelectorAll("[data-mix]")) el.classList.toggle("off", masterLv(el.dataset.mix).mute);
}
function outputLabel(mx) {
  if (mx.id === "monitor") return { text: deviceName("render", S.status.monitorDevice) || "No output", bad: S.status.monitor !== "ok" };
  if (!S.model.streamDevice) return { text: "Not routed", bad: false };
  return { text: deviceName("render", S.model.streamDevice) || "Disconnected", bad: S.status.stream !== "ok" };
}
function outputMenu(e, mx, d) {
  const role = mx.idx === 0 ? "monitor" : mx.idx === 1 ? "stream" : null;
  if (d && !d.main && !d.empty) { // an extra device: swap it or take it off this mix
    menu(e, [{ header: d.text }, ["trash", `Stop playing ${mx.name} here`, () => jm("output.remove", { mix: mx.id, id: d.id }), "danger"]]);
    return;
  }
  if (!role) { addOutputMenu(e, mx); return; }
  const cur = role === "monitor" ? S.model.monitorDevice : S.model.streamDevice;
  const items = [[null, role === "monitor" ? "Windows default" : "None", () => jm("device.set", { role, id: "" }), cur === "" ? "cur" : ""]];
  for (const dv of S.devices.render) if (dv.id !== S.model.sink) items.push([null, dv.name, () => jm("device.set", { role, id: dv.id }), dv.id === cur ? "cur" : ""]);
  menu(e, [{ header: `${mx.name} plays on` }, ...items]);
}
function outputButton(mx) {
  const out = outputLabel(mx);
  return h("button", { class: "dev" + (out.bad ? " bad" : ""), title: `${mx.name} output: ${out.text}`, onclick: (e) => outputMenu(e, mx) }, h("span", { text: out.text }), icon("chev"));
}
function acceptApps(el, c) {
  if (c.kind !== "apps" && c.kind !== "system") return;
  el.addEventListener("dragover", (e) => { if (e.dataTransfer.types.includes("text/x-jm-app")) { e.preventDefault(); el.classList.add("drop"); } });
  el.addEventListener("dragleave", () => el.classList.remove("drop"));
  el.addEventListener("drop", (e) => {
    el.classList.remove("drop");
    const exe = e.dataTransfer.getData("text/x-jm-app");
    if (exe) { e.preventDefault(); jm("app.assign", { exe, channel: c.id }); }
  });
}
function channelBadge(c) {
  if ((c.kind === "input" || c.kind === "loopback") && c.status !== "ok") return h("span", { class: "warn", title: c.status }, icon("alert"));
  if (c.kind !== "apps" && c.kind !== "system") return null;
  const n = appCount(c);
  return h("button", { class: "count", title: `${n} app${n === 1 ? "" : "s"} playing here`, "aria-label": `${n} apps. Show apps.`, onclick: (e) => openAppsPop(e, c) }, String(n));
}

/** Routing: every channel in every mix, one grid. Rows are channels, columns are mixes. */
function routingView() {
  const table = h("div", { class: "table", style: { "--n": String(mixList().length) } });
  const head = h("div", { class: "tr thead" },
    h("div", { class: "th first" }, h("div", { class: "th-top" }, h("span", { class: "dim", text: `${S.model.channels.length} channels` }), h("span", { class: "grow" }),
      button("Add channel", openAddChannel, { appearance: "subtle", ic: "plus" }))));
  for (const mx of mixList()) {
    const L = masterLv(mx.id);
    const f = makeFader({ key: "master:" + mx.id, label: `${mx.name} output level`, horizontal: true, variant: "track", onSet: (db) => call({ cmd: "master.level", mix: mx.id, db }) });
    head.append(h("div", { class: "th" + (L.mute ? " off" : ""), "data-mix": mx.id, style: { "--mx": mixColor(mx) } },
      h("div", { class: "th-top" }, h("i", { class: "msw" }), h("span", { class: "name", text: mx.name }), h("span", { class: "grow" }), outputButton(mx)),
      h("div", { class: "ctl" }, muteButton("master:" + mx.id, `Mute ${mx.name} output`, () => jm("master.mute", { mix: mx.id }), L.mute), f.el, f.readout)));
  }
  table.append(head);
  S.model.channels.forEach((c, index) => {
    const nm = h("span", { class: "nm", text: c.name, title: "Click for channel settings, double-click to rename" });
    let clickTimer = 0;
    nm.addEventListener("click", () => { clearTimeout(clickTimer); clickTimer = setTimeout(() => { selId = c.id; pref.set("selCh", c.id); go("mixer"); }, 230); });
    nm.addEventListener("dblclick", () => { clearTimeout(clickTimer); inlineRename(nm, c.name, (v) => jm("channel.update", { id: c.id, name: v })); });
    const grip = h("button", { class: "grip", draggable: "true", title: "Drag to reorder", "aria-label": `Reorder ${c.name}` }, icon("grip"));
    const row = h("div", { class: "tr ch", "data-ch": c.id, style: { "--ch": c.color } },
      h("div", { class: "in" },
        grip, h("i", { class: "dot" }), h("span", { class: "ico" }, icon(c.icon)), nm, channelBadge(c), h("span", { class: "grow" }),
        h("div", { class: "tools" },
          h("button", { class: "fxbtn" + (c.plugins.some((p) => !p.bypass) ? " live" : ""), title: "Effects", "aria-label": `Effects for ${c.name}`, onclick: () => { selId = c.id; pref.set("selCh", c.id); go("mixer"); togglePanel({ kind: "fx", id: c.id }, true); } }, "FX", c.plugins.length ? h("span", { class: "n", text: String(c.plugins.filter((p) => !p.bypass).length) }) : null),
          iconButton("link", links.has(c.id) ? "Unlink Monitor and Stream" : "Link Monitor and Stream", () => toggleLink(c.id), { pressed: links.has(c.id) }),
          iconButton("dots", `${c.name} options`, (e) => channelMenu(e, c)))));
    acceptApps(row, c);
    grip.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-ch", c.id); e.dataTransfer.effectAllowed = "move"; row.classList.add("dragging"); });
    grip.addEventListener("dragend", () => row.classList.remove("dragging"));
    row.addEventListener("dragover", (e) => { if (e.dataTransfer.types.includes("text/x-jm-ch")) { e.preventDefault(); row.classList.add("rowdrop"); } });
    row.addEventListener("dragleave", () => row.classList.remove("rowdrop"));
    row.addEventListener("drop", (e) => {
      row.classList.remove("rowdrop");
      const id = e.dataTransfer.getData("text/x-jm-ch");
      if (!id || id === c.id) return;
      e.preventDefault();
      const from = S.model.channels.findIndex((x) => x.id === id);
      jm("channel.move", { id, index: from < index ? index - 1 : index });
    });
    for (const mx of mixList()) {
      const f = makeFader({ key: c.id + ":" + mx.id, label: `${c.name}, ${mx.name} level`, horizontal: true, variant: "track", onSet: (db, prev) => channelLevel(c, mx.id, db, prev) });
      row.append(h("div", { class: "mx" + (lv(c, mx.id).mute ? " off" : ""), "data-cell": c.id + ":" + mx.id },
        muteButton(c.id + ":" + mx.id, `Mute ${c.name} in ${mx.name}`, () => jm("channel.mute", { id: c.id, mix: mx.id }), lv(c, mx.id).mute), f.el, f.readout));
    }
    table.append(row);
  });
  return table;
}

/** What's on a channel, in a few words: its apps, or its device. */
function channelSub(c) {
  if (c.kind === "apps" || c.kind === "system") {
    const names = S.apps.filter((a) => a.channel === c.id && a.active).map((a) => a.name);
    if (names.length) return names.length > 2 ? `${names.slice(0, 2).join(", ")} +${names.length - 2}` : names.join(", ");
    return c.kind === "system" ? "Everything else" : "";
  }
  if (c.status !== "ok") return c.status;
  return shortDevice(deviceName(c.kind === "input" ? "capture" : "render", c.device)) || "No device";
}
/** "Microphone (2- RODECaster Duo Main Multitrack)" -> "RODECaster Duo Main Multitrack": the part that says which device. */
function shortDevice(name) {
  if (!name) return "";
  const m = /^(.*?)\s*\((.+)\)\s*$/.exec(name);
  return (m ? m[2] : name).replace(/^\d+-\s*/, "").trim();
}
// ---------------------------------------------------------------------------- Mixer page
// One fader and one mute per channel. The tabs pick which mix they control; the chips under each strip show
// (and change) which mixes the channel is in. The focused mix's own output sits at the right end.
function mixerView() {
  const mxs = mixList(), fm = focusMix(), cur = selected();
  const tabs = h("div", { class: "mixtabs", role: "tablist", "aria-label": "Which mix the faders control" },
    ...mxs.map((mx) => h("button", { class: "mixtab" + (mx.id === fm.id ? " on" : "") + (masterLv(mx.id).mute ? " off" : ""), role: "tab", "aria-selected": String(mx.id === fm.id), "data-mix": mx.id,
      style: { "--mx": mixColor(mx) }, title: `${mx.idx === 0 ? "Me: what you hear" : mx.idx === 1 ? "Stream: what OBS, Discord or Zoom get" : mx.name + " mix"}\nRight-click for options`,
      onclick: () => setFocus(mx.id), oncontextmenu: (e) => { e.preventDefault(); mixMenu(e, mx); } }, h("i", { class: "sw" }), mx.name)),
    mxs.length < 5 ? h("button", { class: "mixtab add", title: "Add a mix", onclick: addMixDialog }, icon("plus"), "Mix") : null);
  const head = h("div", { class: "mhd" }, h("span", { class: "mhd-l", text: "Faders control" }), tabs, h("span", { class: "grow" }),
    h("span", { class: "mhd-hint", text: "Chips under a channel: the mixes it's in" }),
    button("Add channel", openAddChannel, { appearance: "subtle", ic: "plus" }));
  const strips = h("div", { class: "mstrips" });
  for (const c of S.model.channels) strips.append(stripEl(c, fm, mxs, cur && cur.id === c.id));
  const add = h("button", { class: "madd", onclick: openAddChannel, title: "Add a channel" }, icon("plus"), h("span", { text: "Add channel" }));
  add.addEventListener("dragover", (e) => { if (e.dataTransfer.types.includes("text/x-jm-ch")) { e.preventDefault(); add.classList.add("dropl"); } });
  add.addEventListener("dragleave", () => add.classList.remove("dropl"));
  add.addEventListener("drop", (e) => { add.classList.remove("dropl"); const id = e.dataTransfer.getData("text/x-jm-ch"); if (id) { e.preventDefault(); moveChannel(id, S.model.channels.length); } });
  strips.append(add);
  return h("div", { class: "mixer", style: { "--mx": mixColor(fm) } }, head, h("div", { class: "mboard" }, strips, masterStrip(fm)));
}
function stripEl(c, fm, mxs, sel) {
  const key = c.id + ":" + fm.id, L = lv(c, fm.id);
  const fxOn = c.plugins.filter((p) => !p.bypass).length, fxErr = c.fxCrashed || c.plugins.some((p) => p.error);
  const hasApps = c.kind === "apps" || c.kind === "system";
  const sub = channelSub(c);
  const playing = S.apps.filter((a) => a.channel === c.id && a.active);
  const f = makeFader({ key, label: `${c.name} in ${fm.name}`, scale: true, onSet: (db, prev) => channelLevel(c, fm.id, db, prev) });
  f.set(L.db);
  const head = h("div", { class: "mhead", draggable: "true", title: `${c.name}\nClick to select. Drag to move it. Alt+Left or Alt+Right moves it too.` },
    h("button", { class: "mname", onclick: () => selectChannel(c) }, icon(c.icon), h("span", { text: c.name })),
    hasApps
      ? h("button", { class: "mapps", "aria-haspopup": "dialog", "aria-expanded": String(!!(appsPop && appsPop.id === c.id)), title: playing.length ? `Playing: ${playing.map((a) => a.name).join(", ")}\nClick for all apps on ${c.name}` : `Apps on ${c.name}`, "aria-label": `Show the apps in ${c.name}`, onclick: (e) => openAppsPop(e, c) },
          ...playing.slice(0, 2).map((a) => appIcon(a.exe)), h("span", { text: sub || "No apps" }))
      : voiceOn(c)
        ? h("button", { class: "vbadge", title: `Voice FX: ${voiceNames()[voiceOn(c)]}`, onclick: () => { voiceChannel = c.id; selectChannel(c, "voice"); } }, icon(VOICE_ICONS[voiceOn(c)] || "masks"), h("span", { text: voiceNames()[voiceOn(c)] }))
        : h("small", { class: "msub" + (c.status !== "ok" && (c.kind === "input" || c.kind === "loopback") ? " bad" : ""), text: sub, title: c.status !== "ok" ? c.status : deviceName(c.kind === "input" ? "capture" : "render", c.device) || "" }));
  const fx = h("button", { class: "mfx" + (fxOn ? " on" : "") + (fxErr ? " err" : ""), title: fxErr ? "Effects stopped: click to reload" : c.plugins.length ? `${fxOn} of ${c.plugins.length} effects on` : "Add effects", "aria-label": `Effects for ${c.name}`,
    onclick: () => selectChannel(c, "fx") }, fxErr ? "Stopped" : c.plugins.length ? `${fxOn} effect${fxOn === 1 ? "" : "s"}` : "No effects");
  const chips = h("div", { class: "mchips", role: "group", "aria-label": `Mixes ${c.name} is in` }, ...mxs.map((mx) => {
    const inMix = !lv(c, mx.id).mute;
    return h("button", { class: "mchip" + (inMix ? " in" : "") + (mx.id === fm.id ? " cur" : ""), "data-in": c.id + ":" + mx.id, "aria-pressed": String(inMix), style: { "--mx": mixColor(mx) },
      title: `${mx.name}: click to ${inMix ? "take " + c.name + " out of" : "put " + c.name + " in"} this mix`, "aria-label": `${c.name} in ${mx.name}`, onclick: () => jm("channel.mute", { id: c.id, mix: mx.id }) }, mx.name.slice(0, 2));
  }));
  const strip = h("div", { class: "mstrip" + (sel ? " sel" : ""), "data-ch": c.id, style: { "--ch": c.color } },
    h("i", { class: "mbar" }), head, fx,
    h("div", { class: "mbody" + (L.mute ? " off" : ""), "data-cell": key }, f.el),
    f.readout,
    h("div", { class: "mbtns" }, muteButton(key, `Mute ${c.name} in ${fm.name}`, () => jm("channel.mute", { id: c.id, mix: fm.id }), L.mute),
      iconButton(links.has(c.id) ? "link" : "dots", links.has(c.id) ? `${c.name}: faders linked across mixes. More options` : `${c.name} options`, (e) => channelMenu(e, c), { pressed: links.has(c.id) || undefined })),
    chips);
  strip.addEventListener("pointerdown", (e) => { if (!sel && !e.target.closest("button, .vf, .val, input")) selectChannel(c); });
  acceptApps(strip, c);
  dragChannel(strip, head, c);
  return strip;
}
/** The focused mix's own output: where it plays, its level, its mute. */
function masterStrip(mx) {
  const L = masterLv(mx.id), key = "master:" + mx.id;
  const f = makeFader({ key, label: `${mx.name} output level`, scale: true, onSet: (db) => call({ cmd: "master.level", mix: mx.id, db }) });
  f.set(L.db);
  const devs = mixDevices(mx);
  return h("div", { class: "mmaster" + (L.mute ? " off" : ""), "data-mix": mx.id, style: { "--mx": mixColor(mx) }, role: "group", "aria-label": `${mx.name} output` },
    h("i", { class: "mbar" }),
    h("div", { class: "mm-h" }, icon(mx.icon || "broadcast"), h("b", { text: `${mx.name} out` }), h("span", { class: "grow" }), iconButton("dots", `${mx.name} options`, (e) => mixMenu(e, mx))),
    h("div", { class: "mdevs" }, ...devs.map((d) => h("button", { class: "dev" + (d.bad ? " bad" : ""), title: d.title, onclick: (e) => outputMenu(e, mx, d) }, h("span", { text: shortDevice(d.text) || d.text }), icon("chev"))),
      devs.length < 4 ? h("button", { class: "devadd", title: `Also play ${mx.name} on another device`, onclick: (e) => addOutputMenu(e, mx) }, icon("plus"), "Add output") : null),
    h("div", { class: "mbody", "data-cell": key }, f.el),
    f.readout,
    h("div", { class: "mbtns" }, muteButton(key, `Mute ${mx.name} output`, () => jm("master.mute", { mix: mx.id }), L.mute)),
    h("div", { class: "mm-band", text: `${mx.name} mix` }));
}
/** Puts a channel before position `before` (0 = first, channels.length = last). */
function moveChannel(id, before) {
  const from = S.model.channels.findIndex((x) => x.id === id);
  if (from < 0) return;
  const index = from < before ? before - 1 : before;
  if (index !== from) jm("channel.move", { id, index });
}
/** Drag a strip by its header to move it; the line shows where it lands. Alt+Left/Right does the same. */
function dragChannel(strip, head, c) {
  head.addEventListener("dragstart", (e) => {
    if (e.target.closest && e.target.closest(".lf")) return e.preventDefault();
    closeAppsPop();
    e.dataTransfer.setData("text/x-jm-ch", c.id);
    e.dataTransfer.effectAllowed = "move";
    try { e.dataTransfer.setDragImage(strip, 40, 30); } catch { /* fine without it */ }
    requestAnimationFrame(() => { strip.classList.add("dragging"); document.body.classList.add("chdrag"); });
  });
  head.addEventListener("dragend", () => { strip.classList.remove("dragging"); document.body.classList.remove("chdrag"); document.querySelectorAll(".dropl, .dropr").forEach((x) => x.classList.remove("dropl", "dropr")); });
  const side = (e) => { const r = strip.getBoundingClientRect(); return e.clientX > r.left + r.width / 2; };
  strip.addEventListener("dragover", (e) => {
    if (!e.dataTransfer.types.includes("text/x-jm-ch")) return;
    e.preventDefault();
    const right = side(e);
    strip.classList.toggle("dropr", right);
    strip.classList.toggle("dropl", !right);
  });
  strip.addEventListener("dragleave", (e) => { if (!strip.contains(e.relatedTarget)) strip.classList.remove("dropl", "dropr"); });
  strip.addEventListener("drop", (e) => {
    const id = e.dataTransfer.getData("text/x-jm-ch");
    strip.classList.remove("dropl", "dropr");
    if (!id) return;
    e.preventDefault();
    const i = S.model.channels.findIndex((x) => x.id === c.id);
    if (id !== c.id) moveChannel(id, side(e) ? i + 1 : i);
  });
  strip.addEventListener("keydown", (e) => {
    if (!e.altKey || (e.key !== "ArrowLeft" && e.key !== "ArrowRight")) return;
    e.preventDefault();
    const i = S.model.channels.findIndex((x) => x.id === c.id);
    const to = e.key === "ArrowLeft" ? i - 1 : i + 1;
    if (to < 0 || to >= S.model.channels.length) return;
    jm("channel.move", { id: c.id, index: to }).then(() => setTimeout(() => { const n = document.querySelector(`.mstrip[data-ch="${c.id}"] .mname`); if (n) n.focus(); }, 60));
  });
}

// ---- apps pop-out: the apps on one channel, playing first ---------------------------------------
let appsPop = null; // { id, anchor, el, sig }
function openAppsPop(e, c) {
  e.stopPropagation();
  if (appsPop && appsPop.id === c.id) return closeAppsPop();
  closeAppsPop();
  closeMenu();
  appsPop = { id: c.id, anchor: e.currentTarget, el: h("div", { class: "apop", role: "dialog", "aria-label": `Apps in ${c.name}` }), sig: "" };
  document.body.append(appsPop.el);
  appsPop.anchor.setAttribute("aria-expanded", "true");
  drawAppsPop();
  const first = appsPop.el.querySelector("button");
  if (first) first.focus();
}
function closeAppsPop() {
  if (!appsPop) return;
  const a = appsPop.anchor;
  if (a && a.setAttribute) a.setAttribute("aria-expanded", "false");
  appsPop.el.remove();
  appsPop = null;
  if (a && a.isConnected) a.focus();
}
function drawAppsPop() {
  if (!appsPop) return;
  const c = S.model.channels.find((x) => x.id === appsPop.id);
  if (!c) return closeAppsPop();
  const targets = S.model.channels.filter((x) => (x.kind === "apps" || x.kind === "system") && x.id !== c.id);
  const sys = S.model.channels.find((x) => x.kind === "system");
  const playing = S.apps.filter((a) => a.channel === c.id).sort((a, b) => Number(b.active) - Number(a.active) || a.name.localeCompare(b.name));
  const idle = c.kind === "apps" ? (c.apps || []).filter((exe) => !S.apps.some((a) => a.exe === exe)).sort() : [];
  const sig = JSON.stringify([c.id, c.name, c.color, c.icon, playing, idle, targets.map((x) => [x.id, x.name]), iconsVersion]);
  if (sig === appsPop.sig) return placeAppsPop();
  appsPop.sig = sig;
  const row = (exe, name, active, running) => {
    const move = (e) => menu(e, [{ header: `Move ${name} to` }, ...targets.map((t) => [t.icon, t.name, () => jm("app.assign", { exe, channel: t.id })])]);
    const r = h("div", { class: "aprow" + (running ? "" : " idle"), draggable: "true", title: `${exe}. Drag onto another channel to move it.` },
      h("span", { class: "apic" }, appIcon(exe, "aico big") || icon("app")),
      h("div", { class: "apnm" }, h("b", { text: name }), h("small", {}, active ? h("span", { class: "apbars", "aria-hidden": "true" }, h("i"), h("i"), h("i")) : null, active ? "Playing now" : running ? "Quiet" : "Not running")),
      h("div", { class: "apact" },
        targets.length ? iconButton("move", `Move ${name} to another channel`, move) : null,
        c.kind === "apps" && sys ? iconButton("x", `Take ${name} off ${c.name}. It plays on ${sys.name} instead.`, () => jm("app.assign", { exe, channel: sys.id })) : null));
    r.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-app", exe); e.dataTransfer.effectAllowed = "move"; });
    return r;
  };
  const list = [];
  if (playing.length) list.push(h("div", { class: "apsec", text: `Running (${playing.length})` }), ...playing.map((a) => row(a.exe, a.name, a.active, true)));
  if (idle.length) list.push(h("div", { class: "apsec", text: `Not running (${idle.length})` }), ...idle.map((exe) => row(exe, exe.replace(/\.exe$/i, ""), false, false)));
  if (!list.length) list.push(h("div", { class: "apempty" }, icon("apps"), h("b", { text: "No apps here yet" }),
    h("span", { text: c.kind === "system" ? "Apps you haven't sent to a channel play here." : "Drag one here from Manage apps, or move one from another channel." })));
  appsPop.el.replaceChildren(
    h("div", { class: "aphead", style: { "--ch": c.color } }, h("span", { class: "mtile" }, icon(c.icon)),
      h("div", { class: "aptitle" }, h("b", { text: c.name }), h("small", { text: c.kind === "system" ? "Apps without a channel of their own" : `${playing.filter((a) => a.active).length} playing, ${playing.length + idle.length} in all` })),
      iconButton("x", "Close", closeAppsPop)),
    h("div", { class: "aplist" }, ...list),
    h("div", { class: "apfoot" }, button("Manage apps", () => { closeAppsPop(); openApps(); }, { appearance: "subtle", ic: "apps" })));
  placeAppsPop();
}
function placeAppsPop() {
  if (!appsPop) return;
  const a = appsPop.anchor && appsPop.anchor.isConnected ? appsPop.anchor : document.querySelector(`.mstrip[data-ch="${appsPop.id}"] .mapps`);
  if (a) appsPop.anchor = a;
  const r = a ? a.getBoundingClientRect() : { left: 80, bottom: 80, top: 80 };
  const m = appsPop.el.getBoundingClientRect();
  let y = r.bottom + 6;
  if (y + m.height > innerHeight - 8) y = Math.max(8, r.top - m.height - 6);
  appsPop.el.style.left = Math.max(8, Math.min(r.left - 8, innerWidth - m.width - 8)) + "px";
  appsPop.el.style.top = y + "px";
}
document.addEventListener("mousedown", (e) => { if (appsPop && !appsPop.el.contains(e.target) && !(openMenuEl && openMenuEl.contains(e.target)) && !(e.target.closest && e.target.closest(".mapps"))) closeAppsPop(); });
document.addEventListener("keydown", (e) => { if (e.key === "Escape" && appsPop && !openMenuEl) { e.stopPropagation(); closeAppsPop(); } }, true);
addEventListener("resize", () => placeAppsPop());

/** The devices a mix plays on, for its output card. */
function mixDevices(mx) {
  const outs = (S.status.outputs || []);
  const status = (id) => { const o = outs.find((x) => x.mix === mx.id && x.id === id); return o ? o.status : "ok"; };
  const list = [];
  if (mx.idx === 0) list.push({ id: S.model.monitorDevice || "", main: true, text: deviceName("render", S.status.monitorDevice) || "No output", bad: S.status.monitor !== "ok", title: S.status.monitor !== "ok" ? S.status.monitor : "Me plays here" });
  if (mx.idx === 1) list.push({ id: S.model.streamDevice || "", main: true, text: S.model.streamDevice ? deviceName("render", S.model.streamDevice) || "Disconnected" : "Not routed", bad: S.status.stream !== "ok" && S.status.stream !== "off", title: S.status.stream !== "ok" && S.status.stream !== "off" ? S.status.stream : "Stream plays here" });
  for (const id of mx.outputs || []) {
    const st = status(id);
    list.push({ id, main: false, text: deviceName("render", id) || "Disconnected", bad: st !== "ok", title: st !== "ok" ? st : `${mx.name} also plays here` });
  }
  if (mx.idx >= 2 && !list.length) list.push({ id: "", main: false, empty: true, text: "Pick a device", bad: false, title: "Where this mix plays" });
  return list;
}
/** Devices free to take another mix: not the app output, not already playing something. */
function freeDevices() {
  const used = new Set([S.model.sink, S.status.monitorDevice, S.model.monitorDevice, S.model.streamDevice, ...mixList().flatMap((m) => m.outputs || [])].filter(Boolean));
  return S.devices.render.filter((d) => !used.has(d.id));
}
function addOutputMenu(e, mx) {
  const free = freeDevices();
  menu(e, [{ header: `Also play ${mx.name} on` }, ...(free.length ? free.map((d) => [null, d.name, () => jm("output.add", { mix: mx.id, id: d.id })]) : [[null, "No free devices", null]])]);
}
function addMixDialog() {
  const name = textInput({ placeholder: "Chat, VOD, Recording...", label: "Name", maxlength: 32, onenter: () => submit() });
  let ic = "chat";
  const icons = h("div", { class: "icons" });
  const drawIcons = () => icons.replaceChildren(...["chat", "video", "broadcast", "headphones", "speaker", "game", "music"].map((n) => h("button", { class: n === ic ? "on" : "", title: n, "aria-label": n, onclick: () => { ic = n; drawIcons(); } }, icon(n))));
  drawIcons();
  const submit = async () => {
    const r = await jm("mix.add", { name: String(name.value || "").trim(), icon: ic });
    if (r.ok) { closeModal(); toast("Mix added. Pick where it plays on its output strip, at the right of the Mixer."); }
  };
  modal(h("h2", { text: "Add a mix" }),
    field("Name", "", name), field("Icon", "", icons),
    actions(button("Cancel", closeModal), button("Add mix", submit, { appearance: "primary" })));
  setTimeout(() => name.focus(), 50);
}
function mixMenu(e, mx) {
  const items = [];
  if (mx.idx === 0) {
    const alt = S.model.monitorAlt;
    items.push({ header: "Output switch (Stream Deck: monitor.switch)" });
    items.push(["refresh", alt ? `Switch to ${deviceName("render", alt) || "other device"}` : "Switch to...", alt ? () => jm("monitor.switch") : null]);
    items.push(["headphones", alt ? "Change the other device..." : "Pick the other device...", (ev) => menu(e, [{ header: "Switch Me between this and" }, ...freeDevices().map((d) => [null, d.name, () => jm("device.set", { role: "monitorAlt", id: d.id }), d.id === alt ? "cur" : ""])])]);
  }
  if (mx.idx >= 2) {
    items.push(["edit", "Rename...", () => askName(`Rename ${mx.name}`, "", mx.name, (n) => jm("mix.rename", { mix: mx.id, name: n }))]);
    items.push(null, ["trash", "Remove mix", () => confirmBox(`Remove ${mx.name}?`, "Its levels are forgotten. Its devices stop playing.", "Remove", () => jm("mix.remove", { mix: mx.id })), "danger"]);
  }
  if (!items.length) items.push([null, "Nothing to change here", null]);
  menu(e, items);
}

function inlineRename(el, current, save) {
  el.contentEditable = "true";
  el.focus();
  document.getSelection().selectAllChildren(el);
  const finish = (keep) => {
    if (el.contentEditable !== "true") return;
    el.contentEditable = "false";
    const v = el.textContent.trim();
    if (keep && v && v !== current) save(v); else el.textContent = current;
  };
  el.onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); finish(true); } if (e.key === "Escape") { e.stopPropagation(); finish(false); } };
  el.onblur = () => finish(true);
}
function channelMenu(e, c) {
  const i = S.model.channels.findIndex((x) => x.id === c.id);
  const allMuted = mixList().every((mx) => lv(c, mx.id).mute);
  menu(e, [
    ["bars", "Channel settings", () => selectChannel(c, null)],
    ["edit", "Edit name, color, icon...", () => openEditChannel(c)],
    ["fx", "Effects", () => selectChannel(c, "fx")],
    ["wand", "Voice assistant", c.kind === "input" ? () => openVoice(c.id) : null], // (a null action hides the item; a null item is a divider)
    c.kind === "apps" || c.kind === "system" ? ["apps", "Apps on this channel", () => openAppsPop({ stopPropagation() {}, currentTarget: document.querySelector(`.mstrip[data-ch="${c.id}"] .mapps, .tr.ch[data-ch="${c.id}"] .count`) || e.currentTarget }, c)] : null,
    null,
    [allMuted ? "speaker" : "muted", allMuted ? "Unmute everywhere" : "Mute in every mix", () => jm("channel.mute", { id: c.id, mix: "all", mute: !allMuted })],
    ["link", links.has(c.id) ? "Unlink faders" : "Link faders (one move changes every mix)", () => toggleLink(c.id)],
    null,
    ["chevl", "Move left", i > 0 ? () => jm("channel.move", { id: c.id, index: i - 1 }) : null],
    ["chevr", "Move right", i < S.model.channels.length - 1 ? () => jm("channel.move", { id: c.id, index: i + 1 }) : null],
    null,
    c.kind === "system" ? null : ["trash", "Remove", () => confirmBox(`Remove ${c.name}?`, c.kind === "apps" ? "Its apps move to System." : "", "Remove", () => jm("channel.remove", { id: c.id })), "danger"],
  ]);
}

// ============================================================================ side panel (effects or apps)
function togglePanel(p, forceOpen) {
  if (p.kind === "channel") p = null;
  const same = panel && p && panel.kind === p.kind && panel.id === p.id;
  if (p && p.id) { selId = p.id; pref.set("selCh", p.id); }
  panel = same && !forceOpen ? null : p;
  insertAt = null;
  picking = false;
  boardSig = ""; panelSig = ""; topSig = ""; dockSig = "";
  render();
}
function openApps() { if (page !== "mixer") go("mixer"); togglePanel({ kind: "apps" }, true); }
function closePanel() { panel = null; insertAt = null; picking = false; boardSig = ""; panelSig = ""; topSig = ""; dockSig = ""; render(); }
/** The inspector (right): the selected channel, its effects, Voice FX or the apps list. Mixer page only. */
function renderPanel() {
  const box = $("inspector");
  const c = selected();
  if (page !== "mixer" || !c) { box.classList.add("hidden"); box.classList.remove("wide"); panelSig = ""; watchFx(""); return; }
  box.classList.remove("hidden");
  if (panel && panel.kind === "fx" && panel.id !== c.id) panel = { kind: "fx", id: c.id };
  if (!panel) renderChannelPanel(box, c);
  else if (panel.kind === "apps") renderAppsPanel(box);
  else if (panel.kind === "voice") renderVoicePanel(box);
  else renderFxPanel(box);
  const ch = panel && panel.kind === "fx" ? c : null;
  box.classList.toggle("wide", !!(ch && fxOpen && ch.plugins.some((p) => p.uid === fxOpen && p.builtin)));
  watchFx(ch ? ch.id : "");
}
/** Channel | Effects tabs at the top of the inspector. */
function inspTabs(c, on) {
  const n = c.plugins.filter((p) => !p.bypass).length;
  const tab = (id, label, fn) => h("button", { class: "itab" + (on === id ? " on" : ""), role: "tab", "aria-selected": String(on === id), onclick: fn }, label);
  return h("div", { class: "itabs", role: "tablist", "aria-label": `${c.name}` },
    tab("channel", "Channel", () => { if (on !== "channel") closePanel(); }),
    tab("fx", c.plugins.length ? `Effects (${n})` : "Effects", () => { if (on !== "fx") togglePanel({ kind: "fx", id: c.id }, true); }));
}
/** Re-render without losing focus in a search box. */
function keepFocus(box, fn) {
  const a = document.activeElement;
  const key = a && a.getAttribute && box.contains(a) ? a.getAttribute("data-k") : null;
  fn();
  if (key) { const n = box.querySelector(`[data-k="${key}"]`); if (n) n.focus(); }
}

// ---- Voice FX ----------------------------------------------------------------------------------
function renderVoicePanel(box) {
  const c = voiceTarget();
  const names = voiceNames();
  const on = voiceOn(c);
  const hear = c ? !lv(c, "monitor").mute : false;
  const sig = JSON.stringify(["voice", c && c.id, on, hear, names, voiceChannels().map((x) => [x.id, x.name])]);
  if (sig === panelSig) return;
  panelSig = sig;
  const head = h("div", { class: "ph" }, icon("masks"), h("span", { class: "t", text: "Voice FX" }), h("span", { class: "grow" }), iconButton("x", "Close", closePanel));
  const body = h("div", { class: "pbody vfx" });
  if (!c) {
    body.append(h("div", { class: "pempty", text: "Add a mic channel to use Voice FX." }));
    return keepFocus(box, () => box.replaceChildren(head, body));
  }
  const pick = (id) => jm("voicefx.set", { channel: c.id, voice: id, toggle: true });
  const chans = voiceChannels();
  body.append(h("div", { class: "vfxtop" },
    chans.length > 1 ? dropdown(chans.map((x) => ({ value: x.id, text: x.name })), c.id, (v) => { voiceChannel = v; pref.set("voiceChannel", v); panelSig = ""; renderPanel(); topSig = ""; renderTop(); }, { label: "Mic", cls: "vfxch" }) : h("span", { class: "vfxmic" }, icon(c.icon), c.name),
    h("span", { class: "grow" }),
    h("span", { class: "vfxhear" }, fswitch(hear, (v) => jm("channel.mute", { id: c.id, mix: "monitor", mute: !v }), "Hear myself"), h("span", { text: "Hear myself" }))));
  body.append(h("div", { class: "vfxnow" + (on ? " live" : "") }, h("i", { class: "vdot" }),
    on ? h("span", {}, "On air: ", h("b", { text: names[on] })) : h("span", { text: "Your normal voice" }),
    h("span", { class: "grow" }), on ? button("Turn off", () => jm("voicefx.set", { channel: c.id, voice: "off" }), { appearance: "secondary", ic: "x" }) : null));
  const grid = h("div", { class: "vfxgrid", role: "group", "aria-label": "Voices" });
  VOICE_IDS.forEach((id, i) => {
    if (i === 0) return;
    grid.append(h("button", { class: "vfxtile" + (on === i ? " on" : ""), "aria-pressed": String(on === i), "data-voice": id, title: names[i], onclick: () => pick(id) },
      h("span", { class: "vfxic" }, icon(VOICE_ICONS[i] || "masks")), h("span", { class: "vfxname", text: names[i] || id })));
  });
  body.append(grid);
  keepFocus(box, () => box.replaceChildren(head, body));
}

// ---- apps ------------------------------------------------------------------------------------
function renderAppsPanel(box) {
  const targets = S.model.channels.filter((c) => c.kind === "apps" || c.kind === "system");
  const sig = JSON.stringify(["apps", S.apps, targets.map((c) => [c.id, c.name, c.apps, c.color]), appFilter, S.model.sink]);
  if (sig === panelSig) return;
  panelSig = sig;
  const q = appFilter.trim().toLowerCase();
  const match = (name, exe) => !q || (name + " " + exe).toLowerCase().includes(q);
  const chOpts = targets.map((c) => ({ value: c.id, text: c.name }));
  const row = (exe, name, active, channel, running) => {
    const r = h("div", { class: "app-row" + (running ? "" : " idle"), draggable: "true", title: `${exe}${running ? "" : " (not running)"}. Drag onto a channel.` },
      appIcon(exe, "aico big") || h("i", { class: "st" + (active ? " on" : "") }),
      h("div", { class: "app-nm" }, h("b", { text: name }), h("small", { text: exe })),
      dropdown(chOpts, channel, (v) => jm("app.assign", { exe, channel: v }), { label: `Channel for ${name}`, cls: "app-dd" }));
    r.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-app", exe); e.dataTransfer.effectAllowed = "move"; });
    return r;
  };
  const playing = S.apps.filter((a) => match(a.name, a.exe));
  const assigned = [];
  for (const c of targets) for (const exe of c.apps) if (!S.apps.some((a) => a.exe === exe) && match(exe, exe)) assigned.push([exe, c.id]);
  const search = textInput({ value: appFilter, placeholder: "Search apps", label: "Search apps", oninput: (v) => { appFilter = v; renderPanel(); } });
  search.setAttribute("data-k", "appsearch");
  const body = h("div", { class: "pbody" }, h("div", { class: "psearch" }, search), h("div", { class: "psec", text: `Playing (${playing.length})` }));
  if (!playing.length) body.append(h("div", { class: "pempty", text: q ? "No matches" : `No apps are playing on ${deviceName("render", S.model.sink) || "the apps device"}.` }));
  for (const a of playing) body.append(row(a.exe, a.name, a.active, a.channel, true));
  if (assigned.length) {
    body.append(h("div", { class: "psec", text: `Not running (${assigned.length})` }));
    for (const [exe, ch] of assigned) body.append(row(exe, exe.replace(/\.exe$/, ""), false, ch, false));
  }
  keepFocus(box, () => box.replaceChildren(h("div", { class: "ph" }, h("span", { class: "t", text: "Apps" }), h("span", { class: "grow" }), iconButton("x", "Close", closePanel)), body));
}

// ---- effects ---------------------------------------------------------------------------------
const CAT_RULES = [
  ["Noise and cleanup", /restor|noise|denois|rnnoise|gate|de-?ess|hum|plosive/i],
  ["EQ and tone", /\beq\b|fx\|eq|filter|tone/i],
  ["Dynamics", /dynamic|compress|limit|expand|clip|level/i],
  ["Reverb and delay", /reverb|delay|echo|room/i],
  ["Modulation", /modulation|chorus|flang|phas|trem|vibrato|ring/i],
  ["Pitch and voice", /pitch|harmon|vocoder|tune|voice changer/i],
  ["Distortion and lo-fi", /distortion|saturat|exciter|lo-?fi|crush/i],
  ["Space and tools", /spatial|width|widen|doubl|utility|tools/i],
];
const CATS = [
  ["All types", () => true],
  ...CAT_RULES.map(([n, re]) => [n, (p) => re.test(p.category + " " + p.name)]),
  ["Other", (p) => !CAT_RULES.some(([, re]) => re.test(p.category + " " + p.name))],
];
const pluginMatches = (p) => {
  const q = pluginFilter.trim().toLowerCase();
  const cat = CATS.find(([n]) => n === pluginCat) || CATS[0];
  return cat[1](p) && (!q || (p.name + " " + p.vendor + " " + p.category).toLowerCase().includes(q));
};
const pluginType = (p) => (p.category || "").replace(/^Fx\|?/, "").replace(/\|/g, ", ") || "Effect";

// ---- channel drawer: everything about one channel ----------------------------------------------
const KIND_TEXT = { input: "Input device", loopback: "Playback capture", apps: "Apps", system: "System (every other app)" };
const MODES = [{ value: "stereo", text: "Stereo" }, { value: "mono", text: "Mono (mix left + right)" }, { value: "left", text: "Left only" }, { value: "right", text: "Right only" }];
function renderChannelPanel(box, c) {
  const myApps = (S.apps || []).filter((a) => a.channel === c.id);
  // Levels stay out of the signature: the faders here move in place, so a drag is never interrupted.
  const sig = JSON.stringify(["ch", { ...c, monitor: 0, stream: 0, levels: 0 }, myApps, S.devices, S.status.monitorDevice, mixList().map((m) => [m.id, m.name]), links.has(c.id)]);
  if (sig === panelSig) return;
  panelSig = sig;
  for (const k of [...faders.keys()]) if (k.startsWith("ins:")) faders.delete(k);
  const sec = (title, ...kids) => h("section", { class: "psec" }, h("h3", { text: title }), ...kids);
  const kv = (k, v, bad) => h("div", { class: "kv" }, h("span", { text: k }), h("b", { class: bad ? "bad" : "", text: v }));

  const head = h("div", { class: "ph", style: { "--ch": c.color } }, h("i", { class: "dot" }), h("span", { class: "t", text: c.name }), h("span", { class: "s", text: KIND_TEXT[c.kind] || "" }), h("span", { class: "grow" }),
    iconButton("edit", "Name, color and icon", () => openEditChannel(c)), iconButton("dots", `${c.name} options`, (e) => channelMenu(e, c)));
  const body = h("div", { class: "pbody" });

  // Every mix at once: the one place a channel's level in each mix sits side by side.
  const sends = h("div", { class: "isends" }, ...mixList().map((mx) => {
    const key = "ins:" + c.id + ":" + mx.id, L = lv(c, mx.id);
    const f = makeFader({ key, label: `${c.name} in ${mx.name}`, horizontal: true, variant: "track", onSet: (db, prev) => channelLevel(c, mx.id, db, prev) });
    f.set(L.db);
    return h("div", { class: "isend" + (L.mute ? " off" : ""), "data-cell": key, style: { "--mx": mixColor(mx) } },
      h("button", { class: "isw" + (L.mute ? "" : " in"), "data-in": key, "aria-pressed": String(!L.mute), title: `${mx.name}: click to ${L.mute ? "put " + c.name + " in" : "take " + c.name + " out of"} this mix`, "aria-label": `${c.name} in ${mx.name}`,
        onclick: () => jm("channel.mute", { id: c.id, mix: mx.id }) }, h("i"), h("span", { text: mx.name })),
      f.el, f.readout);
  }));
  const allMuted = mixList().every((mx) => lv(c, mx.id).mute);
  body.append(sec("Level in every mix", sends,
    h("div", { class: "row-flex isendtools" },
      h("button", { class: "mute wide", "data-muteall": c.id, title: allMuted ? `Unmute ${c.name} everywhere` : `Mute ${c.name} in every mix`, "aria-label": `Mute ${c.name} in every mix`,
        onclick: () => jm("channel.mute", { id: c.id, mix: "all", mute: !mixList().every((mx) => lv(S.model.channels.find((x) => x.id === c.id) || c, mx.id).mute) }) }, icon(allMuted ? "muted" : "speaker")),
      h("span", { class: "grow", text: "Mute everywhere" }),
      h("span", { class: "isl", text: "Link faders" }), fswitch(links.has(c.id), () => toggleLink(c.id), "Link faders: one move changes every mix"))));

  // Input
  const device = c.kind === "input" ? devicePicker("capture", c.device, { noneLabel: "No device" }, (v) => jm("channel.update", { id: c.id, device: v || "" }))
    : c.kind === "loopback" ? devicePicker("render", c.device, { noneLabel: "No device", exclude: [S.model.sink, S.status.monitorDevice, S.model.streamDevice] }, (v) => jm("channel.update", { id: c.id, device: v || "" })) : null;
  body.append(sec("Input",
    device ? field("Device", c.status && c.status !== "ok" ? c.status : "", device) : null,
    c.kind === "input" ? hwChannelPicker(c) : null,
    h("div", { class: "inputline flat" }, h("span", { class: "k", text: "Level" }), h("div", { class: "meter" }, meterEl(c.id + ":in", true))),
    h("div", { class: "field trimrow" }, trimKnob(c, 52)),
    field("Channels", "", dropdown(MODES, c.channels || "stereo", (v) => jm("channel.update", { id: c.id, channels: v }), { label: "Channels", cls: "wide" })),
    h("div", { class: "field" }, h("div", { class: "row-flex spread" }, h("label", { text: "Invert phase" }),
      fswitch(!!c.invert, (on) => jm("channel.update", { id: c.id, invert: on }), "Invert phase")))));

  // Effects
  const fxOnN = c.plugins.filter((p) => !p.bypass);
  const lat = fxOnN.reduce((t, p) => t + (p.latencyMs || 0), 0);
  body.append(sec("Effects",
    h("div", { class: "row-flex spread" },
      h("span", { text: c.plugins.length ? `${fxOnN.length} of ${c.plugins.length} on${lat ? `, ${lat.toFixed(1)} ms` : ""}` : "None yet" }),
      button(c.plugins.length ? "Edit effects" : "Add effects", () => togglePanel({ kind: "fx", id: c.id }, true), { appearance: "subtle", ic: "fx" })),
    c.fxCrashed ? h("div", { class: "hint bad", text: "Crashed. Open the effects to reload them." }) : null));

  // Apps
  if (c.kind === "apps" || c.kind === "system") {
    const names = myApps.map((a) => a.name);
    const idle = c.kind === "apps" ? c.apps.filter((e) => !myApps.some((a) => a.exe === e)).map((e) => e.replace(/\.exe$/, "")) : [];
    body.append(sec("Apps",
      names.length || idle.length ? h("div", { class: "chips" }, ...names.map((n) => h("span", { class: "chip", text: n })), ...idle.map((n) => h("span", { class: "chip idle", text: n, title: "Not running" })))
        : h("div", { class: "hint", text: c.kind === "system" ? "Nothing playing" : "No apps yet" }),
      h("div", { class: "row-flex" }, button("Manage apps", openApps, { appearance: "subtle", ic: "apps" }))));
  }

  // Details
  const capture = c.kind === "apps" || c.kind === "system"
    ? (c.sources ? `${c.sourcesLive} of ${c.sources} apps captured` : "No apps playing")
    : c.status && c.status !== "ok" ? c.status : c.sourcesLive ? "Running" : "Not running";
  const host = !c.plugins.length ? "Not needed (no effects)" : c.fxCrashed ? "Crashed" : "Running in its own process";
  body.append(sec("Details",
    kv("Type", KIND_TEXT[c.kind] || c.kind),
    kv("Capture", capture, (c.kind === "input" || c.kind === "loopback") && capture !== "Running"),
    kv("Format", "48 kHz, 32-bit float, 5 ms blocks"),
    kv("Effects host", host, !!c.fxCrashed),
    c.fxLate ? kv("Late effect blocks", `${c.fxLate} (CPU was busy)`, true) : null));

  if (c.kind !== "system")
    body.append(h("div", { class: "pfoot" }, button("Remove channel", () => confirmBox(`Remove ${c.name}?`, c.kind === "apps" ? "Its apps move to System." : "", "Remove", () => jm("channel.remove", { id: c.id })), { appearance: "subtle", ic: "trash" })));
  keepFocus(box, () => box.replaceChildren(head, inspTabs(c, "channel"), body));
}
function fmtTrim(v) { return (v > 0 ? "+" : "") + Number(v).toFixed(1) + " dB"; }

function watchFx(id) {
  if (id === watched) return;
  watched = id;
  call({ cmd: "fx.watch", channel: id });
}
function renderFxPanel(box) {
  const c = selected();
  if (!c) return closePanel();
  // Built-in editors update in place; their settings stay out of the signature so a drag isn't interrupted.
  for (const p of c.plugins) if (p.builtin && editors.has(p.uid)) editors.get(p.uid).update(p);
  const sig = JSON.stringify(["fx", { ...c, fxLate: 0, plugins: c.plugins.map(({ params, ...rest }) => rest) }, fxOpen, (S.builtins || []).length, insertAt, picking, pluginFilter, pluginCat, chainClip, S.plugins.length, S.scanning, S.scanProgress]);
  if (sig === panelSig) return;
  panelSig = sig;
  const total = c.plugins.reduce((t, p) => t + (p.bypass ? 0 : p.latencyMs || 0), 0);
  const allOff = c.plugins.length && c.plugins.every((p) => p.bypass);
  const pasteFrom = chainClip && chainClip !== c.id && S.model.channels.find((x) => x.id === chainClip);
  const head = h("div", { class: "ph", style: { "--ch": c.color } }, h("i", { class: "dot" }), h("span", { class: "t", text: c.name }), h("span", { class: "s", text: KIND_TEXT[c.kind] || "" }), h("span", { class: "grow" }),
    iconButton("dots", `${c.name} options`, (e) => channelMenu(e, c)));
  const tools = h("div", { class: "pt" },
    button(allOff ? "Enable all" : "Bypass all", () => jm("chain.bypass", { channel: c.id }), { appearance: "subtle", ic: "power", disabled: !c.plugins.length }),
    iconButton("copy", "Copy these effects", () => { chainClip = c.id; toast(`Copied ${c.plugins.length} effect${c.plugins.length === 1 ? "" : "s"}`); panelSig = ""; renderPanel(); }, { disabled: !c.plugins.length }),
    iconButton("paste", pasteFrom ? `Paste effects from ${pasteFrom.name}` : "Paste effects (copy them from another channel first)", (e) => pasteMenu(e, c, pasteFrom), { disabled: !pasteFrom }),
    h("span", { class: "grow" }),
    total ? h("span", { class: "note", text: `${total.toFixed(1)} ms` }) : null,
    c.kind === "input" ? button("Voice assistant", () => openVoice(c.id), { appearance: "subtle", ic: "wand" }) : null);
  const body = h("div", { class: "pbody" });
  if (c.fxCrashed) {
    const culprit = c.plugins.find((p) => p.uid === c.fxCulprit);
    const msg = culprit ? `${culprit.name} crashed. Your audio kept playing without effects.` : "The effects on this channel stopped. Your audio kept playing without them.";
    body.append(h("fluent-message-bar", { class: "crashbar", intent: "error", layout: "multiline", shape: "square", role: "alert" },
      msg,
      h("div", { slot: "actions" }, button("Reload", () => jm("chain.reload", { channel: c.id }), { appearance: "primary", ic: "refresh",
        title: culprit ? `Restart the effects with ${culprit.name} switched off` : "Restart the effects" }))));
  }
  body.append(h("div", { class: "inputline" }, h("span", { class: "k", text: "Input" }), h("div", { class: "meter" }, meterEl(c.id + ":in", true))));
  const list = h("ol", { class: "inserts" });
  c.plugins.forEach((p, i) => {
    list.append(insertRow(c, p, i));
    if (p.builtin && fxOpen === p.uid) { const ed = editorFor(p); if (ed) list.append(h("li", { class: "edrow" }, ed.el)); }
  });
  const addFx = () => { picking = !picking || insertAt !== null; insertAt = null; panelSig = ""; renderPanel(); };
  list.append(c.plugins.length
    ? h("li", { class: "ins empty" }, h("span", { class: "n", text: String(c.plugins.length + 1) }), button("Add effect", addFx, { appearance: "subtle", ic: "plus" }))
    : h("li", { class: "fxnone" }, icon("fxwave"), h("b", { text: "No effects yet" }),
        c.kind === "input"
          ? h("div", { class: "fxnonebtns" }, button("Voice assistant", () => openVoice(c.id), { appearance: "primary", ic: "wand" }), button("Add effect", addFx, { appearance: "secondary", ic: "plus" }))
          : button("Add effect", addFx, { appearance: "primary", ic: "plus" })));
  body.append(list);
  if (picking) body.append(pickerEl(c));
  keepFocus(box, () => box.replaceChildren(head, inspTabs(c, "fx"), tools, body));
}
function pickerEl(c) {
  const search = textInput({ value: pluginFilter, placeholder: "Search plugins", label: "Search plugins", oninput: (v) => { pluginFilter = v; panelSig = ""; renderPanel(); } });
  search.setAttribute("data-k", "fxsearch");
  const cat = dropdown(CATS.map(([n]) => ({ value: n, text: n })), pluginCat, (v) => { pluginCat = v; panelSig = ""; renderPanel(); }, { label: "Plugin type", cls: "cat-dd" });
  const list = h("div", { class: "plist" });
  for (const p of S.plugins.filter(pluginMatches).slice(0, 80)) {
    list.append(h("button", { class: "prow", onclick: async () => {
      const args = { channel: c.id, pluginId: p.id };
      if (insertAt !== null) args.index = insertAt;
      const r = await jm("plugin.add", args);
      if (r.ok) { picking = false; insertAt = null; panelSig = ""; if (p.builtin) { fxOpen = r.uid; renderPanel(); } }
    } }, h("b", { text: p.name }), h("small", { text: p.vendor })));
  }
  if (!list.childNodes.length) list.append(h("div", { class: "pempty", text: S.plugins.length ? "No matches" : "No VST3 plugins found" }));
  return h("div", { class: "picker" },
    h("div", { class: "row-flex" }, search, cat),
    insertAt !== null ? h("div", { class: "note", text: `Inserting at slot ${insertAt + 1}` }) : null,
    list,
    h("div", { class: "row-flex spread" }, h("span", { class: "note", text: S.scanning ? `Scanning ${S.scanProgress || ""}` : `${S.plugins.length} plugins` }),
      button("Rescan", () => jm("plugin.scan"), { appearance: "subtle", ic: "refresh", disabled: S.scanning })));
}
function insertRow(c, p, i) {
  const name = h("b", { text: p.name, title: p.name });
  name.addEventListener("dblclick", (e) => { e.stopPropagation(); inlineRename(name, p.name, (v) => jm("plugin.rename", { uid: p.uid, newName: v })); });
  const vendor = S.plugins.find((x) => x.id === p.pluginId)?.vendor || "";
  const spec = p.builtin ? builtinSpec(p.pluginId) : null;
  const sub = [spec ? "" : vendor, p.mono ? "mono" : ""].filter(Boolean).join(", ");
  const meta = p.error ? h("small", { class: "err", text: p.error, title: p.error }) : sub ? h("small", { text: sub }) : null;
  const toggleEditor = () => { fxOpen = fxOpen === p.uid ? null : p.uid; panelSig = ""; renderPanel(); };
  const nameBox = h("div", { class: "nm", draggable: "true" }, name, meta);
  const row = h("li", { class: "ins" + (p.bypass ? " off" : "") },
    h("span", { class: "n", text: String(i + 1) }),
    fswitch(!p.bypass, (on) => jm("plugin.bypass", { uid: p.uid, bypass: !on }), `${p.name} active`),
    nameBox,
    p.latencyMs ? h("span", { class: "lat", text: `${p.latencyMs.toFixed(1)} ms` }) : null,
    p.builtin
      ? iconButton(fxOpen === p.uid ? "up" : "chev", fxOpen === p.uid ? `Close ${p.name} settings` : `Open ${p.name} settings`, toggleEditor, { disabled: !!p.error, pressed: fxOpen === p.uid })
      : iconButton("open", "Open plugin window", () => jm("plugin.editor", { uid: p.uid }), { disabled: !!p.error }),
    iconButton("dots", `${p.name} options`, (e) => fxMenu(e, c, p, i, name)));
  if (p.builtin) row.classList.add("builtin");
  if (fxOpen === p.uid) row.classList.add("open");
  row.addEventListener("dblclick", (e) => {
    if (p.error || e.target.closest("fluent-checkbox, fluent-switch, fluent-button, b")) return;
    if (p.builtin) toggleEditor(); else jm("plugin.editor", { uid: p.uid });
  });
  if (p.builtin) row.addEventListener("click", (e) => { if (!e.target.closest("fluent-checkbox, fluent-switch, fluent-button, b") && !p.error && fxOpen !== p.uid) toggleEditor(); });
  nameBox.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-fx", p.uid); e.dataTransfer.effectAllowed = "move"; row.classList.add("dragging"); });
  nameBox.addEventListener("dragend", () => row.classList.remove("dragging"));
  row.addEventListener("dragover", (e) => {
    if (!e.dataTransfer.types.includes("text/x-jm-fx")) return;
    e.preventDefault();
    const below = e.offsetY > row.clientHeight / 2;
    row.classList.toggle("dropbelow", below);
    row.classList.toggle("dropabove", !below);
  });
  row.addEventListener("dragleave", () => row.classList.remove("dropabove", "dropbelow"));
  row.addEventListener("drop", (e) => {
    const below = row.classList.contains("dropbelow");
    row.classList.remove("dropabove", "dropbelow");
    const uid = e.dataTransfer.getData("text/x-jm-fx");
    if (!uid) return;
    e.preventDefault();
    const from = c.plugins.findIndex((x) => x.uid === uid);
    let to = i + (below ? 1 : 0);
    if (from < to) to -= 1;
    if (from !== to) jm("plugin.move", { uid, index: to });
  });
  return row;
}
function fxMenu(e, c, p, i, nameEl) {
  menu(e, [
    p.builtin ? ["edit", fxOpen === p.uid ? "Close settings" : "Settings", p.error ? null : () => { fxOpen = fxOpen === p.uid ? null : p.uid; panelSig = ""; renderPanel(); }]
      : ["open", "Open plugin window", p.error ? null : () => jm("plugin.editor", { uid: p.uid })],
    ["edit", "Rename", () => inlineRename(nameEl, p.name, (v) => jm("plugin.rename", { uid: p.uid, newName: v }))],
    ["plus", "Insert effect above", () => { insertAt = i; picking = true; panelSig = ""; renderPanel(); }],
    null,
    ["up", "Move up", i > 0 ? () => jm("plugin.move", { uid: p.uid, index: i - 1 }) : null],
    ["down", "Move down", i < c.plugins.length - 1 ? () => jm("plugin.move", { uid: p.uid, index: i + 1 }) : null],
    null,
    ["trash", "Remove", () => jm("plugin.remove", { uid: p.uid }), "danger"],
  ]);
}
function pasteMenu(e, c, from) {
  menu(e, [
    { header: `From ${from.name} (${from.plugins.length})` },
    [null, "Paste after existing effects", () => jm("chain.copy", { from: from.id, to: c.id, mode: "append" })],
    [null, "Replace existing effects", () => jm("chain.copy", { from: from.id, to: c.id, mode: "replace" })],
  ]);
}

// ============================================================================ apps browser (left of the Mixer)
let browserSig = "", browserFilter = "";
function setBrowser(open) { browserOpen = open; pref.set("browser", open); browserSig = ""; topSig = ""; render(); }
function renderBrowser() {
  const box = $("browser");
  if (page !== "mixer" || !browserOpen) { box.classList.add("hidden"); browserSig = ""; return; }
  box.classList.remove("hidden");
  const targets = S.model.channels.filter((c) => c.kind === "apps" || c.kind === "system");
  const sig = JSON.stringify([S.apps, targets.map((c) => [c.id, c.name, c.color, c.icon, c.apps]), browserFilter, iconsVersion]);
  if (sig === browserSig) return;
  browserSig = sig;
  const q = browserFilter.trim().toLowerCase();
  const match = (n, e) => !q || (n + " " + e).toLowerCase().includes(q);
  const row = (exe, name, chId, active, running) => {
    const ch = targets.find((t) => t.id === chId);
    const move = (e) => menu(e, [{ header: `${name} plays on` }, ...targets.map((t) => [t.icon, t.name, () => jm("app.assign", { exe, channel: t.id }), t.id === chId ? "cur" : ""])]);
    const r = h("div", { class: "brow" + (running ? "" : " idle") + (active ? " live" : ""), draggable: "true", title: `${exe}${running ? "" : " (not running)"}\nDrag onto a channel to move its sound there.` },
      h("span", { class: "bic" }, appIcon(exe, "aico") || icon("app")),
      h("span", { class: "bnm", text: name }),
      active ? h("span", { class: "apbars", "aria-label": "Playing" }, h("i"), h("i"), h("i")) : null,
      h("button", { class: "bch", style: { "--ch": ch ? ch.color : "#5f6b82" }, title: `On ${ch ? ch.name : "no channel"}. Click to move it.`, "aria-label": `${name} plays on ${ch ? ch.name : "no channel"}. Move it.`, onclick: move }, h("i"), h("span", { text: ch ? ch.name : "None" })));
    r.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-app", exe); e.dataTransfer.effectAllowed = "move"; });
    return r;
  };
  const playing = S.apps.filter((a) => match(a.name, a.exe)).sort((a, b) => Number(b.active) - Number(a.active) || a.name.localeCompare(b.name));
  const idle = [];
  for (const c of targets) if (c.kind === "apps") for (const exe of c.apps || []) if (!S.apps.some((a) => a.exe === exe) && match(exe, exe)) idle.push([exe, c.id]);
  const search = textInput({ value: browserFilter, placeholder: "Search apps", label: "Search apps", oninput: (v) => { browserFilter = v; renderBrowser(); } });
  search.setAttribute("data-k", "bsearch");
  keepFocus(box, () => box.replaceChildren(
    h("div", { class: "bhead" }, icon("apps"), h("b", { text: "Apps" }), h("span", { class: "grow" }), iconButton("chevl", "Hide apps", () => setBrowser(false))),
    h("div", { class: "bsearch" }, search),
    h("div", { class: "blist" },
      h("div", { class: "bsec", text: `Running (${playing.length})` }),
      ...(playing.length ? playing.map((a) => row(a.exe, a.name, a.channel, a.active, true)) : [h("div", { class: "bempty", text: q ? "No matches" : "Nothing is playing" })]),
      idle.length ? h("div", { class: "bsec", text: `Not running (${idle.length})` }) : null,
      ...idle.map(([exe, ch]) => row(exe, exe.replace(/\.exe$/i, ""), ch, false, false))),
    h("div", { class: "bfoot", text: "Drag an app onto a channel to move its sound there." })));
}

// ============================================================================ effects dock (below the Mixer)
// The selected channel's effects, left to right, with each built-in effect's main knobs. The full editor is in
// the inspector's Effects tab.
let dockSig = "";
const dockKnobs = new Map(); // "uid:param" -> { k, at }
function setDock(open) { dockOpen = open; pref.set("dock", open); dockSig = ""; renderDock(); }
function renderDock() {
  const box = $("dock"), c = selected();
  if (page !== "mixer" || !c) { box.classList.add("hidden"); dockSig = ""; return; }
  box.classList.remove("hidden");
  box.classList.toggle("shut", !dockOpen);
  const sig = JSON.stringify([c.id, c.name, c.color, c.plugins.map((p) => [p.uid, p.name, p.bypass, p.error, p.pluginId, p.latencyMs]), c.fxCrashed, dockOpen, panel && panel.kind, fxOpen, (S.builtins || []).length]);
  if (sig !== dockSig) { dockSig = sig; buildDock(box, c); }
  const now = performance.now(); // follow changes made elsewhere (the editor, a deck dial), but not while turning here
  for (const p of c.plugins) if (p.params) for (const [id, v] of Object.entries(p.params)) { const d = dockKnobs.get(p.uid + ":" + id); if (d && now - d.at > 600) d.k.set(v); }
}
function buildDock(box, c) {
  dockKnobs.clear();
  const on = c.plugins.filter((p) => !p.bypass), lat = on.reduce((t, p) => t + (p.latencyMs || 0), 0);
  const head = h("div", { class: "dhead" },
    h("button", { class: "dtog", "aria-expanded": String(dockOpen), title: dockOpen ? "Hide the effects chain" : "Show the effects chain", onclick: () => setDock(!dockOpen) }, icon(dockOpen ? "down" : "up")),
    h("i", { class: "dot", style: { "--ch": c.color } }), h("b", { text: `Effects on ${c.name}` }),
    h("span", { class: "dsub", text: c.plugins.length ? `${on.length} of ${c.plugins.length} on, left to right${lat ? `, ${lat.toFixed(1)} ms` : ""}` : "None yet" }),
    h("span", { class: "grow" }),
    c.plugins.length ? button(c.plugins.every((p) => p.bypass) ? "Turn all on" : "Bypass all", () => jm("chain.bypass", { channel: c.id }), { appearance: "subtle", ic: "power" }) : null,
    button("Full editor", () => togglePanel({ kind: "fx", id: c.id }, true), { appearance: "subtle", ic: "fx" }));
  if (!dockOpen) { box.replaceChildren(head); return; }
  const row = h("div", { class: "dchain" });
  c.plugins.forEach((p, i) => row.append(fxTile(c, p, i)));
  row.append(h("button", { class: "fxdev add", title: "Add an effect at the end", "aria-label": "Add effect",
    onclick: () => { selId = c.id; panel = { kind: "fx", id: c.id }; picking = true; insertAt = null; panelSig = ""; dockSig = ""; render(); } }, icon("plus"), h("span", { text: c.plugins.length ? "Add" : "Add effect" })));
  box.replaceChildren(head, row);
}
function fxTile(c, p, i) {
  const spec = p.builtin ? builtinSpec(p.pluginId) : null;
  const open = () => { if (p.error) return; if (p.builtin) { fxOpen = p.uid; togglePanel({ kind: "fx", id: c.id }, true); } else jm("plugin.editor", { uid: p.uid }); };
  const nameEl = h("button", { class: "fxn", text: p.name, title: p.builtin ? `${p.name}: open its settings` : `${p.name}: open the plugin window`, onclick: open });
  const body = h("div", { class: "fxb" });
  if (p.error) body.append(h("small", { class: "err", text: p.error, title: p.error }));
  else if (spec && p.params) {
    for (const x of spec.params.filter((q) => !(q.choices && q.choices.length)).slice(0, 3)) {
      let last = 0;
      const k = knob({ label: x.name, min: x.min, max: x.max, log: x.log, step: x.step, def: x.def, value: p.params[x.id] ?? x.def, size: 34, color: c.color, format: (v) => fmtParam(x, v),
        onChange: (v, final) => {
          const d = dockKnobs.get(p.uid + ":" + x.id);
          const now = performance.now();
          if (d) d.at = now;
          if (final || now - last > 50) { last = now; call({ cmd: "fx.set", uid: p.uid, params: { [x.id]: v } }); }
        } });
      dockKnobs.set(p.uid + ":" + x.id, { k, at: 0 });
      body.append(k.el);
    }
  } else body.append(button("Open window", () => jm("plugin.editor", { uid: p.uid }), { appearance: "subtle", ic: "open" }));
  const fh = h("div", { class: "fxh", draggable: "true", title: "Drag to reorder" },
    h("button", { class: "pwr" + (p.bypass ? "" : " on"), "aria-pressed": String(!p.bypass), title: p.bypass ? `Turn ${p.name} on` : `Turn ${p.name} off`, "aria-label": `${p.name} on`, onclick: () => jm("plugin.bypass", { uid: p.uid, bypass: !p.bypass }) }, icon("power")),
    nameEl, iconButton("dots", `${p.name} options`, (e) => fxMenu(e, c, p, i, nameEl)));
  const tile = h("div", { class: "fxdev" + (p.bypass ? " off" : "") + (p.error ? " err" : "") + (panel && panel.kind === "fx" && fxOpen === p.uid ? " sel" : ""), "data-uid": p.uid }, fh, body);
  fh.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-fx", p.uid); e.dataTransfer.effectAllowed = "move"; tile.classList.add("dragging"); });
  fh.addEventListener("dragend", () => tile.classList.remove("dragging"));
  tile.addEventListener("dragover", (e) => { if (!e.dataTransfer.types.includes("text/x-jm-fx")) return; e.preventDefault(); const right = e.offsetX > tile.clientWidth / 2; tile.classList.toggle("dropr", right); tile.classList.toggle("dropl", !right); });
  tile.addEventListener("dragleave", () => tile.classList.remove("dropl", "dropr"));
  tile.addEventListener("drop", (e) => {
    const right = tile.classList.contains("dropr");
    tile.classList.remove("dropl", "dropr");
    const uid = e.dataTransfer.getData("text/x-jm-fx");
    if (!uid) return;
    e.preventDefault();
    const from = c.plugins.findIndex((x) => x.uid === uid);
    let to = i + (right ? 1 : 0);
    if (from < to) to -= 1;
    if (from !== to) jm("plugin.move", { uid, index: to });
  });
  return tile;
}

// ============================================================================ Home: everything at a glance
let homeSig = "";
function panelBox(title, ic, opts, ...kids) {
  const { span = 4, extra = null, cls = "" } = opts || {};
  return h("section", { class: "hp " + cls, style: { "--span": String(span) }, "aria-label": title },
    h("div", { class: "hp-h" }, icon(ic), h("b", { text: title }), h("span", { class: "grow" }), extra), h("div", { class: "hp-b" }, ...kids));
}
function renderHome() {
  const st = studioUi();
  const mic = micChannel();
  const sig = JSON.stringify(["home", S.presets, S.model.activePreset, S.presetModified, mixList().map((m) => [m.id, m.name, m.outputs, m.icon]), S.status.monitorDevice, S.status.monitor, S.model.streamDevice, S.status.stream,
    mic && { ...mic, monitor: 0, stream: 0, levels: 0, plugins: mic.plugins.map((p) => [p.name, p.bypass]) }, S.apps.filter((a) => a.active), S.model.channels.map((c) => [c.id, c.name, c.color]), iconsVersion, st.shape(), S.health, S.model.latency]);
  const pg = $("page");
  if (sig !== homeSig || boardSig !== "home") {
    boardSig = "home"; homeSig = sig;
    for (const k of [...faders.keys()]) if (!k.startsWith("ins:")) faders.delete(k);
    pg.replaceChildren(h("div", { class: "home" }, ...homePanels(st, mic)));
  }
  st.updateLights(pg);
  syncLevels();
}
function homePanels(st, mic) {
  const out = [];
  // My mic: level, effects chain, voice
  if (mic) {
    const vOn = voiceOn(mic);
    out.push(panelBox("My mic", "mic", { span: 5, extra: button("Open in Mixer", () => { selId = mic.id; pref.set("selCh", mic.id); go("mixer"); }, { appearance: "subtle" }) },
      h("div", { class: "hm-mic" }, h("div", { class: "hm-who" }, h("b", { text: mic.name }), h("small", { text: channelSub(mic) })), h("div", { class: "meter hm-meter" }, meterEl(mic.id + ":in", true))),
      h("div", { class: "hm-chain" }, ...(mic.plugins.length ? mic.plugins.map((p, i) => [i ? h("span", { class: "arr", text: "›" }) : null, h("button", { class: "chipbtn sm" + (p.bypass ? " dim" : " on"), title: p.bypass ? `${p.name} (off)` : p.name,
        onclick: () => { selId = mic.id; pref.set("selCh", mic.id); fxOpen = p.builtin ? p.uid : fxOpen; go("mixer"); togglePanel({ kind: "fx", id: mic.id }, true); }, text: p.name })]).flat().filter(Boolean) : [h("span", { class: "st-empty", text: "No effects yet" })])),
      h("div", { class: "st-chips" },
        button(vOn ? `Voice FX: ${voiceNames()[vOn]}` : "Voice FX: off", () => { voiceChannel = mic.id; go("mixer"); togglePanel({ kind: "voice" }, true); }, { ic: VOICE_ICONS[vOn] || "masks", appearance: vOn ? "primary" : "secondary" }),
        button("Voice assistant", () => openVoice(mic.id), { ic: "wand", appearance: "subtle" }))));
  }
  // Mixes: every mix's output level and mute
  out.push(panelBox("Mixes", "headphones", { span: mic ? 7 : 12, extra: mixList().length < 5 ? button("Add mix", addMixDialog, { appearance: "subtle", ic: "plus" }) : null },
    ...mixList().map((mx) => {
      const L = masterLv(mx.id), key = "home:master:" + mx.id;
      const f = makeFader({ key, label: `${mx.name} output level`, horizontal: true, variant: "track", onSet: (db) => call({ cmd: "master.level", mix: mx.id, db }) });
      f.set(L.db);
      const devs = mixDevices(mx);
      return h("div", { class: "hm-mix" + (L.mute ? " off" : ""), "data-cell": key, style: { "--mx": mixColor(mx) } },
        h("i", { class: "msw" }),
        h("button", { class: "hm-mixname", title: `Show ${mx.name} in the Mixer`, onclick: () => { focusId = mx.id; pref.set("focusMix", mx.id); go("mixer"); } }, h("b", { text: mx.name }), h("small", { text: devs.map((d) => shortDevice(d.text) || d.text).join(", ") })),
        f.el, f.readout, muteButton(key, `Mute ${mx.name} output`, () => jm("master.mute", { mix: mx.id }), L.mute));
    })));
  // Presets
  out.push(panelBox("Presets", "layers", { span: 3 },
    h("div", { class: "hm-presets" }, ...S.presets.map((p) => h("button", { class: "chipbtn wide" + (p.id === S.model.activePreset ? " on" : ""), "aria-pressed": String(p.id === S.model.activePreset), onclick: () => jm("preset.apply", { id: p.id }) },
      h("span", { text: p.name }), p.id === S.model.activePreset ? h("small", { text: S.presetModified ? "Unsaved changes" : "On" }) : null)),
      h("button", { class: "chipbtn wide ghost", onclick: () => askName("Save as new preset", "", "", (name) => jm("preset.save", { name }).then((r) => r.ok && toast(`Saved ${name}`))) }, icon("plus"), "Save current as..."))));
  out.push(panelBox("OBS", "record", { span: 5, extra: button("Studio", () => go("studio"), { appearance: "subtle" }) }, st.obsPanel(false)));
  out.push(panelBox("Lights", "bulb", { span: 4 }, st.lightsPanel()));
  out.push(panelBox("Camera", "camera", { span: 5, extra: button("Studio", () => go("studio"), { appearance: "subtle" }) }, st.camPanel(false)));
  // Playing now
  const playing = S.apps.filter((a) => a.active);
  out.push(panelBox("Playing now", "music", { span: 4, extra: button("Apps", () => { setBrowser(true); go("mixer"); }, { appearance: "subtle" }) },
    playing.length ? h("div", { class: "st-list" }, ...playing.map((a) => { const ch = S.model.channels.find((c) => c.id === a.channel); return h("div", { class: "st-li" }, h("span", { class: "hm-app" }, appIcon(a.exe) || icon("app"), h("span", { text: a.name })), h("span", { class: "bch static", style: { "--ch": ch ? ch.color : "#5f6b82" } }, h("i"), h("span", { text: ch ? ch.name : "" }))); }))
      : h("div", { class: "st-empty", text: "Nothing is playing" })));
  // Sound health
  const n = (S.health && S.health.dropouts) || 0;
  out.push(panelBox("Sound", "wave", { span: 3 },
    h("div", { class: "st-list" },
      h("div", { class: "st-li" }, h("span", { text: "Dropouts" }), h("button", { class: "chipbtn sm" + (n ? " bad" : " on"), onclick: openHealth, text: n ? String(n) : "None" })),
      h("div", { class: "st-li" }, h("span", { text: "Latency" }), h("b", { text: ["Low", "Normal", "Safe"][S.model.latency] || "Normal" })),
      h("div", { class: "st-li" }, h("span", { text: "Format" }), h("b", { text: "48 kHz" }))),
    button("Audio settings", () => openSettings("audio"), { appearance: "subtle", ic: "gear" })));
  return out;
}

// ============================================================================ Studio: camera, lights, OBS
function renderStudioPage() {
  const st = studioUi();
  const sig = JSON.stringify(["studio", st.shape()]);
  const pg = $("page");
  if (sig !== homeSig || boardSig !== "studio") {
    boardSig = "studio"; homeSig = sig;
    pg.replaceChildren(h("div", { class: "home studio-pg" },
      panelBox("Camera", "camera", { span: 6 }, st.camPanel(true)),
      h("div", { class: "hp-col", style: { "--span": "6" } },
        panelBox("Lights", "bulb", { span: 12, extra: button("Light settings", () => openSettings("lights"), { appearance: "subtle", ic: "gear" }) }, st.lightsPanel()),
        panelBox("OBS", "record", { span: 12, extra: button("OBS settings", () => openSettings("obs"), { appearance: "subtle", ic: "gear" }) }, st.obsPanel(true)))));
  }
  st.updateLights(pg);
  st.updateCams(pg);
}

// ============================================================================ effects library page
function renderEffectsPage() {
  const sig = JSON.stringify(["lib", S.plugins, S.scanning, S.scanProgress, pluginFilter, pluginCat, S.model.channels.map((c) => [c.id, c.name, c.color, c.plugins.map((p) => p.pluginId)])]);
  if (sig === boardSig) return;
  boardSig = sig;
  const search = textInput({ value: pluginFilter, placeholder: "Search", label: "Search plugins", oninput: (v) => { pluginFilter = v; boardSig = ""; render(); } });
  search.setAttribute("data-k", "libsearch");
  const cat = dropdown(CATS.map(([n]) => ({ value: n, text: n })), pluginCat, (v) => { pluginCat = v; boardSig = ""; render(); }, { label: "Plugin type", cls: "cat-dd" });
  const items = S.plugins.filter(pluginMatches);
  const table = h("table", { class: "grid-table" }, h("thead", {}, h("tr", {}, ...["Name", "Vendor", "Type", "Used on", ""].map((t) => h("th", { text: t })))));
  const tb = h("tbody");
  for (const p of items) {
    const users = S.model.channels.filter((c) => c.plugins.some((x) => x.pluginId === p.id));
    tb.append(h("tr", {},
      h("td", { text: p.name }), h("td", { class: "dimc", text: p.vendor }), h("td", { class: "dimc", text: pluginType(p) }),
      h("td", { class: "users" }, ...users.map((c) => h("span", { class: "uchip", style: { "--ch": c.color } }, h("i", { class: "dot" }), c.name))),
      h("td", {}, button("Add to...", (e) => menu(e, [{ header: `Add ${p.name} to` }, ...S.model.channels.map((c) => [c.icon, c.name, () => jm("plugin.add", { channel: c.id, pluginId: p.id }).then((r) => r.ok && toast(`Added ${p.name} to ${c.name}`))])]), { appearance: "secondary", ic: "plus" }))));
  }
  table.append(tb);
  const pg = $("page");
  keepFocus(pg, () => pg.replaceChildren(
    h("div", { class: "lib-head" }, h("span", { class: "t", text: "Effects library" }), search, cat, h("span", { class: "grow" }),
      h("span", { class: "note", text: S.scanning ? `Scanning ${S.scanProgress || ""}` : `${S.plugins.length} VST3 plugins` }),
      button("Rescan", () => jm("plugin.scan"), { ic: "refresh", disabled: S.scanning })),
    items.length ? table : h("div", { class: "empty-state", text: S.plugins.length ? "No plugins match." : "No VST3 plugins found in C:\\Program Files\\Common Files\\VST3 or your plugin folders." })));
}

// ============================================================================ dialogs
function modal(...content) {
  const items = content.filter(Boolean);
  $("modal").classList.remove("voice-win");
  // A dialog's title gets a close button beside it, like every Windows dialog.
  if (items[0] && items[0].tagName === "H2") items[0] = h("div", { class: "mtitlebar" }, items[0], iconButton("x", "Close (Esc)", closeModal));
  $("modal").replaceChildren(...items);
  $("modal").setAttribute("aria-label", items[0] && items[0].textContent ? items[0].textContent : "Dialog");
  $("modalBack").classList.remove("hidden");
}
let modalCleanup = null; // set by a dialog that holds something open (the voice assistant's recording)
function closeModal() {
  if (typeof ctl !== "undefined" && ctl) { ctl = null; call({ cmd: "midi.monitor", on: false }); call({ cmd: "midi.learn", on: false }); }
  settingsOpen = false;
  if (modalCleanup) { const f = modalCleanup; modalCleanup = null; f(); }
  $("modal").classList.remove("settings-win", "voice-win");
  $("modalBack").classList.add("hidden");
  $("modal").replaceChildren();
}
$("modalBack").addEventListener("mousedown", (e) => { if (e.target === $("modalBack")) closeModal(); });
document.addEventListener("keydown", (e) => {
  if (e.key !== "Escape") return;
  if (openMenuEl) return closeMenu();
  if (!$("modalBack").classList.contains("hidden")) return closeModal();
  if (panel) closePanel();
});
// ---- desktop-app behaviour ---------------------------------------------------------------------
// The window is a web view; these keep it feeling (and behaving) like a normal Windows app.
function savePreset() {
  const active = S.presets.find((p) => p.id === S.model.activePreset);
  if (!active) return;
  jm("preset.save", { id: active.id }).then((r) => r.ok && toast(`Saved ${active.name}`));
}
const editable = (t) => t && t.closest && t.closest("input, textarea, fluent-text-input, [contenteditable='true'], .midilog, .selectable");
document.addEventListener("keydown", (e) => {
  const k = e.key.toLowerCase();
  // shortcuts
  if (e.ctrlKey && !e.shiftKey && !e.altKey && k === "s") { e.preventDefault(); if (S && S.presetModified) savePreset(); return; }
  if (e.ctrlKey && !e.shiftKey && !e.altKey && k === ",") { e.preventDefault(); if (!settingsOpen) openSettings(); return; }
  if (e.ctrlKey && !e.shiftKey && !e.altKey && /^[1-6]$/.test(e.key) && $("modalBack").classList.contains("hidden")) { e.preventDefault(); go(PAGES[Number(e.key) - 1][0]); return; }
  // browser keys that make no sense here: reload, print, find, zoom, save page, view source, history
  if (e.key === "F5" || e.key === "F7" || e.key === "F12" && !e.ctrlKey ||
      e.ctrlKey && ["r", "p", "f", "g", "u", "h", "j", "=", "+", "-", "0"].includes(k) ||
      e.altKey && (e.key === "ArrowLeft" || e.key === "ArrowRight") && !e.target.closest(".mstrip") && !editable(e.target) ||
      e.key === "BrowserBack" || e.key === "BrowserForward") e.preventDefault();
}, true);
// no browser menu (Back, Reload, Inspect...) on right-click; text fields keep cut/copy/paste
document.addEventListener("contextmenu", (e) => { if (!editable(e.target)) e.preventDefault(); });
// Ctrl+wheel would zoom the whole window
addEventListener("wheel", (e) => { if (e.ctrlKey) e.preventDefault(); }, { passive: false });
// Dropping a file or link on the window would navigate it away from the app: only our own drags are allowed.
const ownDrag = (e) => [...(e.dataTransfer ? e.dataTransfer.types : [])].some((t) => t.startsWith("text/x-jm-"));
document.addEventListener("dragover", (e) => { if (!ownDrag(e)) { e.preventDefault(); e.dataTransfer.dropEffect = "none"; } });
document.addEventListener("drop", (e) => { if (!ownDrag(e)) e.preventDefault(); });

// ---- tooltips ---------------------------------------------------------------------------------------
// Quick, styled tooltips instead of the browser's slow plain ones. Anything with a title gets one; the title
// moves to data-tip while the pointer is over it, so the browser's own tooltip never shows as well.
const tip = { el: null, target: null, timer: 0, shownAt: 0 };
function hideTip() {
  clearTimeout(tip.timer);
  if (tip.target && tip.target.dataset.tip && !tip.target.hasAttribute("title")) tip.target.setAttribute("title", tip.target.dataset.tip);
  if (tip.target) delete tip.target.dataset.tip;
  if (tip.el) tip.el.classList.remove("on");
  tip.target = null;
}
function showTip(t) {
  if (!t.isConnected || !t.dataset.tip) return;
  if (!tip.el) { tip.el = h("div", { class: "tip", role: "tooltip" }); document.body.append(tip.el); }
  const [first, ...rest] = t.dataset.tip.split("\n");
  tip.el.replaceChildren(h("span", { text: first }), ...rest.map((line) => h("small", { text: line })));
  tip.el.style.left = "0px"; tip.el.style.top = "0px";
  tip.el.classList.add("on");
  const r = t.getBoundingClientRect(), m = tip.el.getBoundingClientRect();
  let y = r.bottom + 6;
  if (y + m.height > innerHeight - 6) y = r.top - m.height - 6;
  const x = Math.max(6, Math.min(r.left + r.width / 2 - m.width / 2, innerWidth - m.width - 6));
  tip.el.style.left = x + "px"; tip.el.style.top = Math.max(6, y) + "px";
  tip.shownAt = performance.now();
}
document.addEventListener("pointerover", (e) => {
  if (e.pointerType === "touch") return;
  const t = e.target.closest && e.target.closest("[title], [data-tip]");
  if (t === tip.target) return;
  hideTip();
  if (!t || !t.getAttribute("title") && !t.dataset.tip) return;
  if (t.matches(".wiz *, fluent-option, option")) return;
  tip.target = t;
  if (t.hasAttribute("title")) { t.dataset.tip = t.getAttribute("title"); t.removeAttribute("title"); }
  const quick = tip.el && tip.el.classList.contains("on") || performance.now() - tip.shownAt < 400;
  tip.timer = setTimeout(() => showTip(t), quick ? 60 : 450);
});
document.addEventListener("pointerout", (e) => { if (tip.target && !tip.target.contains(e.relatedTarget)) hideTip(); });
document.addEventListener("pointerdown", hideTip, true);
document.addEventListener("wheel", hideTip, { passive: true });
document.addEventListener("keydown", (e) => { if (e.key === "Escape") hideTip(); });
addEventListener("blur", hideTip);

const actions = (...btns) => h("div", { class: "actions" }, ...btns);
let voiceUi = null;
function openVoice(channelId) {
  if (!voiceUi) voiceUi = voiceAssistant({ h, button, iconButton, icon, call, jm, toast, dropdown, pref, modal, closeModal, actions,
    setModalClass: (c) => $("modal").classList.add(c),
    onModalClose: (fn) => { modalCleanup = fn; },
    channel: (id) => S.model.channels.find((x) => x.id === id),
    openFx: (id) => { fxOpen = null; togglePanel({ kind: "fx", id }, true); } });
  voiceUi.open(channelId);
}
function field(label, hint, control) { return h("div", { class: "field" }, h("label", { text: label }), control, hint ? h("div", { class: "hint", text: hint }) : null); }
function askName(title, lead, value, done) {
  const input = textInput({ value, label: "Name", maxlength: 32, onenter: () => submit() });
  const submit = () => { const v = String(input.value || "").trim(); if (v) { closeModal(); done(v); } };
  modal(h("h2", { text: title }), lead ? h("p", { class: "lead", text: lead }) : null, field("Name", "", input),
    actions(button("Cancel", closeModal), button("Save", submit, { appearance: "primary" })));
  setTimeout(() => input.focus(), 50);
}
function confirmBox(title, lead, verb, done) {
  modal(h("h2", { text: title }), lead ? h("p", { class: "lead", text: lead }) : null,
    actions(button("Cancel", closeModal), button(verb, () => { closeModal(); done(); }, { appearance: "primary" })));
}
function deviceOptions(list, value, { noneLabel, exclude = [] } = {}) {
  const opts = noneLabel ? [{ value: "", text: noneLabel }] : [];
  for (const d of S.devices[list]) if (!exclude.includes(d.id) || d.id === value) opts.push({ value: d.id, text: d.name + (d.default ? " (default)" : "") });
  if (value && !S.devices[list].some((d) => d.id === value)) opts.push({ value, text: "Disconnected device" });
  return opts;
}
function devicePicker(list, value, opts = {}, onchange) {
  return dropdown(deviceOptions(list, value, opts), value, onchange, { label: opts.label || "Device", cls: "wide" });
}
function openAddChannel() {
  let kind = "apps";
  const name = textInput({ placeholder: "Music, Game, Guitar...", label: "Name", maxlength: 32 });
  const devBox = h("div");
  let dev = null;
  const draw = () => {
    devBox.replaceChildren();
    dev = null;
    if (kind === "input") devBox.append(field("Device", "A mic, an interface input, or a virtual cable's recording side.", (dev = devicePicker("capture", "", {}))));
    if (kind === "loopback") devBox.append(field("Device", "Captures everything playing on a playback device.", (dev = devicePicker("render", "", { exclude: [S.model.sink, S.status.monitorDevice, S.model.streamDevice] }))));
  };
  const kindDd = dropdown([{ value: "apps", text: "Apps" }, { value: "input", text: "Input device" }, { value: "loopback", text: "Playback capture" }], kind, (v) => { kind = v; draw(); }, { label: "Type", cls: "wide" });
  draw();
  const submit = async () => {
    const r = await jm("channel.add", { kind, name: String(name.value || "").trim(), device: dev ? dev.value || "" : undefined });
    if (r.ok) closeModal();
  };
  modal(h("h2", { text: "Add channel" }), field("Type", "", kindDd), field("Name", "", name), devBox,
    actions(button("Cancel", closeModal), button("Add", submit, { appearance: "primary" })));
}
function openEditChannel(c) {
  let color = c.color, ic = c.icon;
  const name = textInput({ value: c.name, label: "Name", maxlength: 32 });
  const sw = h("div", { class: "swatches" });
  const ics = h("div", { class: "icons" });
  const draw = () => {
    sw.replaceChildren(...COLORS.map((col) => h("button", { class: "swatch" + (col === color ? " on" : ""), style: { background: col }, "aria-label": col, onclick: () => { color = col; draw(); } })));
    ics.replaceChildren(...CH_ICONS.map((n) => h("button", { class: n === ic ? "on" : "", "aria-label": n, title: n, onclick: () => { ic = n; draw(); } }, icon(n))));
  };
  draw();
  const dev = c.kind === "input" ? devicePicker("capture", c.device, { noneLabel: "No device" }) : c.kind === "loopback" ? devicePicker("render", c.device, { noneLabel: "No device", exclude: [S.model.sink, S.status.monitorDevice, S.model.streamDevice] }) : null;
  const trimOut = h("b", { text: (c.trim > 0 ? "+" : "") + c.trim.toFixed(1) + " dB" });
  const trim = h("input", { type: "range", min: -24, max: 24, step: 0.5, value: c.trim, oninput: (e) => { const v = Number(e.target.value); trimOut.textContent = (v > 0 ? "+" : "") + v.toFixed(1) + " dB"; } });
  const save = async () => {
    const args = { id: c.id, name: String(name.value || "").trim(), color, icon: ic, trim: Number(trim.value) };
    if (dev) args.device = dev.value || "";
    const r = await jm("channel.update", args);
    if (r.ok) closeModal();
  };
  modal(h("h2", { text: "Edit channel" }), field("Name", "", name), field("Color", "", sw), field("Icon", "", ics),
    dev ? field("Device", "", dev) : null,
    field("Input trim", "Boost or cut the signal before the effects.", h("div", { class: "row-flex" }, trim, trimOut)),
    actions(button("Cancel", closeModal), button("Save", save, { appearance: "primary" })));
}
// ============================================================================ settings window
// One window, a page per topic, picked from the list on the left (like Discord, Wave Link or Windows Settings).
// Every change applies right away; there's no Save. Hardware controls lives here too.
const SETTINGS_PAGES = [
  { id: "devices", name: "Devices", ic: "speaker", lead: "Where sound comes from and where each mix goes." },
  { id: "audio", name: "Audio", ic: "wave", lead: "How the mixer processes sound." },
  { id: "controls", name: "Hardware controls", ic: "knobs", lead: "Faders, buttons and knobs on your gear, mapped to the mixer." },
  { id: "general", name: "General", ic: "gear", lead: "Startup and how new apps are handled." },
  { id: "lights", name: "Lights", ic: "bulb", lead: "" },
  { id: "cams", name: "Cameras", ic: "camera", lead: "" },
  { id: "obs", name: "OBS", ic: "record", lead: "" },
  { id: "backup", name: "Backup", ic: "save", lead: "Your whole setup as one file." },
  { id: "plugins", name: "Plugins", ic: "plug", lead: "Where VST3 effects are found." },
  { id: "about", name: "About", ic: "info", lead: "" },
];
/** A setting: name and explanation on the left, its control on the right. */
function srow(label, hint, control, { wide = false } = {}) {
  return h("div", { class: "srow" + (wide ? " wide" : "") },
    h("div", { class: "stext" }, h("div", { class: "sname", text: label }), hint ? h("div", { class: "shint", text: hint }) : null),
    control ? h("div", { class: "sctl" }, control) : null);
}
const sgroup = (title, ...rows) => h("section", { class: "sgroup" }, title ? h("h4", { text: title }) : null, ...rows.filter(Boolean));
function openSettings(tab) {
  if (typeof tab === "string") settingsTab = tab;
  settingsOpen = true;
  $("modal").classList.add("settings-win");
  renderSettings();
}
function renderSettings() {
  if (!settingsOpen) return;
  if (!SETTINGS_PAGES.some((p) => p.id === settingsTab)) settingsTab = "devices";
  // Hardware controls listens to your devices only while its page is showing.
  if (settingsTab === "controls" && !ctl) { ctl = { log: [], learn: null, waiting: false, session: null, edit: null, hit: null }; call({ cmd: "midi.monitor", on: true }); }
  if (settingsTab !== "controls" && ctl) { ctl = null; call({ cmd: "midi.monitor", on: false }); call({ cmd: "midi.learn", on: false }); }
  const prev = $("modal").querySelector(".spage");
  const scroll = prev && prev.dataset.tab === settingsTab ? prev.scrollTop : 0;
  const page = SETTINGS_PAGES.find((p) => p.id === settingsTab);
  const nav = h("nav", { class: "snav", "aria-label": "Settings" }, h("div", { class: "stitle", text: "Settings" }),
    ...SETTINGS_PAGES.map((p) => h("button", { class: "stab" + (p.id === settingsTab ? " on" : ""), "aria-current": p.id === settingsTab ? "page" : null,
      onclick: () => { settingsTab = p.id; pref.set("settingsTab", p.id); renderSettings(); } }, icon(p.ic), h("span", { text: p.name }))));
  const body = h("div", { class: "spage", "data-tab": settingsTab },
    h("header", { class: "shead" }, h("div", {}, h("h3", { text: page.name }), null),
      iconButton("x", "Close settings", closeModal)),
    h("div", { class: "sbody" }, ...settingsPage(settingsTab)));
  modal(h("div", { class: "swin" }, nav, body));
  body.scrollTop = scroll;
}
function settingsPage(id) {
  const m = S.model, st = S.status;
  const set = (role) => (v) => jm("device.set", { role, id: v || "" });
  const toggle = (on, cb, label) => fswitch(on, cb, label);
  if (id === "devices") {
    return [
      sgroup("Inputs and outputs",
        srow("Apps play into", "A device nobody listens to directly. Apps play into it and the mixer picks each one up from there." + (st.sink === "notDefault" ? " It isn't the Windows default yet." : ""),
          h("div", { class: "row-flex" }, devicePicker("render", m.sink, { noneLabel: "Not set" }, set("sink")),
            button("Make default", () => jm("sink.makeDefault").then((r) => r.ok && toast("Default output changed")), { disabled: st.sink === "ok" })), { wide: true }),
        srow("Me (what you hear)", "Your headphones or speakers.", devicePicker("render", m.monitorDevice, { noneLabel: "Windows default" }, set("monitor")), { wide: true }),
        srow("Stream (what OBS and Discord hear)", "Pick CABLE Input here, then CABLE Output as the microphone in OBS, Discord or Zoom.", devicePicker("render", m.streamDevice, { noneLabel: "None" }, set("stream")), { wide: true })),
      sgroup("",
        srow("Set it all up again", "The setup guide walks through these one at a time, with a test sound and a mic check.", button("Run setup again", () => openWizard("welcome"))),
        h("div", { class: "credit" }, h("span", { text: "VB-CABLE is a free virtual cable by VB-Audio Software (donationware), bundled with their permission." }),
          button("Support VB-Audio", () => jm("open.vbaudio"), { appearance: "subtle" }))),
    ];
  }
  if (id === "audio") {
    const latency = dropdown([{ value: "0", text: "Low" }, { value: "1", text: "Normal" }, { value: "2", text: "Safe" }], String(m.latency), (v) => jm("settings", { latency: Number(v) }), { label: "Latency" });
    return [sgroup("Processing",
      srow("Latency", "Low is quickest. Use Safe if you hear crackles or dropouts.", latency),
      srow("Clip guard", "Soft-limits every output so loud peaks don't distort.", toggle(m.clipGuard, (v) => jm("settings", { clipGuard: v }), "Clip guard")))];
  }
  if (id === "controls") return controlsBody();
  if (id === "general") {
    return [sgroup("Startup",
      srow("Start with Windows", "Opens in the tray when you sign in.", toggle(st.autostart, (v) => jm("autostart", { on: v }), "Start with Windows"))),
      sgroup("Apps",
        srow("Ask where new apps go", "When an app plays sound for the first time, offer to send it to a channel.", toggle(m.askNewApps !== false, (v) => jm("settings", { askNewApps: v }), "Ask where new apps go")))];
  }
  if (id === "backup") {
    return [sgroup("Profile",
      srow("Export", "Saves channels, apps, levels, effects with their settings, mappings and presets. Keep it in OneDrive or Google Drive, or move it to another PC.", button("Export profile...", () => jm("profile.export"), { ic: "save" })),
      srow("Import", "Replaces your current setup. It's backed up first.", button("Import profile...", () => confirmBox("Import a profile?", "It replaces your channels, effects and presets. Your current setup is backed up first.", "Choose file", () => jm("profile.import")), { ic: "output" })))];
  }
  if (id === "lights") return studioUi().lightsPage();
  if (id === "obs") return studioUi().obsPage();
  if (id === "cams") return studioUi().camPage();
  if (id === "plugins") {
    const folderIn = textInput({ placeholder: "D:\\Plugins\\VST3", label: "Plugin folder" });
    const addFolder = async () => { const v = String(folderIn.value || "").trim(); if (!v) return; const r = await jm("plugin.folders", { folders: [...m.pluginFolders, v] }); if (r.ok) { await jm("plugin.scan"); renderSettings(); } };
    return [sgroup("VST3 folders",
      srow("Always scanned", "C:\\Program Files\\Common Files\\VST3. Windows only lets administrators change it.", null),
      ...m.pluginFolders.map((f) => srow(f, "", iconButton("trash", "Remove folder", async () => { await jm("plugin.folders", { folders: m.pluginFolders.filter((x) => x !== f) }); renderSettings(); }))),
      srow("Add a folder", "Only add folders you trust. Each new plugin is checked in a separate process before it's used.", h("div", { class: "row-flex" }, folderIn, button("Add", addFolder, { ic: "plus" })), { wide: true }))];
  }
  // about
  return [sgroup("",
    h("div", { class: "sabout" }, h("div", { class: "logo" }, icon("bars")), h("div", {}, h("div", { class: "sname", text: "Jimmy Mixer" }), h("div", { class: "shint", text: S.version || "" }))),
    srow("Open-source parts", "JUCE, RNNoise, SDL, Microsoft Fluent UI and VB-CABLE. Their licenses are in THIRD-PARTY-NOTICES.txt in the install folder.", null))];
}
/** VB-CABLE's playback side, if it's installed. */
function cableInput() { return (S.devices.render || []).find((d) => /cable input/i.test(d.name) && /vb-audio/i.test(d.name)); }
/** An output nobody is likely listening to: Steam Streaming Speakers, unused digital or HDMI/DisplayPort audio. */
function silentOutputGuess() {
  const used = new Set([S.status.monitorDevice, S.model.monitorDevice, S.model.streamDevice].filter(Boolean));
  const free = (S.devices.render || []).filter((d) => !used.has(d.id) && !d.default && !/cable|vb-audio|voicemeeter/i.test(d.name));
  const rank = [/steam streaming speakers/i, /s\/?pdif|digital output|optical/i, /hdmi|displayport|display audio|high definition audio/i];
  for (const re of rank) { const d = free.find((x) => re.test(x.name)); if (d) return d; }
  return null;
}
// ============================================================================ multitrack inputs
// Interfaces like the RØDECaster send many channels at once (the main mix, each mic, ...). Picking the
// mic's own channel keeps everything else (game audio, music) out of the Mic channel.
let probeView = null; // { device, bars: [], el }
function hwChannelPicker(c) {
  const dev = (S.devices.capture || []).find((d) => d.id === c.device);
  const n = dev ? dev.channels || 2 : 2;
  if (n <= 2) return null;
  const opts = [{ value: "", text: `All ${n} channels mixed together` }];
  for (let i = 1; i <= n; i++) opts.push({ value: String(i), text: `Channel ${i} (mono)` });
  for (let i = 1; i < n; i += 2) opts.push({ value: `${i}-${i + 1}`, text: `Channels ${i} and ${i + 1} (stereo)` });
  const bars = h("div", { class: "probe hidden" });
  const box = h("div", { class: "field" }, h("label", { text: "Hardware channel" }),
    dropdown(opts, c.inputs || "", (v) => jm("channel.update", { id: c.id, inputs: v }), { label: "Hardware channel", cls: "wide" }),
    h("div", { class: "row-flex" }, button("Find my mic", () => {
      bars.classList.remove("hidden");
      probeView = { device: c.device, channel: c.id, bars: [], el: bars, n };
      bars.replaceChildren(h("div", { class: "hint", text: "Talk, then click the bar that moves." }),
        ...Array.from({ length: n }, (_, i) => {
          const fill = h("i");
          const b = h("button", { class: "pbar", title: `Use channel ${i + 1}`, onclick: () => { jm("channel.update", { id: c.id, inputs: String(i + 1) }); jm("input.probe", { device: "" }); probeView = null; } }, h("span", { text: String(i + 1) }), h("div", { class: "pm" }, fill));
          probeView.bars.push(fill);
          return b;
        }));
      jm("input.probe", { device: c.device });
    }, { ic: "mic" })),
    bars);
  return box;
}
function onProbe(d) {
  if (!probeView || d.device !== probeView.device || !probeView.el.isConnected) return;
  (d.peaks || []).forEach((p, i) => { const f = probeView.bars[i]; if (f) f.style.width = (peakToPos(p) * 100).toFixed(1) + "%"; });
}

// ============================================================================ hardware controllers (MIDI)
var ctl = null; // { log, learn: null | msg, waiting, session: { added } | null, edit: { index, map } | null, hit, sig } (var: closeModal reads it and is declared earlier)
const ACTIONS = [["level", "Volume (fader or knob)"], ["mute", "Mute"], ["preset", "Apply preset"], ["fx", "Effects on/off"], ["switch", "Output switch"]];
const ctlName = (m) => {
  if (m.type === "usb") return `Fader (USB channel ${m.number})`;
  if (m.type === "usbmute") return `Mute button (USB channel ${m.number})`;
  if (m.type === "axis") return `Axis ${m.number + 1}`;
  if (m.type === "button") return m.number >= 1000 ? `D-pad ${["up", "right", "down", "left"][(m.number - 1000) % 4]}` : `Button ${m.number + 1}`;
  if (m.type === "osc" || m.type === "serial") return m.address || "?";
  return `${m.type === "note" ? "Note" : "CC"} ${m.number}, channel ${m.channel}`;
};
const listText = (a) => (a.length <= 2 ? a.join(" and ") : `${a.slice(0, -1).join(", ")} and ${a[a.length - 1]}`);
function describeMap(mm) {
  const ids = (mm.target || "").split(",").filter(Boolean);
  const mxs = (mm.mix || "").split(",").filter(Boolean);
  const mixNames = mxs.includes("all") || !mxs.length && mm.action === "mute" ? "every mix" : listText(mxs.map((m) => (mixList().find((x) => x.id === m) || { name: m }).name));
  const who = listText(ids.map((id) => (id === "__master" ? "the output" : (S.model.channels.find((x) => x.id === id) || { name: "?" }).name)));
  if (mm.action === "level") return `Volume: ${who} in ${mixNames || "Me"}`;
  if (mm.action === "mute") return `Mute: ${who} in ${mixNames}`;
  if (mm.action === "preset") return `Preset: ${(S.presets.find((p) => p.id === ids[0]) || { name: "?" }).name}`;
  if (mm.action === "fx") return `Effects on/off: ${who}`;
  return "Output switch";
}
/** A column of checkboxes. box.values() gives the ticked values in order. */
function checkList(opts, selected, label) {
  const set = new Set(selected);
  const box = h("div", { class: "checks", role: "group", "aria-label": label },
    ...opts.map((o) => {
      const cb = fcheck(set.has(o.value), (on) => (on ? set.add(o.value) : set.delete(o.value)), o.text);
      const name = h("span", { text: o.text, onclick: () => { cb.checked = !cb.checked; cb.dispatchEvent(new Event("change")); } });
      return h("div", { class: "check" }, cb, name);
    }));
  box.values = () => opts.map((o) => o.value).filter((v) => set.has(v));
  return box;
}
/** Controllers that aren't MIDI: game controllers (automatic), OSC and serial (off until turned on here). */
function connectionsSection() {
  const c = S.controls || {};
  const m = S.model;
  // OSC
  const oscOn = m.oscPort > 0;
  const port = textInput({ value: String(m.oscPort || 9000), label: "OSC port", maxlength: 5 });
  port.classList.add("port");
  const applyOsc = (on, lan) => jm("controls.set", { oscPort: on ? Number(port.value) || 9000 : 0, oscLan: lan }).then((r) => { if (!r.ok) toast(r.error, true); });
  // Serial
  const ports = c.serial || [];
  const picked = new Set(m.serialPorts || []);
  const baud = dropdown([9600, 19200, 38400, 57600, 115200, 230400].map((b) => ({ value: String(b), text: `${b} baud` })), String(m.serialBaud || 115200), (v) => jm("controls.set", { serialBaud: Number(v) }), { label: "Speed" });
  return [
    sgroup("Game controllers, joysticks and button boxes",
      srow(c.pads ? "Ready" : "Not available in this build", c.pads ? "Plug one in and it appears under Connected. Click Add a control, then move a stick or press a button. Works while a game has focus." : "", null)),
    sgroup("OSC: phone and tablet apps, Wi-Fi boards",
      srow("Listen for OSC", c.osc && c.osc !== "Off" ? c.osc : "Off. Apps like TouchOSC send to this PC's address and a port. Faders send 0 to 1, buttons 0 or 1.",
        h("div", { class: "row-flex" }, port, button(oscOn ? "Apply" : "Turn on", () => applyOsc(true, m.oscLan), { appearance: oscOn ? "secondary" : "primary" }),
          oscOn ? button("Turn off", () => applyOsc(false, m.oscLan), { appearance: "subtle" }) : null)),
      srow("Allow phones and tablets on my home network", "Off: only apps on this PC. On: devices on your home network too (never the internet). Windows may ask about the firewall: allow Private networks only.",
        fswitch(m.oscLan, (lan) => applyOsc(oscOn, lan), "Allow phones and tablets on my home network"))),
    sgroup("Serial: Arduino and other boards",
      ...(ports.length
        ? ports.map((p) => srow(p.name, p.state ? p.state : picked.has(p.port) ? "Opening..." : "Not used",
            fswitch(picked.has(p.port), (on) => { on ? picked.add(p.port) : picked.delete(p.port); jm("controls.set", { serialPorts: [...picked] }); }, p.name)))
        : [srow("No COM ports found", "Plug in your board. It shows up here within a few seconds.", null)]),
      srow("Speed", "Match the board's Serial.begin(). Each line it sends is one control: \"knob1 512\" (0 to 1023), \"fader 0.5\", or \"btn1 1\" and \"btn1 0\". Only the ports you switch on are opened, so printers and other serial devices are left alone.", baud)),
  ];
}
function openControllers() { openSettings("controls"); }
function closeControllers() { closeModal(); }
function drawControllers() { if (ctl && settingsOpen && settingsTab === "controls") renderSettings(); }
/** What kind of physical control a mapping listens to, for its icon. */
function ctlKind(m) {
  if (m.type === "usb" || m.type === "axis") return "sliders";
  if (m.type === "usbmute" || m.type === "button" || m.type === "note") return "button";
  if (m.type === "osc") return "wave";
  if (m.type === "serial") return "plug";
  return "knob";
}
const sameCtl = (a, b) => a && b && a.device === b.device && a.type === b.type && Number(a.channel || 0) === Number(b.channel || 0) && Number(a.number || 0) === Number(b.number || 0) && (a.address || "") === (b.address || "");
/** Small labelled chips for the channels and mixes a mapping drives. */
function mapChips(mm) {
  const ids = (mm.target || "").split(",").filter(Boolean);
  const mxs = (mm.mix || "").split(",").filter(Boolean);
  const chips = [];
  if (mm.action === "level" || mm.action === "mute" || mm.action === "fx")
    for (const id of ids) {
      const c = S.model.channels.find((x) => x.id === id);
      chips.push(h("span", { class: "cchip", style: { "--ch": c ? c.color : "#7c8cff" } }, h("i", { class: "dot" }), id === "__master" ? "Output" : c ? c.name : "?"));
    }
  if (mm.action === "level" || mm.action === "mute") {
    const names = mxs.includes("all") || !mxs.length && mm.action === "mute" ? ["Every mix"] : mxs.map((m) => (mixList().find((x) => x.id === m) || { name: m }).name);
    for (const n of names.length ? names : ["Me"]) chips.push(h("span", { class: "mchip" }, n));
  }
  return chips.length ? h("div", { class: "chips" }, ...chips) : null;
}
const ACTION_NAMES = Object.fromEntries(ACTIONS);
/** The new or edited control's form. m: the physical control; edit: { index, map } when editing. */
function mapForm(m, edit) {
  const cur = edit ? edit.map : null;
  let action = cur ? cur.action : m.type === "usb" || m.type === "axis" || ((m.type === "cc" || m.type === "osc" || m.type === "serial") && m.value > 1 && m.value < 127) ? "level" : "mute";
  const form = h("div");
  const drawForm = () => {
    const chOpts = [...S.model.channels.map((c) => ({ value: c.id, text: c.name })), { value: "__master", text: "Mix output (master)" }];
    const mixOpts = mixList().map((x) => ({ value: x.id, text: x.name }));
    const keep = cur && cur.action === action;
    const curIds = keep ? (cur.target || "").split(",").filter(Boolean) : null;
    const curMx = keep ? (cur.mix || "").split(",").filter(Boolean) : null;
    const fields = [field("When I use it", "", dropdown(ACTIONS.map(([v, t]) => ({ value: v, text: t })), action, (v) => { action = v; drawForm(); }, { label: "Action", cls: "wide" }))];
    form.ch = form.mx = form.ps = null;
    if (action === "level" || action === "mute" || action === "fx")
      fields.push(field("Channels", "Tick as many as you like. They all follow this control.", (form.ch = checkList(action === "fx" ? chOpts.slice(0, -1) : chOpts, curIds || [(S.model.channels[0] || {}).id], "Channels"))));
    if (action === "level" || action === "mute")
      fields.push(field("Mixes", action === "level" ? "Tick Me and Stream to move both together." : "Tick every mix to mute it everywhere.",
        (form.mx = checkList(mixOpts, curMx ? (curMx.includes("all") ? mixOpts.map((o) => o.value) : curMx) : action === "mute" ? mixOpts.map((o) => o.value) : ["monitor"], "Mixes"))));
    if (action === "preset") fields.push(field("Preset", "", (form.ps = dropdown(S.presets.map((p) => ({ value: p.id, text: p.name })), keep && cur.target ? cur.target : (S.presets[0] || {}).id, null, { label: "Preset", cls: "wide" }))));
    form.replaceChildren(...fields);
  };
  drawForm();
  form.value = () => {
    const chs = form.ch ? form.ch.values() : [];
    const mxs = form.mx ? form.mx.values() : [];
    if (form.ch && !chs.length) { toast("Tick at least one channel"); return null; }
    if (form.mx && !mxs.length) { toast("Tick at least one mix"); return null; }
    const everyMix = form.mx && mxs.length === mixList().length;
    return { device: m.device, type: m.type, channel: m.channel, number: m.number, address: m.address || "", action, target: action === "preset" ? form.ps && form.ps.value : chs.join(","), mix: everyMix ? "all" : mxs.join(",") };
  };
  return form;
}
function startLearn() { ctl.waiting = true; ctl.learn = null; call({ cmd: "midi.learn", on: true }); drawControllers(); }
function stopLearn() { ctl.waiting = false; ctl.learn = null; ctl.session = null; ctl.edit = null; call({ cmd: "midi.learn", on: false }); ctl.sig = ""; drawControllers(); }
async function removeMap(i) {
  const mm = (S.model.midiMaps || [])[i];
  const r = await jm("midi.unmap", { index: i });
  if (r.ok && mm) toast(`Removed: ${describeMap(mm)}`, false, { label: "Undo", run: () => jm("midi.map", { map: mm, at: i }) });
}
/** The Hardware controls page. */
function controlsBody() {
  const devs = S.midiDevices || [];
  const busy = S.midiBusy || [];
  const maps = S.model.midiMaps || [];
  const body = [
    h("div", { class: "sfound" + (devs.length ? "" : " none") }, h("span", { class: "dot" }), h("span", { text: devs.length ? `Connected: ${devs.join(", ")}` : "Nothing connected" })),
    busy.length ? h("p", { class: "wiz-warn", text: `${busy.join(", ")} is in use by another app. Close that app and it connects by itself.` }) : null];
  const sess = ctl.session;
  if (ctl.learn) {
    // A control was touched: say what it should do.
    const m = ctl.learn;
    const edit = ctl.edit;
    const form = mapForm(m, edit);
    const save = async (more) => {
      const map = form.value();
      if (!map) return;
      const r = await jm("midi.map", edit ? { map, replace: edit.index } : { map });
      if (!r.ok || !ctl) return;
      ctl.sig = "";
      if (edit) { toast("Control updated"); stopLearn(); return; }
      ctl.session = { added: [...(sess ? sess.added : []), map] };
      if (more) startLearn(); else stopLearn();
    };
    const n = (sess ? sess.added.length : 0) + 1;
    body.push(h("section", { class: "sgroup learn" },
      h("div", { class: "lhead" }, h("span", { class: "ltile" }, icon(ctlKind(m))),
        h("div", {}, h("div", { class: "sname", text: edit ? "Edit control" : `Control ${n}: ${ctlName(m)}` }), h("div", { class: "shint", text: `On ${m.device}` }))),
      h("div", { class: "sform" }, form,
        edit
          ? actions(button("Cancel", stopLearn), button("Use a different control", () => { ctl.learn = null; ctl.waiting = true; call({ cmd: "midi.learn", on: true }); drawControllers(); }, { ic: "learn" }), button("Save", () => save(false), { appearance: "primary", ic: "check" }))
          : actions(button(sess ? "Skip this one" : "Cancel", () => (sess ? startLearn() : stopLearn())), button("Save, I'm done", () => save(false)), button("Save and add another", () => save(true), { appearance: "primary", ic: "plus" })))));
  } else if (ctl.waiting) {
    // Listening for the next control. Keeps going until "I'm done".
    const added = sess ? sess.added : [];
    body.push(h("section", { class: "sgroup learn" },
      h("div", { class: "listen" },
        h("span", { class: "pulse" }, icon("learn")),
        h("div", { class: "ltext" },
          h("div", { class: "sname", text: ctl.edit ? "Touch the control you want to use instead" : added.length ? `Saved ${added.length}. Want to add another?` : "Touch a control on your device" }),
          h("div", { class: "shint", text: ctl.edit ? "Press, move or turn it now." : added.length ? "Press, move or turn the next fader, knob or button. Or click I'm done." : "Press, move or turn the fader, knob or button you want to use." })),
        button(ctl.edit ? "Cancel" : "I'm done", stopLearn, { appearance: ctl.edit ? "secondary" : "primary", ic: ctl.edit ? null : "done" })),
      added.length ? h("div", { class: "added" }, ...added.map((mm) => h("div", { class: "addedrow" }, icon("check"), h("span", { text: describeMap(mm) })))) : null));
  }
  if (!ctl.learn) {
    const hit = ctl.hit && Date.now() - ctl.hit.at < 900 ? ctl.hit.msg : null;
    const cards = maps.map((mm, i) => h("div", { class: "mcard" + (hit && sameCtl(hit, mm) ? " hit" : "") },
      h("span", { class: "ltile" }, icon(ctlKind(mm))),
      h("div", { class: "mbody" },
        h("div", { class: "mtitle" }, h("b", { text: ACTION_NAMES[mm.action] ? ACTION_NAMES[mm.action].replace(/ \(.*\)$/, "") : "Control" }), mm.action === "preset" ? h("span", { class: "shint", text: describeMap(mm).replace(/^Preset: /, "") }) : null),
        mapChips(mm),
        h("div", { class: "shint", text: `${ctlName(mm)}${mm.device ? " on " + mm.device : ""}` })),
      h("div", { class: "mact" },
        iconButton("edit", `Edit ${describeMap(mm)}`, () => { ctl.edit = { index: i, map: mm }; ctl.waiting = false; ctl.learn = { ...mm, value: 0 }; drawControllers(); }),
        iconButton("trash", `Remove ${describeMap(mm)}`, () => removeMap(i)))));
    body.push(h("section", { class: "sgroup" },
      h("h4", { class: "hrow" }, h("span", { text: maps.length ? `Your controls (${maps.length})` : "Your controls" }), h("span", { class: "grow" }),
        ctl.waiting ? null : button(maps.length ? "Add controls" : "Add your first control", () => { ctl.session = { added: [] }; startLearn(); }, { appearance: "primary", ic: "plus" })),
      maps.length ? h("div", { class: "mcards" }, ...cards)
        : h("div", { class: "cempty" }, icon("knobs"), h("div", { class: "sname", text: "No controls yet" }))),
      sgroup("What your devices are sending",
        h("div", { class: "midilog flat" }, ...(ctl.log.length ? ctl.log.map((x) => h("div", { text: `${x.device}: ${ctlName(x)} = ${x.value}` })) : [h("span", { class: "hint", text: "Touch a control" })]))),
      ...connectionsSection());
  }
  return body;
}
function onMidi(d) {
  if (!ctl) return;
  ctl.log = [d, ...ctl.log].slice(0, 8);
  if (ctl.learn) return; // don't rebuild the form while it's being filled in
  if (d.learn && ctl.waiting) {
    ctl.waiting = false;
    ctl.learn = d;
    call({ cmd: "midi.learn", on: false });
  }
  else ctl.hit = { msg: d, at: Date.now() };
  drawControllers();
}

// ============================================================================ setup wizard
// First-run guide. One decision per page, the likely answer already picked, every choice applied as soon
// as it's made (so the test sound and the mic meter work right away), and it remembers the page it was on
// (VB-CABLE can need a restart, and setup should pick up where it left off).
const WIZ_STEPS = [
  { id: "welcome", name: "Welcome" },
  { id: "monitor", name: "Headphones" },
  { id: "mic", name: "Microphone" },
  { id: "apps", name: "App sound" },
  { id: "stream", name: "Stream and calls" },
  { id: "done", name: "Finish" },
];
let wiz = null; // { step, heard, cable: { state, detail }, streamChoice, el }
const isCable = (d) => /vb-audio|cable (input|output)/i.test(d.name);
const isVirtualOut = (d) => /vb-audio|cable (input|output)|voicemeeter/i.test(d.name);
function openWizard(stepId) {
  closeModal();
  setupShown = true;
  const i = Math.max(0, WIZ_STEPS.findIndex((s) => s.id === stepId));
  wiz = { step: i, heard: false, hearing: 0, cable: wiz ? wiz.cable : { state: "" }, streamChoice: wiz ? wiz.streamChoice : null, el: null, sig: "" };
  renderWizard(true);
}
function closeWizard() {
  if (wiz && wiz.el) wiz.el.remove();
  wiz = null;
}
function wizGo(i) {
  wiz.step = Math.min(WIZ_STEPS.length - 1, Math.max(0, i));
  wiz.heard = false;
  pref.set("wizStep", WIZ_STEPS[wiz.step].id);
  renderWizard(true);
}
/** Re-render on state changes only when something the current page shows has changed (keeps focus steady). */
function wizOnState() {
  if (!wiz) return;
  const sig = JSON.stringify([S.devices, S.model.sink, S.model.monitorDevice, S.model.streamDevice, S.model.channels.filter((c) => c.kind === "input").map((c) => [c.id, c.device]), S.cableBusy, S.cableBundled]);
  if (sig !== wiz.sig) renderWizard(false);
}
function micChannel() { return S.model.channels.find((c) => c.kind === "input"); }
function monitorChoice() {
  const list = S.devices.render.filter((d) => !isVirtualOut(d) && d.id !== S.model.sink);
  const cur = S.model.monitorDevice || S.status.monitorDevice;
  return { list, cur: list.some((d) => d.id === cur) ? cur : (list.find((d) => d.default) || list[0] || {}).id || "" };
}
function micChoice() {
  const list = S.devices.capture.filter((d) => !isCable(d) && !/voicemeeter/i.test(d.name));
  const mic = micChannel();
  const cur = mic && mic.device;
  return { list, cur: list.some((d) => d.id === cur) ? cur : (list.find((d) => d.default) || list[0] || {}).id || "" };
}
function appsChoice() {
  const mon = S.model.monitorDevice || S.status.monitorDevice;
  const list = S.devices.render.filter((d) => d.id !== mon && !isVirtualOut(d));
  const guess = silentOutputGuess();
  const cur = list.some((d) => d.id === S.model.sink) ? S.model.sink : guess ? guess.id : "";
  return { list, cur, guess };
}
/** A list of devices to pick one from (radio group). extra(d) adds content under the selected row. */
function deviceList(label, items, cur, onPick, { tags = () => [], extra } = {}) {
  const box = h("div", { class: "wiz-list", role: "radiogroup", "aria-label": label });
  const rows = items.map((d) => {
    const on = d.id === cur;
    const row = h("div", { class: "wiz-dev" + (on ? " on" : "") },
      h("button", { class: "wiz-pick", role: "radio", "aria-checked": String(on), tabindex: on || (!cur && d === items[0]) ? "0" : "-1", onclick: () => { if (!on) onPick(d.id); } },
        h("span", { class: "wiz-radio", "aria-hidden": "true" }),
        h("span", { class: "wiz-name", text: d.name }),
        ...tags(d).map((t) => h("span", { class: "wiz-tag" + (t.good ? " good" : ""), text: t.text }))),
      on && extra ? h("div", { class: "wiz-extra" }, extra(d)) : null);
    return row;
  });
  box.append(...rows);
  box.addEventListener("keydown", (e) => { // arrow keys move the choice, like a native radio group
    const d = { ArrowDown: 1, ArrowRight: 1, ArrowUp: -1, ArrowLeft: -1 }[e.key];
    if (!d) return;
    e.preventDefault();
    const i = items.findIndex((x) => x.id === cur);
    const next = items[Math.min(items.length - 1, Math.max(0, i + d))];
    if (next && next.id !== cur) { wiz.focusPick = true; onPick(next.id); }
  });
  return box;
}
const defTag = (d) => (d.default ? [{ text: "Windows default" }] : []);
function wizPage() {
  const id = WIZ_STEPS[wiz.step].id;
  if (id === "welcome") {
    return {
      title: "Let's set up your sound",
      lead: "Four quick picks. The likely answers are already chosen.",
      body: null,
      next: "Start",
    };
  }
  if (id === "monitor") {
    const { list, cur } = monitorChoice();
    if (cur && cur !== S.model.monitorDevice) wizApply("monitor", cur);
    return {
      title: "What do you listen on?",
      lead: "Your headphones or speakers.",
      body: list.length
        ? deviceList("Listening device", list, cur, (devId) => wizApply("monitor", devId), {
            tags: defTag,
            extra: () => h("div", { class: "wiz-test" },
              button("Play test sound", () => { jm("test.tone"); wiz.heard = true; renderWizard(false); }, { ic: "speaker" }),
              h("span", { class: "dim", text: wiz.heard ? "Nothing? Pick another device." : "" })),
          })
        : h("p", { class: "wiz-warn", text: "No playback devices found. Plug in your headphones or speakers. This page updates by itself." }),
      ok: !!cur,
    };
  }
  if (id === "mic") {
    const { list, cur } = micChoice();
    const mic = micChannel();
    if (cur && (!mic || mic.device !== cur)) wizApply("mic", cur);
    return {
      title: "Which microphone?",
      lead: "",
      body: list.length
        ? deviceList("Microphone", list, cur, (devId) => wizApply("mic", devId), {
            tags: defTag,
            extra: () => {
              const m = micChannel();
              const status = h("span", { class: "wiz-hear dim", id: "wizHear", text: "Say something." });
              return h("div", {}, h("div", { class: "wiz-meter" }, m ? h("div", { class: "meter wiz-bar" }, meterEl(m.id + ":in", true)) : null, status), m ? hwChannelPicker(m) : null);
            },
          })
        : h("p", { class: "wiz-warn", text: "No microphones found. Plug one in, or click Next to skip this for now." }),
      ok: true,
    };
  }
  if (id === "apps") {
    const { list, cur, guess } = appsChoice();
    if (cur && cur !== S.model.sink) wizApply("sink", cur);
    return {
      title: "Where should apps play?",
      lead: "Pick an output you never listen to. Each app gets its own fader from there.",
      body: list.length
        ? h("div", {},
            deviceList("Output apps play into", list, cur, (devId) => wizApply("sink", devId), { tags: (d) => [...(guess && d.id === guess.id ? [{ text: "Recommended", good: true }] : []), ...defTag(d)] }),
            null)
        : h("p", { class: "wiz-warn", text: "No spare output. Installing Steam adds one (Steam Streaming Speakers)." }),
      ok: !!cur,
    };
  }
  if (id === "stream") return streamPage();
  // done
  const name = (list, devId) => deviceName(list, devId) || "Not set";
  const mic = micChannel();
  const row = (label, value, step) => h("div", { class: "wiz-sum" }, h("span", { class: "dim", text: label }), h("b", { text: value }),
    h("fluent-button", { appearance: "subtle", size: "small", onclick: () => wizGo(WIZ_STEPS.findIndex((s) => s.id === step)) }, "Change"));
  const cable = cableInput();
  return {
    title: "You're all set",
    lead: "",
    body: h("div", {},
      h("div", { class: "wiz-sums" },
        row("You listen on", name("render", S.model.monitorDevice || S.status.monitorDevice), "monitor"),
        row("Microphone", mic && mic.device ? name("capture", mic.device) : "None", "mic"),
        row("Apps play into", name("render", S.model.sink), "apps"),
        row("Stream mix goes to", S.model.streamDevice ? name("render", S.model.streamDevice) : "Off", "stream")),
      S.model.streamDevice && cable && S.model.streamDevice === cable.id
        ? h("p", { class: "wiz-tip", text: "In OBS, Discord or Zoom, pick \"CABLE Output\" as the mic." })
        : null),
    next: "Start mixing",
    ok: !!S.model.sink,
  };
}
function streamPage() {
  const cable = cableInput();
  const usable = cable && cable.id !== S.model.sink;
  const st = wiz.cable.state;
  const cur = S.model.streamDevice && !(cable && S.model.streamDevice === cable.id) ? S.model.streamDevice : ""; // a stream device the user already picked
  if (wiz.streamChoice === null && (usable || st !== "installed")) wiz.streamChoice = cur ? "keep" : usable ? "cable" : "off";
  let body;
  if (usable) {
    const opts = [{ id: "cable", name: "Send my Stream mix to VB-CABLE" }];
    if (cur) opts.push({ id: "keep", name: `Keep sending it to ${deviceName("render", cur) || "the current device"}` });
    opts.push({ id: "off", name: "I don't stream or use calls" });
    body = h("div", {},
      h("p", { class: "wiz-ok", text: "VB-CABLE is installed." }),
      deviceList("Stream mix", opts, wiz.streamChoice,
        (v) => { wiz.streamChoice = v; renderWizard(false); }, { tags: (d) => (d.id === (cur ? "keep" : "cable") ? [{ text: cur ? "Current" : "Recommended", good: !cur }] : []) }),
      wiz.streamChoice === "cable" ? h("p", { class: "wiz-tip", text: "In OBS, Discord or Zoom, pick \"CABLE Output\" as the mic." }) : null);
  } else if (st === "installed") {
    body = h("div", {},
      h("p", { class: "wiz-ok", text: "VB-CABLE is installed." }),
      h("p", { text: "Restart your PC to finish. Setup continues from here." }));
  } else {
    const busy = S.cableBusy || st === "busy";
    const msg = { cancelled: ["wiz-warn", "Not installed: the Windows prompt was declined. You can try again."], untrusted: ["wiz-err", wiz.cable.detail], failed: ["wiz-err", wiz.cable.detail], missing: ["wiz-warn", wiz.cable.detail] }[st];
    body = h("div", {},
      cur ? h("p", { class: "wiz-ok", text: `Your Stream mix goes to ${deviceName("render", cur) || "a device you picked"}. That keeps working.` }) : null,
      null,
      S.cableBundled
        ? h("div", { class: "wiz-install" },
            button(busy ? "Installing..." : "Install VB-CABLE", () => {
              wiz.cable = { state: "busy" };
              renderWizard(false);
              jm("cable.install").then((r) => { if (!r.ok && wiz) { wiz.cable = { state: "" }; renderWizard(false); } });
            }, { appearance: "primary", disabled: busy }),
            h("div", { class: "dim" },
              h("p", { text: "Windows asks twice:" }),
              h("ol", {}, h("li", { text: "\"Do you want to allow this app to make changes?\" Click Yes. It should say Verified publisher: Vincent Burel." }),
                h("li", { text: "\"Would you like to install this device software?\" Click Install." }))))
        : h("div", { class: "wiz-install" }, button("Get VB-CABLE from vb-audio.com", () => jm("open.vbaudio"), { ic: "open" }),
            null),
      msg ? h("p", { class: msg[0], text: msg[1] }) : null,
      null);
  }
  return { title: "Stream and calls", lead: "Optional. A separate mix for OBS, Discord or Zoom.", body, ok: !(S.cableBusy || st === "busy") };
}
async function wizApply(kind, devId) {
  if (!wiz) return;
  if (kind === "mic") {
    const mic = micChannel();
    await jm(mic ? "channel.update" : "channel.add", mic ? { id: mic.id, device: devId } : { kind: "input", name: "Mic", device: devId });
  } else {
    await jm("device.set", { role: kind, id: devId });
  }
  wiz.heard = false;
}
async function wizNext() {
  const id = WIZ_STEPS[wiz.step].id;
  if (id === "stream") {
    const cable = cableInput();
    const want = wiz.streamChoice === "keep" ? S.model.streamDevice : cable && cable.id !== S.model.sink && wiz.streamChoice === "cable" ? cable.id : wiz.streamChoice === null && !cable ? S.model.streamDevice || "" : "";
    if (want !== (S.model.streamDevice || "")) { const r = await jm("device.set", { role: "stream", id: want }); if (!r.ok) return; }
    if (want) pref.set("cableOfferDone", true);
  }
  if (id === "done") {
    // Apps follow Windows' default output, so the app output becomes the default now (Monitor is always an
    // explicit device, so this can't loop the mix back into itself).
    if (S.model.sink && S.status.sink !== "ok") await jm("sink.makeDefault");
    await jm("setup.done");
    pref.set("wizStep", "welcome");
    closeWizard();
    toast("Setup complete");
    return;
  }
  wizGo(wiz.step + 1);
}
function renderWizard(stepChanged) {
  if (!wiz || !S) return;
  wizOnStateSig();
  const pg = wizPage();
  if (!wiz.el) { wiz.el = h("div", { class: "wiz", role: "dialog", "aria-modal": "true", "aria-labelledby": "wizTitle" }); document.body.append(wiz.el); }
  const steps = h("ol", { class: "wiz-steps" }, ...WIZ_STEPS.map((s, i) => h("li", { class: i < wiz.step ? "done" : i === wiz.step ? "cur" : "", "aria-current": i === wiz.step ? "step" : null },
    h("span", { class: "wiz-num", text: i < wiz.step ? "" : String(i + 1) }, i < wiz.step ? icon("check") : null), h("span", { text: s.name }))));
  const title = h("h1", { id: "wizTitle", tabindex: "-1", text: pg.title });
  const last = wiz.step === WIZ_STEPS.length - 1;
  const nextBtn = button(pg.next || (last ? "Finish" : "Next"), wizNext, { appearance: "primary", disabled: pg.ok === false });
  wiz.el.replaceChildren(
    h("aside", { class: "wiz-side" }, h("div", { class: "wiz-brand" }, icon("bars"), h("span", { text: "Jimmy Mixer setup" })), steps),
    h("section", { class: "wiz-main" },
      h("div", { class: "wiz-body" }, h("div", { class: "wiz-count dim", text: `Step ${wiz.step + 1} of ${WIZ_STEPS.length}` }), title, pg.lead ? h("p", { class: "wiz-lead", text: pg.lead }) : null, pg.body),
      h("footer", { class: "wiz-foot" },
        !last ? button("Set up later", () => { closeWizard(); }, { appearance: "subtle", title: "Close setup. It opens again next time, on this page." }) : h("span"),
        h("span", { class: "grow" }),
        wiz.step > 0 ? button("Back", () => wizGo(wiz.step - 1)) : null,
        nextBtn)));
  if (stepChanged) setTimeout(() => title.focus(), 0);
  else if (wiz.focusPick) { wiz.focusPick = false; const p = wiz.el.querySelector('.wiz-pick[aria-checked="true"]'); if (p) p.focus(); }
}
function wizOnStateSig() {
  wiz.sig = JSON.stringify([S.devices, S.model.sink, S.model.monitorDevice, S.model.streamDevice, S.model.channels.filter((c) => c.kind === "input").map((c) => [c.id, c.device]), S.cableBusy, S.cableBundled]);
}
function wizCable(d) { // "cable" event: the VB-CABLE setup finished
  if (!wiz) return;
  wiz.cable = { state: d.result, detail: d.detail };
  if (d.result === "installed") wiz.streamChoice = null; // pick "send to VB-CABLE" once it shows up
  if (d.result === "installed") pref.set("wizStep", "stream");
  renderWizard(false);
}
/** "Hearing you" once the mic has been above -50 dBFS for a moment. */
function wizMeters(m) {
  if (!wiz || WIZ_STEPS[wiz.step].id !== "mic") return;
  const mic = micChannel();
  const v = mic && m.ch && m.ch[mic.id] ? m.ch[mic.id][0] : 0;
  wiz.hearing = v > 0.003 ? Math.min(20, wiz.hearing + 1) : Math.max(0, wiz.hearing - 1);
  const el = document.getElementById("wizHear");
  if (el && wiz.hearing > 6 && !el.classList.contains("good")) { el.textContent = "Hearing you. Sounds good."; el.classList.add("good"); el.classList.remove("dim"); }
}

// ============================================================================ menu / toast
let openMenuEl = null;
function closeMenu() { if (openMenuEl) { openMenuEl.remove(); openMenuEl = null; } }
/** items: [icon, label, fn, class] | null (divider) | { header }; items without fn are skipped */
function menu(e, items) {
  e.stopPropagation();
  const t = e.currentTarget && e.currentTarget.getBoundingClientRect ? e.currentTarget : null;
  const anchor = t ? t.getBoundingClientRect() : null;
  closeMenu();
  const m = h("div", { class: "menu", role: "menu" });
  for (const it of items) {
    if (!it) { if (m.lastChild && m.lastChild.tagName !== "HR") m.append(h("hr")); continue; }
    if (it.header) { m.append(h("div", { class: "mh", text: it.header })); continue; }
    const [ic, label, fn, cls] = it;
    if (!fn) continue;
    m.append(h("button", { class: cls || "", role: "menuitem", onclick: () => { closeMenu(); fn(); } }, ic ? icon(ic) : h("span", { class: "noi" }), label));
  }
  if (m.lastChild && m.lastChild.tagName === "HR") m.lastChild.remove();
  document.body.append(m);
  const r = m.getBoundingClientRect();
  let x = anchor ? anchor.left : e.clientX, y = anchor ? anchor.bottom + 4 : e.clientY + 6;
  if (anchor && y + r.height > innerHeight - 8) y = anchor.top - r.height - 4;
  m.style.left = Math.max(8, Math.min(x, innerWidth - r.width - 8)) + "px";
  m.style.top = Math.max(8, Math.min(y, innerHeight - r.height - 8)) + "px";
  openMenuEl = m;
  const first = m.querySelector("button");
  if (first) first.focus();
}
document.addEventListener("mousedown", (e) => { if (openMenuEl && !openMenuEl.contains(e.target)) closeMenu(); });
function toast(text, err = false, act) {
  const t = h("div", { class: "toast" + (err ? " err" : "") + (act ? " act" : "") }, h("span", { text }),
    act ? h("button", { class: "tact", onclick: () => { t.remove(); act.run(); } }, act.label) : null);
  $("toasts").append(t);
  setTimeout(() => t.remove(), act ? 6000 : err ? 5000 : 2600);
}

// ============================================================================ preview mode (plain browser, no engine)
// Lets the page be opened in a normal browser for design work. Never used inside the app.
const mock = (() => {
  const listeners = {};
  const vv = { state: "idle", speed: /[?&]voicefast\b/.test(location.search) ? 10 : 1, vibe: "podcast", mic: "unknown" };
  const vnow = () => (performance.now() / 1000) * vv.speed;
  function mockVoice(r) {
    const t = vnow();
    const tick = () => {
      if (vv.state === "recording" && t - vv.t0 >= vv.total) { vv.secs = vv.total; vv.state = "analyzing"; vv.until = t + 1.2 * vv.speed; }
      if (vv.state === "analyzing" && t >= vv.until) vv.state = vv.secs < 8 ? "failed" : "ready";
    };
    tick();
    const presetOf = (id, name) => {
      const b = (st.builtins || []).find((x) => x.id === id);
      if (!b) return {};
      const d = Object.fromEntries(b.params.map((p) => [p.id, p.def]));
      return { ...d, ...(((b.presets || []).find((p) => p.name === name) || {}).params || {}) };
    };
    switch (r.cmd) {
      case "voice.record": Object.assign(vv, { state: "recording", t0: t, total: r.seconds || 30, channel: r.channel, secs: 0, play: null, vibe: r.vibe || vv.vibe, mic: r.mic || vv.mic }); return { ok: true };
      case "voice.stop": if (vv.state === "recording") { vv.secs = t - vv.t0; vv.state = "analyzing"; vv.until = t + 1.2 * vv.speed; } return { ok: true };
      case "voice.analyze": if (r.vibe) vv.vibe = r.vibe; if (r.mic) vv.mic = r.mic; vv.state = "analyzing"; vv.until = t + 0.6 * vv.speed; return { ok: true };
      case "voice.discard": Object.assign(vv, { state: "idle", play: null }); return { ok: true };
      case "voice.status": {
        const o = { ok: true, state: vv.state, channel: vv.channel, vibe: vv.vibe, mic: vv.mic, playing: "", pos: 0 };
        if (vv.state === "recording") {
          const secs = t - vv.t0;
          o.seconds = secs; o.total = vv.total;
          o.level = secs < 3 ? 0.002 + Math.random() * 0.001 : 0.04 + 0.22 * Math.abs(Math.sin(secs * 5.3)) * (0.6 + 0.4 * Math.random());
        }
        if (vv.state === "failed") o.error = "That was too short. Record at least 8 seconds, 30 is best.";
        if (vv.play) { const pos = vv.play.from + (t - vv.play.t0) / vv.speed * vv.speed; if (pos < 30) { o.playing = vv.play.which; o.pos = pos; } }
        return o;
      }
      case "voice.result": {
        if (vv.state !== "ready") return { ok: false, error: "No result yet." };
        const bands = Array.from({ length: 31 }, (_, i) => 1000 * Math.pow(2, (i - 17) / 3));
        const avg = [30, 32, 34, 36, 38, 40, 46, 54.4, 57.7, 56.8, 60.2, 60.3, 59.0, 62.1, 62.1, 60.5, 56.8, 53.7, 53.0, 52.0, 48.7, 48.1, 46.8, 45.6, 44.5, 44.3, 43.7, 43.4, 41.3, 40.7, 38].map((v) => v - 57.3);
        const lift = { podcast: [1, 2, 1.5], stream: [0, 3, 1.5], warm: [3, 0.5, -1], bright: [-1, 2.5, 4], music: [0.5, 1.5, 2.5] }[vv.vibe] || [1, 2, 1.5];
        const bump = (f, c, o) => Math.exp(-2 * Math.pow(Math.log2(f / c) / o, 2));
        const target = bands.map((f, i) => avg[i] + lift[0] * bump(f, 200, 0.8) + lift[1] * bump(f, 3500, 0.9) + lift[2] / (1 + Math.pow(9000 / f, 3)));
        const tone = bands.map((f, i) => avg[i] + 4 * bump(f, 300, 0.6) - 3 * bump(f, 4000, 1) - 4 / (1 + Math.pow(9000 / f, 3)) + (f < 90 ? 6 : 0));
        const after = tone.map((v, i) => v + 0.6 * (target[i] - v) - (bands[i] < 80 ? 14 : 0));
        const music = vv.vibe === "music";
        const chain = [
          music ? null : { pluginId: "builtin:gate", name: "Gate", why: "Turns the room down by 18 dB between your words. It opens at \u221245 dB, just above your room noise and below your quietest words.", params: presetOf("builtin:gate", "Voice: home studio") },
          { pluginId: "builtin:eq", name: "EQ", why: `Shapes your voice toward ${({ podcast: "Podcast", stream: "Streaming and chat", warm: "Warm radio", bright: "Bright and clear", music: "Music vocal" })[vv.vibe]}: cuts rumble below 75 Hz (your voice goes down to about 105 Hz), clears muddiness at 315 Hz, brings your words forward (presence) and adds air on top.`, params: presetOf("builtin:eq", "Voice: dynamic mic (PodMic, SM7B)") },
          { pluginId: "builtin:deess", name: "De-esser", why: "Your S sounds land around 5.8 kHz. It pulls them down about 6 dB only while you say them, so the rest of your voice keeps its sparkle.", params: presetOf("builtin:deess", "Voice: lower voice") },
          { pluginId: "builtin:comp", name: "Compressor", why: `Evens out loud and quiet moments: about ${music ? 4 : 5} dB of leveling while you talk, at ${music ? "2.5" : "3"}:1. Its output is set +6.5 dB so you come out at about ${music ? -18 : -16} LUFS, a common level for ${music ? "vocals before mixing." : "voice online."}`, params: presetOf("builtin:comp", "Voice: podcast") },
          { pluginId: "builtin:limiter", name: "Limiter", why: "A safety net: nothing goes over \u22121 dB, which leaves room for stream and video encoders.", params: presetOf("builtin:limiter", "Streaming safe (-1 dB)") },
        ].filter(Boolean);
        return { ok: true, measure: { ok: true, seconds: vv.secs, peakDb: -9.8, noiseDb: -61.2, speechDb: -27.4, speechLufs: -30.8, spreadDb: 9, f0Hz: 118, f0LowHz: 104 },
          trimDb: 9.5, outLufs: music ? -18.1 : -16.1, outPeakDb: -1.4, targetLufs: music ? -18 : -16, seconds: vv.secs,
          advice: vv.mic === "headset" ? [{ code: "noisy", text: "The room is loud compared with your voice. Moving closer to the mic (about a fist away) helps more than any effect can." }] : [],
          chain, bands, tone, target, after, vibe: vv.vibe, mic: vv.mic };
      }
      case "voice.play": {
        if (r.which !== "before" && r.which !== "after") { vv.play = null; return { ok: true }; }
        const cur = vv.play ? vv.play.from + (t - vv.play.t0) : 0;
        vv.play = { which: r.which, t0: t, from: r.at !== undefined ? r.at : vv.play && cur < 30 ? cur : 0 };
        return { ok: true };
      }
      case "voice.apply": {
        const res = mockVoice({ cmd: "voice.result" });
        const c = st.model.channels.find((x) => x.id === vv.channel);
        if (!res.ok || !c) return { ok: false, error: "Nothing to apply yet." };
        vv.undo = { id: c.id, trim: c.trim, plugins: c.plugins };
        c.trim = res.trimDb;
        c.plugins = res.chain.map((f, i) => ({ uid: "fx-v" + i + Math.random().toString(16).slice(2, 6), pluginId: f.pluginId, name: f.name, bypass: false, builtin: true, params: f.params, latencyMs: f.pluginId === "builtin:limiter" ? 95 / 48 : 0 }));
        emit("state", st);
        return { ok: true };
      }
      case "voice.undo": {
        const c = vv.undo && st.model.channels.find((x) => x.id === vv.undo.id);
        if (!c) return { ok: false, error: "Nothing to undo." };
        c.trim = vv.undo.trim; c.plugins = vv.undo.plugins; vv.undo = null;
        emit("state", st);
        return { ok: true };
      }
    }
    return { ok: true };
  }
  const cap = [{ id: "{0.0.1.00000000}.{mic}", name: "Microphone (RODECaster Duo Main Multitrack)", default: true, channels: 8 }, { id: "{0.0.1.00000000}.{cab}", name: "CABLE Output (VB-Audio)", default: false }];
  const ren = [{ id: "{0.0.0.00000000}.{sys}", name: "System (RØDECaster)", default: false }, { id: "{0.0.0.00000000}.{rt}", name: "Realtek Digital Output", default: true }, { id: "{0.0.0.00000000}.{va}", name: "Virtual A (RØDECaster)", default: false }, { id: "{0.0.0.00000000}.{cab}", name: "CABLE Input (VB-Audio Virtual Cable)", default: false }];
  const lvl = (db = 0, mute = false) => ({ db, mute });
  const ch = (id, name, kind, color, icon_, extra = {}) => ({ id, name, kind, device: "", color, icon: icon_, trim: 0, channels: "stereo", invert: false, sources: 1, sourcesLive: 1, apps: [], monitor: lvl(), stream: lvl(), plugins: [], status: "ok", ...extra });
  const model = {
    sink: ren[1].id, monitorDevice: ren[0].id, streamDevice: ren[2].id, monitorAlt: "", monitor: lvl(), stream: lvl(-2), clipGuard: true,
    mixes: [{ id: "monitor", name: "Me", icon: "headphones", outputs: [], level: lvl() }, { id: "stream", name: "Stream", icon: "broadcast", outputs: [], level: lvl(-2) }], latency: 1, activePreset: "p-2", setupDone: true, pluginFolders: [],
    midiMaps: [
      { device: "RODECaster Duo (USB)", type: "usb", channel: 1, number: 79, address: "", action: "level", target: "mic", mix: "all" },
      { device: "RODECaster Duo (USB)", type: "usbmute", channel: 1, number: 79, address: "", action: "mute", target: "mic", mix: "all" },
      { device: "RODECaster Duo (USB)", type: "usb", channel: 1, number: 235, address: "", action: "level", target: "game,chat", mix: "monitor" },
      { device: "Xbox Controller", type: "button", channel: 1, number: 3, address: "", action: "preset", target: "p-2", mix: "" },
    ],
    channels: [
      ch("mic", "Mic", "input", "#e3707a", "mic", { device: cap[0].id, monitor: lvl(-6, true), plugins: [{ uid: "fx-1", pluginId: "a", name: "RNNoise", bypass: false, mono: true }, { uid: "fx-2", pluginId: "b", name: "TDR Nova", bypass: false, latencyMs: 0 }, { uid: "fx-3", pluginId: "c", name: "Leveler", bypass: true, latencyMs: 1.5 }] }),
      ch("system", "System", "system", "#8e86f0", "system", { monitor: lvl(-6), stream: lvl(-12) }),
      ch("music", "Music", "apps", "#3fc1b0", "music", { apps: ["spotify.exe", "applemusic.exe", "tidal.exe"], monitor: lvl(-8), stream: lvl(-18) }),
      ch("game", "Game", "apps", "#e8a23c", "game", { apps: ["cs2.exe"], stream: lvl(-4) }),
      ch("chat", "Chat", "apps", "#479ef5", "chat", { apps: ["discord.exe"], stream: lvl(0, true) }),
      ch("browser", "Browser", "apps", "#c780e8", "browser", { apps: ["brave.exe"], monitor: lvl(-3) }),
    ],
  };
  if (new URLSearchParams(location.search).get("demo") === "crash") { // design preview of a crashed chain
    const mic = model.channels[0];
    Object.assign(mic, { fxCrashed: true, fxCulprit: "fx-2" });
    mic.plugins[0].error = "Paused because TDR Nova crashed.";
    mic.plugins[1].error = "Crashed. Your audio kept playing without effects. Click Reload.";
  }
  const demoHealth = /[?&]dropouts\b/.test(location.search) ? { dropouts: 3, events: [
    { time: "16:47:12", kind: "output", text: "Your headphones (Me) ran dry once. The slowest mixer block took 14.8 ms (it has 5 ms)." },
    { time: "16:47:02", kind: "effects", text: "Effects on Mic were late 2 times, so Mic skipped them for 5 ms each time." },
    { time: "16:46:51", kind: "output", text: "Your headphones (Me) ran dry once. The slowest mixer block took 15.1 ms (it has 5 ms)." }] } : { dropouts: 0, events: [] };
  const st = {
    model, devices: { capture: cap, render: ren },
    health: demoHealth,
    apps: [{ exe: "spotify.exe", name: "Spotify", channel: "music", active: true }, { exe: "applemusic.exe", name: "Apple Music", channel: "music", active: false }, { exe: "discord.exe", name: "Discord", channel: "chat", active: true }, { exe: "brave.exe", name: "Brave", channel: "browser", active: true }, { exe: "obs64.exe", name: "OBS", channel: "system", active: false }, { exe: "rodecaster app.exe", name: "RØDECaster App", channel: "system", active: true }],
    newApps: [{ exe: "valorant-win64-shipping.exe", name: "VALORANT", suggest: "game" }],
    presets: [{ id: "p-1", name: "Streaming" }, { id: "p-2", name: "Therapy" }, { id: "p-3", name: "Rap Vocals" }], presetModified: true,
    plugins: [{ id: "a", name: "RNNoise", vendor: "werman", category: "Fx|Restoration" }, { id: "b", name: "TDR Nova", vendor: "Tokyo Dawn Labs", category: "Fx|EQ" }, { id: "c", name: "ReaComp", vendor: "Cockos", category: "Fx|Dynamics" }, { id: "d", name: "Valhalla Supermassive", vendor: "Valhalla DSP", category: "Fx|Reverb" }, { id: "e", name: "TDR Kotelnikov", vendor: "Tokyo Dawn Labs", category: "Fx|Dynamics" }],
    midiDevices: ["RODECaster Duo MIDI function", "RODECaster Duo (USB)", "Xbox Controller"], controls: { osc: "Off", pads: true, serial: [{ port: "COM5", name: "Arduino Uno (COM5)" }, { port: "COM3", name: "USB Serial Device (COM3)" }] }, scanning: false, scanProgress: "", status: { monitor: "ok", monitorDevice: ren[0].id, stream: "ok", sink: "ok", perApp: true, autostart: true }, version: "preview",
  };
  const emit = (e, d) => (listeners[e] || []).forEach((f) => f(d));
  const demoSetup = new URLSearchParams(location.search).get("demo") === "setup"; // design preview of the first-run guide
  const cableDevs = [cap.pop(), ren.pop()];
  if (!demoSetup) { cap.push(cableDevs[0]); ren.push(cableDevs[1]); }
  else {
    Object.assign(model, { setupDone: false, sink: "", monitorDevice: "", streamDevice: "" });
    ren.push({ id: "{0.0.0.00000000}.{steam}", name: "Steam Streaming Speakers", default: false });
    ren[0].default = true; ren[1].default = false;
    st.cableBundled = true;
    st.newApps = [];
  }
  const find = (id) => model.channels.find((c) => c.id === id);
  const lvOf = (c, id) => (id === "monitor" ? c.monitor : id === "stream" ? c.stream : (c.levels = c.levels || {})[id] || (c.levels[id] = { db: 0, mute: false }));
  const masterOf = (id) => (id === "monitor" ? model.monitor : id === "stream" ? model.stream : model.mixes.find((x) => x.id === id).level);
  const findFx = (uid) => { for (const c of model.channels) { const i = c.plugins.findIndex((p) => p.uid === uid); if (i >= 0) return [c, i]; } return [null, -1]; };
  setInterval(() => {
    const out = {};
    for (const c of model.channels) {
      const base = c.kind === "input" ? 0.55 : st.apps.some((a) => a.channel === c.id && a.active) ? 0.4 : 0;
      const v = base * (0.35 + Math.random() * 0.65);
      out[c.id] = [v, ...model.mixes.map((x) => { const L = lvOf(c, x.id); return L.mute ? 0 : v * Math.pow(10, L.db / 20); })];
    }
    emit("meters", { ch: out, master: model.mixes.map(() => 0.35 + Math.random() * 0.25) });
    // built-in effect meters for the watched channel: a voice-like spectrum and some gain reduction
    const wc = model.channels.find((x) => x.id === fxWatch);
    if (wc) {
      const slots = {}, t = performance.now() / 1000;
      for (const p of wc.plugins) {
        if (!p.builtin) continue;
        const lvl = 0.12 + 0.18 * Math.abs(Math.sin(t * 2.3)) * Math.random();
        const m = { in: lvl, out: lvl * 0.8, gr: p.pluginId === "builtin:eq" ? 0 : 2 + 5 * Math.abs(Math.sin(t * 1.7)), gate: Math.sin(t) > -0.3 ? 1 : 0, level: 20 * Math.log10(lvl) };
        if (p.pluginId === "builtin:eq") m.spec = Array.from({ length: 64 }, (_, i) => { const f = 20 * Math.pow(1000, (i + 0.5) / 64); return -28 - 9 * Math.log2(Math.max(f, 120) / 300) ** 2 * 0.35 - (f < 90 ? (90 - f) * 0.4 : 0) + 6 * Math.random(); });
        slots[p.uid] = m;
      }
      emit("fxMeters", { channel: wc.id, slots });
    }
  }, 50);
  let fxWatch = "";
  const defaultsOf = (spec) => Object.fromEntries(spec.params.map((p) => [p.id, p.def]));
  import("./builtins.preview.js").then((m) => { // preview only: specs exported by the engine test (absent in the app)
    const list = m.default;
    if (!list) return;
    if (!list.some((b) => b.id === "builtin:denoise")) list.unshift({ // preview only: mirrors makeDenoise() in Builtins.cpp
      id: "builtin:denoise", name: "Noise removal", blurb: "Removes fans, keyboards and room noise from voice (RNNoise)",
      params: [{ id: "amount", name: "Strength", unit: "%", min: 0, max: 100, def: 100, step: 1, log: false, choices: [] },
        { id: "vad", name: "Voice gate", unit: "%", min: 0, max: 95, def: 0, step: 1, log: false, choices: [] },
        { id: "output", name: "Output", unit: "dB", min: -12, max: 12, def: 0, step: 0.1, log: false, choices: [] }],
      presets: [["Light (fan hum)", 70, 0], ["Normal", 100, 0], ["Strong (keyboard and room)", 100, 50], ["Very noisy room", 100, 75]].map(([name, amount, vad]) => ({ name, params: { amount, vad, output: 0 } })) });
    st.builtins = list;
    const everyFx = /[?&]allfx\b/.test(location.search);
    st.plugins = [...list.map((b) => ({ id: b.id, name: b.name, vendor: "Jimmy Mixer", category: b.category || (b.id === "builtin:eq" ? "Fx|EQ" : "Fx|Dynamics"), file: "Built in", builtin: true })), ...st.plugins];
    const mic = model.channels[0], preset = (id, name) => ({ ...defaultsOf(list.find((b) => b.id === id)), ...((list.find((b) => b.id === id).presets.find((p) => p.name === name) || {}).params || {}) });
    mic.plugins = [{ uid: "fx-dn", pluginId: "builtin:denoise", name: "Noise removal", bypass: false, builtin: true, latencyMs: 30, params: preset("builtin:denoise", "Normal") },
      { uid: "fx-eq", pluginId: "builtin:eq", name: "EQ", bypass: false, builtin: true, params: preset("builtin:eq", "Voice: clean and clear") },
      ...(list.some((b) => b.id === "builtin:deess") ? [{ uid: "fx-de", pluginId: "builtin:deess", name: "De-esser", bypass: false, builtin: true, params: preset("builtin:deess", "Voice: lower voice") }] : []),
      { uid: "fx-comp", pluginId: "builtin:comp", name: "Compressor", bypass: false, builtin: true, params: preset("builtin:comp", "Voice: podcast") },
      { uid: "fx-gate", pluginId: "builtin:gate", name: "Gate", bypass: false, builtin: true, params: preset("builtin:gate", "Voice: home studio") },
      { uid: "fx-lim", pluginId: "builtin:limiter", name: "Limiter", bypass: false, builtin: true, latencyMs: 95 / 48, params: preset("builtin:limiter", "Streaming safe (-1 dB)") }];
    if (everyFx) mic.plugins = list.map((b, i) => ({ uid: "fx-all" + i, pluginId: b.id, name: b.name, bypass: false, builtin: true, params: preset(b.id, "") }));
    emit("state", st);
  }).catch(() => {});
  const deckCall = mockDeck((r) => mock.call(r), () => st, (e, d) => emit(e, d));
  const studioCall = mockStudio((e, d) => emit(e, d));
  return {
    on(e, f) { (listeners[e] = listeners[e] || []).push(f); if (e === "state") setTimeout(() => f(st), 0); },
    // ---- voice assistant (preview only): a pretend recording and a canned result. ?voicefast runs it 10x.
    async call(r) {
      if (r.cmd.startsWith("deck.") && r.cmd !== "deck.state") return deckCall(r);
      if (r.cmd.startsWith("lights.") || r.cmd.startsWith("obs.") || r.cmd.startsWith("cams.")) return studioCall(r);
      const c = find(r.id), mix = r.mix;
      switch (r.cmd) {
        case "state": return { ok: true, ...st };
        case "icons": return { ok: true };
        case "midi.monitor": return { ok: true };
        case "input.probe": clearInterval(mock.probeT); if (r.device) mock.probeT = setInterval(() => emit("probe", { device: r.device, peaks: [0.2, 0.2, 0.05 + Math.random() * 0.6, 0.01, 0, 0, 0.1, 0.1] }), 100); return { ok: true };
        case "midi.learn": if (r.on) { const k = (st.learnN = (st.learnN || 0) + 1); setTimeout(() => emit("midi", k % 2 ? { device: "RODECaster Duo (USB)", type: "usb", channel: 1, number: [79, 170, 235][k % 3], value: 80, learn: true } : { device: "RODECaster Duo (USB)", type: "usbmute", channel: 1, number: 79, value: 127, learn: true }), 700); } return { ok: true };
        case "midi.map": {
          const maps = model.midiMaps || [];
          const same = (x) => x.device === r.map.device && x.type === r.map.type && x.channel === r.map.channel && x.number === r.map.number && (x.address || "") === (r.map.address || "");
          const at = r.replace !== undefined ? r.replace : r.at !== undefined ? r.at : maps.length;
          const before = maps.slice(0, at).filter((x) => !same(x)), after = maps.slice(at + (r.replace !== undefined ? 1 : 0)).filter((x) => !same(x));
          model.midiMaps = [...before, r.map, ...after];
          break;
        }
        case "midi.unmap": model.midiMaps.splice(r.index, 1); break;
        case "meters": return { ok: true };
        case "channel.level": for (const m of mix === "both" || mix === "all" ? model.mixes.map((x) => x.id) : [mix]) lvOf(c, m).db = r.db; st.presetModified = true; break;
        case "channel.mute": { const ms = mix === "both" || mix === "all" ? model.mixes.map((x) => x.id) : [mix]; const target = r.mute ?? !ms.every((m) => lvOf(c, m).mute); for (const m of ms) lvOf(c, m).mute = target; break; }
        case "master.level": masterOf(mix).db = r.db; break;
        case "master.mute": masterOf(mix).mute = !masterOf(mix).mute; break;
        case "mix.add": { if (model.mixes.length >= 5) return { ok: false, error: "That's the maximum of 5 mixes." }; const id = "mix-" + Math.random().toString(16).slice(2, 10); model.mixes.push({ id, name: r.name || "Mix " + (model.mixes.length + 1), icon: r.icon || "broadcast", outputs: [], level: lvl() }); for (const x of model.channels) { x.levels = x.levels || {}; x.levels[id] = { ...x.stream }; } break; }
        case "mix.remove": model.mixes = model.mixes.filter((x) => x.id !== r.mix); break;
        case "mix.rename": { const x = model.mixes.find((y) => y.id === r.mix); if (x) x.name = r.name; break; }
        case "output.add": { for (const x of model.mixes) x.outputs = x.outputs.filter((o) => o !== r.id); model.mixes.find((y) => y.id === r.mix).outputs.push(r.id); break; }
        case "output.remove": { const x = model.mixes.find((y) => y.id === r.mix); x.outputs = x.outputs.filter((o) => o !== r.id); break; }
        case "monitor.switch": { if (!model.monitorAlt) return { ok: false, error: "Pick a second Me device first." }; const a = model.monitorDevice; model.monitorDevice = model.monitorAlt; model.monitorAlt = a; st.status.monitorDevice = model.monitorDevice; break; }
        case "app.dismiss": st.newApps = st.newApps.filter((x) => x.exe !== r.exe); break;
        case "app.assign": { st.newApps = st.newApps.filter((x) => x.exe !== r.exe); const a = st.apps.find((x) => x.exe === r.exe); if (a) a.channel = r.channel; for (const x of model.channels) x.apps = x.apps.filter((e) => e !== r.exe); const t = find(r.channel); if (t.kind === "apps") t.apps.push(r.exe); break; }
        case "plugin.bypass": { const [cc, i] = findFx(r.uid); if (cc) cc.plugins[i].bypass = r.bypass ?? !cc.plugins[i].bypass; break; }
        case "plugin.rename": { const [cc, i] = findFx(r.uid); if (cc) cc.plugins[i].name = r.newName; break; }
        case "plugin.remove": { const [cc, i] = findFx(r.uid); if (cc) cc.plugins.splice(i, 1); break; }
        case "plugin.move": { const [cc, i] = findFx(r.uid); if (cc) { const [p] = cc.plugins.splice(i, 1); cc.plugins.splice(r.index, 0, p); } break; }
        case "plugin.add": { const cc = find(r.channel); const p = st.plugins.find((x) => x.id === r.pluginId); const uid = "fx-" + Math.random().toString(16).slice(2, 8); const spec = (st.builtins || []).find((b) => b.id === p.id); cc.plugins.splice(r.index ?? cc.plugins.length, 0, { uid, pluginId: p.id, name: p.name, bypass: false, ...(spec ? { builtin: true, params: defaultsOf(spec) } : {}) }); emit("state", st); return { ok: true, uid }; }
        case "chain.bypass": { const cc = find(r.channel); const off = !cc.plugins.every((p) => p.bypass); cc.plugins.forEach((p) => (p.bypass = off)); break; }
        case "chain.copy": { const a = find(r.from), b = find(r.to); if (r.mode === "replace") b.plugins = []; b.plugins.push(...a.plugins.map((p) => ({ ...p, uid: "fx-" + Math.random().toString(16).slice(2, 8) }))); break; }
        case "channel.update": { const { cmd, id, ...rest } = r; Object.assign(c, rest); break; }
        case "channel.move": { const i = model.channels.findIndex((x) => x.id === r.id); const [x] = model.channels.splice(i, 1); model.channels.splice(r.index, 0, x); break; }
        case "preset.apply": model.activePreset = r.id; st.presetModified = false; break;
        case "plugin.editor": return { ok: false, error: "Plugin windows only open in the app." };
        case "fx.watch": fxWatch = r.channel; return { ok: true };
        case "fx.set": { const [cc, i] = findFx(r.uid); if (cc) Object.assign(cc.plugins[i].params, r.params); break; }
        case "device.set": { const k = { sink: "sink", monitor: "monitorDevice", stream: "streamDevice", monitorAlt: "monitorAlt" }[r.role]; model[k] = r.id; if (r.role === "monitor") st.status.monitorDevice = r.id || ren[0].id; break; }
        case "setup.done": model.setupDone = true; break;
        case "cable.install": st.cableBusy = true; emit("state", st); setTimeout(() => { st.cableBusy = false; cap.push(cableDevs[0]); ren.push(cableDevs[1]); emit("cable", { result: "installed", detail: "" }); emit("state", st); }, 1500); return { ok: true };
        case "chain.reload": { const c = model.channels.find((x) => x.id === r.channel); c.plugins.forEach((p) => { if (p.uid === c.fxCulprit) { p.bypass = true; p.error = "Switched off after it crashed. Turn it on to try it again."; } else delete p.error; }); delete c.fxCrashed; delete c.fxCulprit; break; }
        case "voicefx.set": {
          const c = st.model.channels.find((x) => x.id === r.channel) || st.model.channels.find((x) => x.kind === "input");
          let i = Math.max(0, VOICE_IDS.indexOf(r.voice));
          let p = c.plugins.find((x) => x.pluginId === "builtin:voicefx");
          const cur = p ? Math.round(p.params.voice || 0) : 0;
          if (r.toggle && cur === i) i = 0;
          if (!p && i) { p = { uid: "fx-voice", pluginId: "builtin:voicefx", name: "Voice changer", bypass: false, builtin: true, params: { voice: 0, mix: 100, output: 0 } }; c.plugins.push(p); }
          if (p) p.params = { ...p.params, voice: i };
          emit("state", st);
          return { ok: true, voice: VOICE_IDS[i] };
        }
        case "health.clear": st.health = { dropouts: 0, events: [] }; emit("state", st); return { ok: true };
        case "voice.record": case "voice.stop": case "voice.status": case "voice.analyze": case "voice.result":
        case "voice.play": case "voice.apply": case "voice.undo": case "voice.discard": return mockVoice(r);
        default: return { ok: true };
      }
      emit("state", st);
      return { ok: true };
    },
  };
})();

// ============================================================================ boot
on("state", (v) => { S = v; render(); });
on("fxMeters", (d) => {
  if (!d || d.channel !== watched || !d.slots) return;
  for (const [uid, m] of Object.entries(d.slots)) { const ed = editors.get(uid); if (ed) ed.meters(m); }
});
on("profile", (d) => {
  if (!d.ok) return toast(d.error || "That didn't work.", true);
  toast(d.action === "export" ? `Saved ${d.file}` : `Imported ${d.file}`);
  if (d.action === "import") closeModal();
});
on("cable", wizCable);
on("deck.view", (v) => deckUi().setView(v));
on("deck.keys", (ev) => deckUi().onKeys(ev));
on("deck.picked", (d) => deckUi().onPicked(d));
on("deck.sound", (d) => deckUi().onSound(d));
on("deck.imported", (d) => deckUi().onImported(d));
on("lights.view", (v) => studioUi().setLights(v));
on("obs.view", (v) => studioUi().setObs(v));
on("cams.view", (v) => studioUi().setCams(v));
on("midi", onMidi);
on("probe", onProbe);
on("fxCrash", (d) => toast(d.plugin ? `${d.plugin} crashed on ${d.channelName}. Audio is still playing. Open its effects to reload.` : `Effects on ${d.channelName} stopped. Audio is still playing.`, true));
on("meters", (m) => {
  const ids = mixList().map((mx) => mx.id);
  for (const [id, arr] of Object.entries(m.ch || {})) {
    setMeter(id + ":in", arr[0]);
    ids.forEach((mid, i) => setMeter(id + ":" + mid, arr[i + 1]));
  }
  if (m.master) ids.forEach((mid, i) => setMeter("master:" + mid, m.master[i]));
  wizMeters(m);
});
document.addEventListener("visibilitychange", () => call({ cmd: "meters", on: !document.hidden }));
call({ cmd: "meters", on: !document.hidden });
call({ cmd: "state" }).then((v) => { if (v && v.model) { S = v; render(); studioUi().load(); } });
