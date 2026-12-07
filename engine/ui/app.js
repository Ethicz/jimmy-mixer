// Jimmy Mixer window, laid out like Wave Link 2 and 3: the navigation pane on the left, the page header (preset,
// where you listen, what's live), the Mixes table (channels down, mixes across), and a channel's effects and
// settings in a pane on the right. Controls come from kit.js, styled by app.css.
// Talks to the engine through one native function (jm) and two events (state, meters).
// Rule for this file: text from the engine is only ever set with textContent, never parsed as HTML.
import { h, icon, SVGNS, button, iconButton, dropdown, fswitch, fcheck, textInput, msgBar, segmented, inkFor, contrast } from "./kit.js";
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
  if (res && res.ok === false) {
    if (res.error) toast(res.error, true);
    refreshSoon(); // the engine said no: put every control back to what it really is
  }
  return res || { ok: false };
}
let refreshT = 0;
function refreshSoon() {
  clearTimeout(refreshT);
  refreshT = setTimeout(() => call({ cmd: "state" }).then((v) => { if (v && v.model) { S = v; boardSig = ""; dockSig = ""; render(); } }), 120);
}

// ============================================================================ DOM helpers
const $ = (id) => document.getElementById(id);
const pref = {
  get(k, d) { try { const v = localStorage.getItem("jm." + k); return v === null ? d : JSON.parse(v); } catch { return d; } },
  set(k, v) { try { localStorage.setItem("jm." + k, JSON.stringify(v)); } catch { /* per-viewer convenience only */ } },
};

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

// ============================================================================ the signal colour
// One accent colour: slider handles, the selected page, buttons that do the main thing, switches that are on.
// Wave Link's blue unless you pick another in Settings, General. (Recording and muting stay red whatever it is.)
const SIGNALS = [["#60cdff", "Blue"], ["#f2353b", "Red"], ["#22d3c5", "Teal"], ["#ffb547", "Amber"], ["#3ddc84", "Green"]];
const PANEL_BG = "#2b2b2b";
function applySignal(hex) {
  const c = /^#[0-9a-f]{6}$/i.test(String(hex)) ? String(hex).toLowerCase() : SIGNALS[0][0];
  const r = document.documentElement.style;
  r.setProperty("--signal", c);
  r.setProperty("--signal-ink", inkFor(c));
  r.setProperty("--signal-soft", c + "2e");
  return c;
}
applySignal(pref.get("signal", SIGNALS[0][0]));

// ============================================================================ state
let S = null;                        // latest view from the engine
// The navigation pane, grouped like Wave Link's: [id, name, icon, group heading it starts]. Settings sits at the bottom.
const PAGES = [["mixer", "Mixes", "sliders", "Mixes & effects"], ["voice", "Voice FX", "masks"], ["deck", "Stream Deck", "deck", "Devices"], ["studio", "Studio", "camera"]];
const ALL_PAGES = [...PAGES.map(([id]) => id), "settings"];
let page = ALL_PAGES.includes(pref.get("page", "mixer")) ? pref.get("page", "mixer") : "mixer"; // an old Home, Mixer or Effects page opens Mixes
let panel = null;                    // side panel: { kind: "voice" | "apps" } | null
let selId = pref.get("selCh", "");   // the channel the dock under the Mixer shows
let dockOpen = pref.get("dock", false);
let appFilter = "";
let chainClip = null;
const editors = new Map();             // uid -> editor (kept alive across re-renders so drags survive)
let watched = "";                      // channel whose effect meters the engine is streaming
/** Trim knob for a channel (sends throttled while turning, exact value on release). */
function trimKnob(c, size) {
  let last = 0;
  return knob({ label: "Trim", min: -24, max: 24, step: 0.5, def: 0, value: c.trim, size, color: c.color, format: (v) => (v > 0 ? "+" : "") + v.toFixed(1),
    onChange: (v, final) => { const now = performance.now(); if (final || now - last > 60) { last = now; call({ cmd: "channel.update", id: c.id, trim: v }); } } }).el;
}
const fxUi = () => ({ h, dropdown, button, iconButton, fswitch, segmented, toast, knob, icon, send: (uid, params) => jm("fx.set", { uid, params }) });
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
let settingsOpen = page === "settings", settingsSig = "", settingsTab = pref.get("settingsTab", "devices"); // the settings window (see "settings window" below)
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
  if (set) for (const m of set) { if (m.vu) m.goal = m.map(peak); else m.target = Math.max(m.target, m.map(peak)); }
}
let lastFrame = performance.now();
function animate(t) {
  const dt = Math.min(0.1, (t - lastFrame) / 1000);
  lastFrame = t;
  for (const [key, set] of meters) {
    for (const m of set) {
      if (!m.el.isConnected) { set.delete(m); continue; }
      if (m.vu) { // a VU needle: it swings toward the level over about 300 ms, like the real thing
        const next = m.shown + (m.goal - m.shown) * (1 - Math.exp(-dt / 0.3));
        if (Math.abs(next - m.shown) > 0.0005 || !m.drawn) { m.shown = next; m.drawn = true; m.vu.setAttribute("transform", `rotate(${(-48 + Math.min(1.05, m.shown) * 96).toFixed(2)} 60 60)`); }
        continue;
      }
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

// ============================================================================ sliders
/** A level in dB: Windows' volume taper, -inf to +12, 0 dB three quarters along. */
const DB_RANGE = { toPos: dbToPos, toVal: posToDb, exact: posToDbExact, clamp: clampDb, min: MIN_DB, max: MAX_DB, def: 0, step: 0.5, big: 3, fmt: fmtVal, text: fmtDb, parse: parseDb };
/** Input gain: -24 to +24 dB, evenly spread, 0 dB in the middle. */
const clampTrim = (v) => Math.min(24, Math.max(-24, Math.round(v * 2) / 2));
const TRIM_RANGE = { toPos: (v) => (v + 24) / 48, toVal: (p) => clampTrim(p * 48 - 24), exact: (p) => Math.min(24, Math.max(-24, p * 48 - 24)), clamp: clampTrim, min: -24, max: 24, def: 0, step: 0.5, big: 3,
  fmt: signed, text: (v) => signed(v) + " dB", parse: (t) => { const v = parseDb(t); return v === null || v <= MIN_DB ? null : clampTrim(v); } };
/**
 * Wave Link's slider: a rounded track, the live level running along it in green (it never passes the handle,
 * because what you hear can't be louder than where the handle is), a small peak mark, and a round handle.
 * Grab the handle to move it from where it is (no jump); click the track to jump. Shift: fine. Double-click:
 * back to 0 dB. Arrow keys, Page Up/Down, Home/End and the wheel work too. Enter or F2 types an exact value.
 */
function makeFader({ key, label, onSet, meter, range }) {
  const R = range || DB_RANGE;
  let value = R.def, drag = null, lastSent = 0, timer = null, typing = false;
  // The level on the same scale as the handle (a level slider), or scaled to end at the handle (input gain), so
  // the green never runs past the handle, like Wave Link's.
  const map = R === DB_RANGE ? (pk) => (pk <= 0.000001 ? 0 : dbToPos(20 * Math.log10(pk))) : (pk) => peakToPos(pk) * R.toPos(value);
  const trk = h("div", { class: "trk" }, h("div", { class: "meter" }, meterEl(meter || baseKey(key), true, map)));
  const thumb = h("div", { class: "thumb" });
  const readout = h("div", { class: "bub", "aria-hidden": "true" });
  const el = h("div", { class: "sl", tabindex: 0, role: "slider", "aria-label": label, "aria-orientation": "horizontal", "aria-valuemin": R.min, "aria-valuemax": R.max,
    title: `${label}\nDrag, scroll or use the arrow keys. Double-click for 0 dB. Enter to type a value.` }, trk, thumb, readout);
  const typeLevel = () => {
    if (typing) return;
    typing = true;
    el.classList.add("typing");
    const inp = h("input", { class: "valedit", value: value <= R.min && R === DB_RANGE ? "-inf" : value.toFixed(1), "aria-label": `${label} in dB`, spellcheck: "false" });
    let done = false;
    const finish = (keep) => {
      if (done) return;
      done = true;
      typing = false;
      el.classList.remove("typing");
      const v = keep ? R.parse(inp.value) : null;
      inp.remove();
      if (v !== null) send(v, true);
      else if (keep && inp.value.trim() && inp.value.trim() !== value.toFixed(1)) toast("Type a level like -6 or +3");
      show(value);
    };
    inp.addEventListener("keydown", (e) => { e.stopPropagation(); if (e.key === "Enter") { finish(true); el.focus(); } if (e.key === "Escape") { finish(false); el.focus(); } });
    inp.addEventListener("blur", () => finish(true));
    inp.addEventListener("pointerdown", (e) => e.stopPropagation());
    el.append(inp);
    inp.focus();
    inp.select();
  };
  function show(db) {
    el.style.setProperty("--p", R.toPos(db).toFixed(4));
    readout.textContent = R.text(db);
    el.setAttribute("aria-valuenow", db);
    el.setAttribute("aria-valuetext", R.text(db));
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
  // The handle's centre travels the track less one handle width.
  const travel = () => { const r = trk.getBoundingClientRect(), t = thumb.offsetWidth || 18; return { a: r.left + t / 2, len: Math.max(1, r.width - t) }; };
  const posAt = (e) => { const t = travel(); return (e.clientX - t.a) / t.len; };
  el.addEventListener("pointerdown", (e) => {
    if (e.button !== 0 || typing) return;
    el.setPointerCapture(e.pointerId);
    el.focus();
    const onCap = !!e.target.closest(".thumb");
    drag = { start: e.clientX, p0: onCap ? R.toPos(value) : posAt(e), shift: e.shiftKey };
    el.classList.add("drag");
    if (!onCap) send(R.toVal(Math.min(1, Math.max(0, drag.p0))), false);
  });
  el.addEventListener("pointermove", (e) => {
    if (!drag) return;
    if (e.shiftKey !== drag.shift) { drag = { start: e.clientX, p0: R.toPos(value), shift: e.shiftKey }; return; }
    const p = Math.min(1, Math.max(0, drag.p0 + (e.clientX - drag.start) / travel().len * (e.shiftKey ? 0.2 : 1)));
    send(e.shiftKey ? R.clamp(Math.round(R.exact(p) * 10) / 10) : R.toVal(p), false);
  });
  const end = () => { if (!drag) return; drag = null; el.classList.remove("drag"); send(value, true); };
  el.addEventListener("pointerup", end);
  el.addEventListener("pointercancel", end);
  el.addEventListener("dblclick", (e) => { if (!e.target.closest("input")) send(R.def, true); });
  el.addEventListener("wheel", (e) => { e.preventDefault(); const up = -e.deltaY - e.deltaX > 0; send(R.clamp(value + (up ? R.step : -R.step)), true); }, { passive: false });
  el.addEventListener("keydown", (e) => {
    if (typing) return;
    const step = { ArrowUp: R.step, ArrowRight: R.step, ArrowDown: -R.step, ArrowLeft: -R.step, PageUp: R.big, PageDown: -R.big }[e.key];
    if (step) { e.preventDefault(); send(R.clamp(value + step), true); }
    else if (e.key === "Home") { e.preventDefault(); send(R.min, true); }
    else if (e.key === "End") { e.preventDefault(); send(R.max, true); }
    else if (e.key === "0") send(R.def, true);
    else if (e.key === "Enter" || e.key === "F2") { e.preventDefault(); typeLevel(); }
  });
  const ctl = { el, readout, typeLevel, get value() { return value; }, set(db) { if (!drag) { value = db; show(db); } } };
  faders.set(key, ctl);
  show(value);
  return ctl;
}
/** "ins:ch1:monitor" -> "ch1:monitor": the same level shown in another place (inspector, Home). */
const baseKey = (key) => key.replace(/^(ins|home):/, "");
/** The level and mute a fader or button key stands for: "ch:mix" or "master:mix". */
function levelOf(key) {
  const k = baseKey(key);
  if (k.startsWith("master:")) return masterLv(k.slice(7));
  if (k.startsWith("trim:")) { const c = S.model.channels.find((x) => x.id === k.slice(5)); return c ? { db: c.trim || 0, mute: false } : null; }
  const i = k.lastIndexOf(":");
  const c = S.model.channels.find((x) => x.id === k.slice(0, i));
  return c ? lv(c, k.slice(i + 1)) : null;
}
const MIX_COLORS = ["#2ee6d6", "#9b7bff", "#5aa9ff", "#ffb547", "#f272b6"];
const mixColor = (mx) => MIX_COLORS[mx.idx % MIX_COLORS.length];
function selected() { const cs = S.model.channels; return cs.find((c) => c.id === selId) || cs[0] || null; }
/** Pick the channel the dock shows. kind "voice" opens Voice FX for it, "fx" shows its effects. */
function selectChannel(c, kind) {
  selId = c.id;
  pref.set("selCh", c.id);
  if (kind === "voice") { voiceChannel = c.id; pref.set("voiceChannel", c.id); return go("voice"); }
  if (kind === "fx") return showFx(c);
  panelSig = ""; dockSig = "";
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
/** Mute: a pad that lights up with its word (the strips), or a speaker icon (iconStyle: Home's bars). */
function muteButton(key, label, onclick, muted, iconStyle) {
  const b = h("button", { type: "button", class: iconStyle ? "mute" : "pad", "data-mute": key, title: label, "aria-label": label, onclick }, iconStyle ? null : h("span", { text: "Mute" }));
  setMuteBtn(b, muted);
  return b;
}
function setMuteBtn(b, muted) {
  b.classList.toggle("on", muted);
  b.setAttribute("aria-pressed", String(muted));
  if (b.classList.contains("mute") && b.dataset.st !== String(muted)) { b.dataset.st = String(muted); b.replaceChildren(icon(muted ? "muted" : "speaker")); }
}

// ============================================================================ render
function render() {
  if (!S || !S.model) return;
  if (panel && panel.id && !S.model.channels.some((c) => c.id === panel.id)) panel = null;
  renderNav();
  renderTop();
  renderBanner();
  if (page === "mixer") renderMixer();
  else if (page === "voice") renderVoicePage();
  else if (page === "studio") renderStudioPage();
  else if (page === "settings") { if (boardSig !== "settings") { boardSig = "settings"; settingsSig = ""; renderSettings(); } }
  else renderDeckPage();
  renderPanel();
  renderDock();
  renderDiscover();
  drawAppsPop();
  updateMicBtn();
  if (S.iconsVersion !== undefined && S.iconsVersion !== iconsVersion) {
    iconsVersion = S.iconsVersion;
    call({ cmd: "icons" }).then((r) => { if (r && r.ok) { const { ok, ...icons } = r; appIcons = icons; boardSig = ""; panelSig = ""; render(); } });
  }
  if (!S.model.setupDone && !setupShown) { setupShown = true; openWizard(pref.get("wizStep", "welcome")); }
  wizOnState();
  if (settingsOpen && settingsTab !== "controls") { // keep the open settings page in step (devices plugged in, defaults changed)
    const sig = JSON.stringify([settingsTab, S.devices, S.model.sink, S.model.monitorDevice, S.model.streamDevice, S.model.latency, S.model.clipGuard, S.model.askNewApps, S.model.pluginFolders, S.status.autostart, S.status.sink, S.version, settingsTab === "plugins" ? [S.scanning, S.scanProgress, S.plugins.length] : 0]);
    if (sig !== settingsSig) { settingsSig = sig; renderSettings(); }
  }
  if (ctl && !ctl.learn) { const sig = JSON.stringify([S.model.midiMaps, S.midiDevices, S.midiBusy, S.controls, S.model.oscPort, S.model.oscLan, S.model.serialPorts, S.model.serialBaud]); if (sig !== ctl.sig) { ctl.sig = sig; drawControllers(); } }
}
// ---- new app prompt: "Discovered VALORANT. Send it to Game?" ----------------------------------
let discoverSig = "";
function renderDiscover() {
  const box = $("discover");
  const list = S.model.setupDone ? (S.newApps || []) : [];
  const targets = S.model.channels.filter((c) => c.kind === "apps");
  const sig = JSON.stringify([list, targets.map((c) => [c.id, c.name, c.color])]);
  if (sig === discoverSig) return;
  discoverSig = sig;
  box.replaceChildren(...list.map((a) => {
    const sug = targets.find((c) => c.id === a.suggest);
    const others = targets.filter((c) => c !== sug).map((c) => ["", c.name, () => jm("app.assign", { exe: a.exe, channel: c.id })]);
    // An InfoBar across the top of the page, like Windows' own: it never covers anything you're working on.
    return h("div", { class: "disc", role: "group", "aria-label": `New app ${a.name}` },
      h("span", { class: "dic", "aria-hidden": "true" }, appIcon(a.exe, "aico") || icon("app")),
      h("div", { class: "dt" }, h("b", { text: a.name }), h("span", { text: sug ? ` is new. Send it to ${sug.name}?` : " is new. It's playing on System. Pick a channel for it?" })),
      h("div", { class: "row-flex" },
        sug ? button(`Send to ${sug.name}`, () => jm("app.assign", { exe: a.exe, channel: sug.id }), { appearance: "primary" }) : null,
        others.length ? button(sug ? "Other" : "Pick channel", (e) => menu(e, [{ header: `Send ${a.name} to` }, ...others]), { ic: "chev" }) : null,
        button("Keep on System", () => jm("app.dismiss", { exe: a.exe }), { appearance: "subtle" })),
      iconButton("x", `Keep ${a.name} on System`, () => jm("app.dismiss", { exe: a.exe })));
  }));
}

function renderNav() {
  if (!$("mark").firstChild) {
    $("mark").append(h("span", { class: "logo", "aria-hidden": "true" }, icon("bars")), h("b", { class: "brandname", text: "Jimmy Mixer" }));
    const items = [];
    PAGES.forEach(([id, name, ic, group], i) => {
      if (group) items.push(h("div", { class: "navgroup", role: "presentation", text: group }));
      items.push(h("button", { type: "button", class: "pgbtn", id: "nav" + id[0].toUpperCase() + id.slice(1), role: "tab", "data-page": id, "aria-label": name,
        title: `${name} (Ctrl+${i + 1})`, onclick: () => go(id) }, icon(ic), h("span", { class: "pgl", text: name })));
    });
    $("pages").replaceChildren(...items);
    $("pbRight").replaceChildren(h("button", { type: "button", class: "pgbtn", id: "navSettings", "data-page": "settings", "aria-label": "Settings", title: "Settings (Ctrl+,)", onclick: () => openSettings() }, icon("gear"), h("span", { class: "pgl", text: "Settings" })));
    $("navToggle").replaceChildren(icon("menu"));
    $("navToggle").addEventListener("click", () => { const wide = !document.body.classList.contains("nav-wide") && !document.body.classList.contains("nav-narrow") ? innerWidth < 1100 : document.body.classList.contains("nav-narrow"); document.body.classList.toggle("nav-wide", wide); document.body.classList.toggle("nav-narrow", !wide); pref.set("navWide", wide); });
    const w = pref.get("navWide", null);
    if (w !== null) document.body.classList.add(w ? "nav-wide" : "nav-narrow");
  }
  for (const b of [...$("pages").querySelectorAll(".pgbtn"), $("navSettings")]) { const on = b.dataset.page === page; b.classList.toggle("on", on); if (b.getAttribute("role") === "tab") { b.setAttribute("aria-selected", String(on)); b.tabIndex = on ? 0 : -1; } else b.setAttribute("aria-current", on ? "page" : "false"); }
  const t = page === "settings" ? "Settings" : (PAGES.find(([id]) => id === page) || [])[1] || "";
  if ($("ptitle").textContent !== t) $("ptitle").textContent = t;
}
// The pane is a tab list: arrow keys move between pages, like Windows' own navigation.
document.addEventListener("keydown", (e) => {
  if (!e.target.closest || !e.target.closest("#pages")) return;
  const d = { ArrowDown: 1, ArrowRight: 1, ArrowUp: -1, ArrowLeft: -1 }[e.key];
  if (!d) return;
  e.preventDefault();
  const i = Math.max(0, PAGES.findIndex(([id]) => id === page));
  const next = PAGES[(i + d + PAGES.length) % PAGES.length][0];
  go(next);
  const b = $("nav" + next[0].toUpperCase() + next.slice(1));
  if (b) b.focus();
});
// ---- deck (deck.js) --------------------------------------------------------------------------
let deckUiObj = null;
/** Made on first use: it takes helpers defined further down this file. */
function deckUi() {
  if (!deckUiObj) deckUiObj = deckPage({ h, icon, button, iconButton, dropdown, fswitch, textInput, msgBar, segmented, toast, menu, modal, closeModal, actions, call, jm, pref, askName, confirmBox,
    channels: () => (S ? S.model.channels : []), mixes: () => (S ? mixList() : []), presets: () => (S ? S.presets : []),
    voices: () => VOICE_IDS.map((id, i) => ({ id, name: voiceNames()[i] || id })), outputs: () => (S && S.devices ? S.devices.render || [] : []), active: () => page === "deck",
    lights: () => studioUi().lights(), obs: () => studioUi().obs(), cams: () => studioUi().cams() });
  return deckUiObj;
}
// ---- lights and OBS (studio.js) --------------------------------------------------------------
let studioObj = null;
function studioUi() {
  if (!studioObj) studioObj = studio({ h, icon, button, iconButton, dropdown, fswitch, textInput, msgBar, segmented, toast, modal, closeModal, actions, call, jm, srow, sgroup, askName, confirmBox, pref,
    settingsShowing: (tab) => settingsOpen && settingsTab === tab, rerender: () => renderSettings(), openSettings: (tab) => openSettings(tab), goStudio: () => { closeModal(); go("studio"); },
    leaveSettings: () => {},
    changed: () => { if (S) { topSig = ""; renderTop(); if (page === "studio") renderStudioPage(); } } });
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
  if (!ALL_PAGES.includes(p)) return;
  if (page === "settings" && p !== "settings") leaveSettingsPage();
  page = p;
  pref.set("page", p);
  if (p !== "mixer") panel = null;
  settingsOpen = p === "settings";
  boardSig = ""; panelSig = ""; topSig = ""; dockSig = "";
  closeAppsPop();
  render();
  $("page").scrollTop = 0;
}
function deviceName(list, id) { const d = (S.devices[list] || []).find((x) => x.id === id); return d ? d.name : ""; }

// ---------------------------------------------------------------------------- page header
// Wave Link's header, right of the page title: the preset, where you listen (the ear), then icons for what's live:
// OBS (record, live, virtual camera), the lights, the apps, the sound's health and the mic. No words where an
// icon says it; every icon has its name as a tooltip and for Narrator.
let topSig = "";
function renderTop() {
  const active = S.presets.find((p) => p.id === S.model.activePreset);
  const st = studioObj;
  const lt = st && st.lights(), ob = st && st.obs();
  const lightsSig = lt && lt.enabled ? lt.lights.filter((l) => l.ticked).map((l) => l.power) : [];
  const obsSig = ob ? [ob.enabled, ob.connected, ob.status, ob.scenes, ob.scene, ob.recording, ob.recPaused, ob.streaming, ob.vcam, ob.replay] : null;
  const sig = JSON.stringify([S.presets, S.model.activePreset, S.presetModified, page, panel && panel.kind, S.apps.length, lightsSig, obsSig, S.health && S.health.dropouts,
    S.model.monitorDevice, S.status.monitorDevice, S.status.monitor, S.devices.render.map((d) => d.id + d.name), S.model.sink, S.model.streamDevice]);
  if (sig === topSig) return;
  topSig = sig;
  const opts = [{ value: "", text: S.presets.length ? "No preset" : "No presets yet" }, ...S.presets.map((p) => ({ value: p.id, text: p.name }))];
  $("presets").replaceChildren(...[
    h("label", { class: "combo", title: "Preset" }, icon("layers"), dropdown(opts, S.model.activePreset || "", (v) => v && jm("preset.apply", { id: v }), { label: "Preset", cls: "preset-dd" })),
    active && S.presetModified ? h("button", { type: "button", class: "ibtn save", "aria-label": `Save ${active.name}`, title: `${active.name} has unsaved changes.\nClick to save them (Ctrl+S)`, onclick: savePreset }, icon("save"), h("i", { class: "dot" })) : null,
    iconButton("dots", "Preset options", (e) => presetMenu(e, active)),
  ].filter(Boolean));
  // Where you listen: the Me mix's device, picked right here like Wave Link's monitoring dropdown.
  const mon = devicePicker("render", S.model.monitorDevice, { noneLabel: "Windows default", label: "You listen on", exclude: [S.model.sink, S.model.streamDevice] }, (v) => jm("device.set", { role: "monitor", id: v || "" }));
  mon.classList.add("mon-dd");
  const monBox = h("label", { class: "combo" + (S.status.monitor !== "ok" ? " bad" : ""), title: S.status.monitor !== "ok" ? S.status.monitor : "You listen on" }, icon("ear"), mon);
  const air = st ? st.onAir() : null;
  $("onair").replaceChildren(...(air ? [air] : []));
  const right = [monBox];
  const lightsBtn = st && st.lightsButton();
  if (lightsBtn) right.push(lightsBtn);
  const appsOpen = panel && panel.kind === "apps";
  right.push(h("button", { type: "button", class: "ibtn appsbtn", "aria-pressed": String(!!appsOpen), "aria-label": `Apps, ${S.apps.length}`, title: "Apps: what's playing and which channel it's on", onclick: () => togglePanel({ kind: "apps" }) },
    icon("apps"), S.apps.length ? h("span", { class: "badge", text: String(S.apps.length) }) : null));
  right.push(healthButton());
  right.push(h("button", { type: "button", class: "ibtn micbtn", id: "micBtn", onclick: toggleMic }, icon("mic")));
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
  b.setAttribute("aria-label", !c ? "No mic" : "Mute mic");
  b.title = !c ? "No mic channel" : muted ? `${c.name} is muted everywhere. Click to unmute.` : `${c.name} is live. Click to mute it everywhere.`;
  if (b.dataset.st !== String(muted)) { b.dataset.st = String(muted); b.replaceChildren(icon(muted ? "micoff" : "mic")); }
}
function presetMenu(e, p) {
  const saveAs = () => askName("Save as a new preset", "Everything as it is now: channels, levels, mutes and effects.", "", (name) => jm("preset.save", { name }).then((r) => r.ok && toast(`Saved ${name}`)));
  const items = [];
  if (p) items.push({ header: p.name }, ["save", `Save changes to ${p.name}`, S.presetModified ? savePreset : null]);
  items.push(["plus", "Save as a new preset...", saveAs]);
  if (p) items.push(null, ["edit", "Rename...", () => askName("Rename preset", "", p.name, (name) => jm("preset.rename", { id: p.id, name }))], null, ["trash", "Delete", () => deletePreset(p), "danger"]);
  menu(e, items);
}
/** Deleting a preset can't be undone in the engine, so it asks first. */
function deletePreset(p) {
  confirmBox(`Delete ${p.name}?`, "The preset goes. Your current setup stays as it is.", "Delete", () => jm("preset.delete", { id: p.id }).then((r) => r.ok && toast(`Deleted ${p.name}`)));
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
  b.replaceChildren(msgBar("warning", msg, action ? button(action[0], action[1]) : null, action2 ? button(action2[0], action2[1], { appearance: "subtle" }) : null));
  b.classList.remove("hidden");
}
// ---- dropout monitor (status bar) -----------------------------------------------------------------
function healthButton() {
  const n = (S.health && S.health.dropouts) || 0;
  return h("button", { type: "button", class: "ibtn health" + (n ? " bad" : ""), onclick: openHealth, "aria-label": "Audio dropouts", title: n ? `${n} audio dropout${n === 1 ? "" : "s"}. Click for what happened.` : "No audio dropouts" },
    icon("health"), n ? h("span", { class: "badge", text: String(n) }) : null);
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
  return JSON.stringify([page, [...links], m.monitorDevice, m.streamDevice, m.monitorAlt, (m.mixes || []).map((x) => [x.id, x.name, x.icon, x.outputs]), S.status.outputs, S.status.monitorDevice, S.status.monitor, S.status.stream,
    m.channels.map((c) => [c.id, c.name, c.kind, c.color, c.icon, c.device, c.status, c.plugins.map((p) => [p.uid, p.bypass, !!p.error]), !!c.fxCrashed, appCount(c), channelSub(c), voiceOn(c)]), iconsVersion,
    S.devices.render.map((d) => d.id + d.name), appsPop && appsPop.id]);
}
function renderMixer() {
  const sig = mixerSignature();
  if (sig !== boardSig) {
    boardSig = sig;
    for (const k of [...faders.keys()]) if (!k.startsWith("ins:")) faders.delete(k);
    $("page").replaceChildren(mixerView());
  }
  markSelected();
  syncLevels();
}
/** Picking a channel only moves the highlight: the strips stay put, so a double-click on a name still renames it. */
function markSelected() {
  const id = dockOpen && selected() ? selected().id : null;
  for (const card of document.querySelectorAll(".chcard[data-ch]")) {
    const on = card.dataset.ch === id;
    card.classList.toggle("sel", on);
    const who = card.querySelector(".who");
    if (who) who.setAttribute("aria-pressed", String(on));
  }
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
// ---------------------------------------------------------------------------- Mixes page
// Wave Link 3's routing table: channels down the left, mixes along the top, and one level (with its meter and
// mute) where each channel meets each mix. A channel's own card holds its mute-everywhere, its input gain and
// its effects. Click a channel for its settings and effects, in the pane on the right.
const mixIcon = (mx) => mx.idx === 0 ? "headphones" : mx.idx === 1 ? "broadcast" : mx.icon || "layers";
const mixRole = (mx) => mx.idx === 0 ? "What you hear" : mx.idx === 1 ? "What OBS and calls get" : "Its own mix";
function mixerView() {
  const mxs = mixList(), cur = dockOpen ? selected() : null;
  const grid = h("div", { class: "wlgrid", style: { "--n": String(mxs.length) }, role: "table", "aria-label": "Channels and mixes", "aria-rowcount": String(S.model.channels.length + 1) },
    h("div", { class: "wlrow head", role: "row" },
      h("div", { class: "corner", role: "columnheader" }, h("span", { class: "sr", text: "Channel" })),
      ...mxs.map(mixHead),
      mxs.length < 5 ? h("div", { class: "addmix", role: "columnheader" }, iconButton("plus", "Add a mix", addMixDialog)) : h("div", { class: "addmix", role: "columnheader" })),
    ...S.model.channels.map((c) => h("div", { class: "wlrow", role: "row", "data-row": c.id }, channelCard(c, !!cur && cur.id === c.id), ...mxs.map((mx) => cellEl(c, mx)), h("div", { class: "rowend", "aria-hidden": "true" }))),
    h("div", { class: "wlrow foot", role: "row" }, h("div", { class: "createcell", role: "cell" }, h("button", { type: "button", class: "create", onclick: openAddChannel }, icon("plus"), h("span", { text: "Create channel" })))));
  return h("div", { class: "mixes" }, grid);
}
/** A mix along the top: its icon, name and where it plays; its volume, meter and mute under them. */
function mixHead(mx) {
  const L = masterLv(mx.id), key = "master:" + mx.id, devs = mixDevices(mx), main = devs[0];
  const f = makeFader({ key, label: `${mx.name} volume`, onSet: (db) => call({ cmd: "master.level", mix: mx.id, db }) });
  f.set(L.db);
  const nm = h("b", { class: "mn", text: mx.name, title: mx.idx >= 2 ? "Double-click to rename" : null });
  if (mx.idx >= 2) nm.addEventListener("dblclick", () => inlineRename(nm, mx.name, (v) => jm("mix.rename", { mix: mx.id, name: v })));
  const devText = main ? (shortDevice(main.text) || main.text) + (devs.length > 1 ? `, +${devs.length - 1}` : "") : "No device";
  return h("div", { class: "mhead" + (L.mute ? " off" : ""), role: "columnheader", "data-mix": mx.id, "data-cell": key, title: `${mx.name}: ${mixRole(mx)}` },
    h("div", { class: "mtop" },
      h("span", { class: "mic" }, mx.idx >= 2 && !mx.icon ? h("b", { text: String(mx.idx + 1) }) : icon(mixIcon(mx))),
      h("div", { class: "mw" }, nm,
        h("button", { type: "button", class: "mdev" + (main && main.bad ? " bad" : ""), title: main ? `${devText}\n${main.title}. Click to change.` : "Pick where this mix plays", onclick: (e) => outputMenu(e, mx, main) },
          main && main.bad ? icon("alert") : null, h("span", { text: devText }), icon("chev"))),
      mx.idx === 0 ? h("span", { class: "ear", role: "img", title: "You hear this mix", "aria-label": "You hear this mix" }, icon("ear")) : null,
      iconButton("dots", `${mx.name} options`, (e) => mixMenu(e, mx))),
    h("div", { class: "mrow" }, muteButton(key, `Mute ${mx.name}`, () => jm("master.mute", { mix: mx.id }), L.mute, true), f.el));
}
/** Where a channel meets a mix: mute and level, with the level's meter in the track. */
function cellEl(c, mx) {
  const key = c.id + ":" + mx.id, L = lv(c, mx.id);
  const f = makeFader({ key, label: `${c.name} in ${mx.name}`, onSet: (db, prev) => channelLevel(c, mx.id, db, prev) });
  f.set(L.db);
  return h("div", { class: "cell" + (L.mute ? " off" : ""), role: "cell", "data-cell": key },
    muteButton(key, `Mute ${c.name} in ${mx.name}`, () => jm("channel.mute", { id: c.id, mix: mx.id }), L.mute, true), f.el);
}
/** The picture on a channel: the apps playing on it, else its own icon on its colour. */
function channelPic(c) {
  const playing = (c.kind === "apps" || c.kind === "system") ? S.apps.filter((a) => a.channel === c.id && a.active).map((a) => appIcon(a.exe, "aico")).filter(Boolean) : [];
  if (playing.length) return h("span", { class: "cpic apps n" + Math.min(4, playing.length), "aria-hidden": "true" }, ...playing.slice(0, 4));
  return h("span", { class: "cpic", style: { "--ch": c.color, "--ch-ink": inkFor(c.color) }, "aria-hidden": "true" }, icon(c.icon));
}
/** A channel down the left: its picture and name, mute everywhere, input gain and its effects. */
function channelCard(c, sel) {
  const fxOn = c.plugins.filter((p) => !p.bypass).length, fxErr = c.fxCrashed || c.plugins.some((p) => p.error);
  const bad = (c.kind === "input" || c.kind === "loopback") && c.status !== "ok";
  const sub = bad ? c.status : channelSub(c);
  const nm = h("b", { class: "nm", text: c.name });
  nm.addEventListener("dblclick", (e) => { e.stopPropagation(); inlineRename(nm, c.name, (v) => jm("channel.update", { id: c.id, name: v })); });
  const vo = voiceOn(c);
  const who = h("div", { class: "who", role: "button", tabindex: "0", draggable: "true", "aria-pressed": String(sel),
    title: `${c.name}\nClick for its settings and effects. Drag to move it. Double-click the name to rename it.` },
    channelPic(c), h("span", { class: "cw" }, nm, sub ? h("small", { class: "sub" + (bad ? " bad" : ""), text: sub, title: sub }) : null),
    vo ? h("span", { class: "tag", title: `Voice FX: ${voiceNames()[vo]}` }, icon(VOICE_ICONS[vo] || "masks")) : null,
    links.has(c.id) ? h("span", { class: "tag", title: "Its levels move together in every mix" }, icon("link")) : null);
  // A click on the name waits a moment, in case it's the first half of a double-click to rename (opening the pane
  // folds the navigation pane, which would move the name out from under the second click).
  let clickT = 0;
  who.addEventListener("click", (e) => {
    if (e.target.isContentEditable) return;
    clearTimeout(clickT);
    if (e.target.closest(".nm")) clickT = setTimeout(() => openPane(c, "settings"), 260); else openPane(c, "settings");
  });
  nm.addEventListener("dblclick", () => clearTimeout(clickT));
  who.addEventListener("keydown", (e) => { if ((e.key === "Enter" || e.key === " ") && !e.target.isContentEditable) { e.preventDefault(); openPane(c, "settings"); } });
  const allMuted = mixList().every((mx) => lv(c, mx.id).mute);
  const muteAll = h("button", { type: "button", class: "mute", "data-muteall": c.id, title: allMuted ? `Unmute ${c.name} everywhere` : `Mute ${c.name} in every mix`, "aria-label": `Mute ${c.name} in every mix`,
    onclick: () => jm("channel.mute", { id: c.id, mix: "all", mute: !mixList().every((mx) => lv(S.model.channels.find((x) => x.id === c.id) || c, mx.id).mute) }) }, icon(allMuted ? "muted" : "speaker"));
  const gain = makeFader({ key: "trim:" + c.id, label: `${c.name} input gain`, range: TRIM_RANGE, meter: c.id + ":in", onSet: (v) => call({ cmd: "channel.update", id: c.id, trim: v }) });
  gain.set(c.trim || 0);
  const fx = h("button", { type: "button", class: "fxbtn" + (fxOn ? " on" : "") + (fxErr ? " err" : ""),
    title: fxErr ? "Effects stopped. Click to see why and reload them." : c.plugins.length ? `Effects: ${fxOn} of ${c.plugins.length} on` : "Effects: none yet. Click to add some.",
    "aria-label": fxErr ? `Effects on ${c.name} stopped` : `Effects on ${c.name}`, onclick: (e) => { e.stopPropagation(); showFx(c); } }, icon(fxErr ? "alert" : "activity"));
  const card = h("div", { class: "chcard" + (sel ? " sel" : ""), role: "rowheader", "data-ch": c.id, style: { "--ch": c.color } }, who, h("div", { class: "cctl" }, muteAll, gain.el, fx));
  card.addEventListener("contextmenu", (e) => { if (e.target.closest("input")) return; e.preventDefault(); channelMenu(e, c); });
  acceptApps(card, c);
  dragChannel(card, who, c);
  return card;
}
/** Puts a channel before position `before` (0 = first, channels.length = last). */
function moveChannel(id, before) {
  const from = S.model.channels.findIndex((x) => x.id === id);
  if (from < 0) return;
  const index = from < before ? before - 1 : before;
  if (index !== from) jm("channel.move", { id, index });
}
/** Drag a channel by its name to move it up or down; the line shows where it lands. Alt+Up/Down does the same. */
function dragChannel(card, head, c) {
  head.addEventListener("dragstart", (e) => {
    closeAppsPop();
    e.dataTransfer.setData("text/x-jm-ch", c.id);
    e.dataTransfer.effectAllowed = "move";
    try { e.dataTransfer.setDragImage(card, 40, 24); } catch { /* fine without it */ }
    requestAnimationFrame(() => { card.classList.add("dragging"); document.body.classList.add("chdrag"); });
  });
  head.addEventListener("dragend", () => { card.classList.remove("dragging"); document.body.classList.remove("chdrag"); document.querySelectorAll(".dropt, .dropb").forEach((x) => x.classList.remove("dropt", "dropb")); });
  const below = (e) => { const r = card.getBoundingClientRect(); return e.clientY > r.top + r.height / 2; };
  card.addEventListener("dragover", (e) => {
    if (!e.dataTransfer.types.includes("text/x-jm-ch")) return;
    e.preventDefault();
    const b = below(e);
    card.classList.toggle("dropb", b);
    card.classList.toggle("dropt", !b);
  });
  card.addEventListener("dragleave", (e) => { if (!card.contains(e.relatedTarget)) card.classList.remove("dropt", "dropb"); });
  card.addEventListener("drop", (e) => {
    const id = e.dataTransfer.getData("text/x-jm-ch");
    card.classList.remove("dropt", "dropb");
    if (!id) return;
    e.preventDefault();
    const i = S.model.channels.findIndex((x) => x.id === c.id);
    if (id !== c.id) moveChannel(id, below(e) ? i + 1 : i);
  });
  card.addEventListener("keydown", (e) => {
    if (!e.altKey || (e.key !== "ArrowUp" && e.key !== "ArrowDown") || e.target.closest(".sl")) return;
    e.preventDefault();
    const i = S.model.channels.findIndex((x) => x.id === c.id);
    const to = e.key === "ArrowUp" ? i - 1 : i + 1;
    if (to < 0 || to >= S.model.channels.length) return;
    jm("channel.move", { id: c.id, index: to }).then(() => setTimeout(() => { const n = document.querySelector(`.chcard[data-ch="${c.id}"] .who`); if (n) n.focus(); }, 60));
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
  const idle = c.kind === "apps" ? (c.apps || []).filter((exe) => !S.apps.some((a) => a.exe === exe) && !(S.elsewhere || []).some((a) => a.exe === exe)).sort() : [];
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
    h("div", { class: "aphead", style: { "--ch": c.color, "--ch-ink": inkFor(c.color) } }, h("span", { class: "mtile" }, icon(c.icon)),
      h("div", { class: "aptitle" }, h("b", { text: c.name }), h("small", { text: c.kind === "system" ? "Apps without a channel of their own" : `${playing.filter((a) => a.active).length} playing, ${playing.length + idle.length} in all` })),
      iconButton("x", "Close", closeAppsPop)),
    h("div", { class: "aplist" }, ...list),
    h("div", { class: "apfoot" }, c.kind === "apps" ? button("Add an app", () => { closeAppsPop(); openAddApp(c.id); }, { appearance: "subtle", ic: "plus" }) : null,
      button("Manage apps", () => { closeAppsPop(); openApps(); }, { appearance: "subtle", ic: "apps" })));
  placeAppsPop();
}
function placeAppsPop() {
  if (!appsPop) return;
  const a = appsPop.anchor && appsPop.anchor.isConnected ? appsPop.anchor : document.querySelector(`.chcard[data-ch="${appsPop.id}"] .who`);
  if (a) appsPop.anchor = a;
  const r = a ? a.getBoundingClientRect() : { left: 80, bottom: 80, top: 80 };
  const m = appsPop.el.getBoundingClientRect();
  let y = r.bottom + 6;
  if (y + m.height > innerHeight - 8) y = Math.max(8, r.top - m.height - 6);
  appsPop.el.style.left = Math.max(8, Math.min(r.left - 8, innerWidth - m.width - 8)) + "px";
  appsPop.el.style.top = y + "px";
}
document.addEventListener("mousedown", (e) => { if (appsPop && !appsPop.el.contains(e.target) && !(openMenuEl && openMenuEl.contains(e.target)) && !(e.target.closest && e.target.closest(".who"))) closeAppsPop(); });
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
    if (r.ok) { closeModal(); toast("Mix added. Pick where it plays under its name, at the top."); }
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
  if (mixDevices(mx).length < 4) items.unshift(["plus", `Also play ${mx.name} on another device...`, (ev) => addOutputMenu(e, mx)], null);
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
    ["fx", "Effects", () => showFx(c)],
    ["gear", "Settings", () => openPane(c, "settings")],
    ["edit", "Name, color and icon...", () => openEditChannel(c)],
    ["wand", "Voice assistant", c.kind === "input" ? () => openVoice(c.id) : null], // (a null action hides the item; a null item is a divider)
    c.kind === "apps" || c.kind === "system" ? ["apps", "Apps on this channel", () => openAppsPop({ stopPropagation() {}, currentTarget: document.querySelector(`.chcard[data-ch="${c.id}"] .who`) || e.currentTarget }, c)] : null,
    null,
    [allMuted ? "speaker" : "muted", allMuted ? "Unmute everywhere" : "Mute in every mix", () => jm("channel.mute", { id: c.id, mix: "all", mute: !allMuted })],
    ["link", links.has(c.id) ? "Unlink faders" : "Link faders (one move changes every mix)", () => toggleLink(c.id)],
    null,
    ["up", "Move up", i > 0 ? () => jm("channel.move", { id: c.id, index: i - 1 }) : null],
    ["down", "Move down", i < S.model.channels.length - 1 ? () => jm("channel.move", { id: c.id, index: i + 1 }) : null],
    null,
    c.kind === "system" ? null : ["trash", "Remove channel...", () => removeChannel(c), "danger"],
  ]);
}

// ============================================================================ side panel (Voice FX or apps)
function togglePanel(p, forceOpen) {
  const same = panel && p && panel.kind === p.kind;
  panel = same && !forceOpen ? null : p;
  boardSig = ""; panelSig = ""; topSig = ""; dockSig = "";
  render();
}
function openApps() { togglePanel({ kind: "apps" }, true); }
function closePanel() { panel = null; boardSig = ""; panelSig = ""; topSig = ""; dockSig = ""; render(); }
/** The side panel (right): Voice FX or the apps list, on any page. */
function renderPanel() {
  const box = $("inspector");
  if (!panel) { box.classList.add("hidden"); panelSig = ""; return; }
  box.classList.remove("hidden");
  if (panel.kind === "apps") renderAppsPanel(box);
  else renderVoicePanel(box);
}
/** Show a channel's effects in the pane; with a uid, the full editor opens on that effect. */
function showFx(c, uid) {
  openPane(c, "effects");
  if (uid) openFxEditor(c, uid);
}
/** Re-render without losing focus in a search box. */
function keepFocus(box, fn) {
  const a = document.activeElement;
  const key = a && a.getAttribute && box.contains(a) ? a.getAttribute("data-k") : null;
  fn();
  if (key) { const n = box.querySelector(`[data-k="${key}"]`); if (n) n.focus(); }
}

// ---- Voice FX ----------------------------------------------------------------------------------
let voicePageSig = "";
function renderVoicePage() {
  if (boardSig !== "voice") { boardSig = "voice"; voicePageSig = ""; }
  renderVoicePanel($("page"), true);
}
function renderVoicePanel(box, asPage) {
  const c = voiceTarget();
  const names = voiceNames();
  const on = voiceOn(c);
  const hear = c ? !lv(c, "monitor").mute : false;
  const sig = JSON.stringify(["voice", c && c.id, on, hear, names, voiceChannels().map((x) => [x.id, x.name])]);
  if (asPage ? sig === voicePageSig : sig === panelSig) return;
  if (asPage) voicePageSig = sig; else panelSig = sig;
  const head = asPage ? null : h("div", { class: "ph" }, icon("masks"), h("span", { class: "t", text: "Voice FX" }), h("span", { class: "grow" }), iconButton("x", "Close", closePanel));
  const body = h("div", { class: "pbody vfx" + (asPage ? " vfxpage" : "") });
  if (!c) {
    body.append(h("div", { class: "pempty", text: "Add a mic channel to use Voice FX." }));
    return keepFocus(box, () => box.replaceChildren(...[head, body].filter(Boolean)));
  }
  const pick = (id) => jm("voicefx.set", { channel: c.id, voice: id, toggle: true });
  const chans = voiceChannels();
  body.append(h("div", { class: "vfxtop" },
    chans.length > 1 ? dropdown(chans.map((x) => ({ value: x.id, text: x.name })), c.id, (v) => { voiceChannel = v; pref.set("voiceChannel", v); panelSig = ""; voicePageSig = ""; render(); }, { label: "Mic", cls: "vfxch" }) : h("span", { class: "vfxmic" }, icon(c.icon), c.name),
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
  keepFocus(box, () => box.replaceChildren(...[head, body].filter(Boolean)));
}

// ---- apps ------------------------------------------------------------------------------------
function renderAppsPanel(box) {
  const targets = S.model.channels.filter((c) => c.kind === "apps" || c.kind === "system");
  const sig = JSON.stringify(["apps", S.apps, S.elsewhere, targets.map((c) => [c.id, c.name, c.apps, c.color]), appFilter, S.model.sink, iconsVersion]);
  if (sig === panelSig) return;
  panelSig = sig;
  const q = appFilter.trim().toLowerCase();
  const match = (name, exe) => !q || (name + " " + exe).toLowerCase().includes(q);
  const chOpts = targets.map((c) => ({ value: c.id, text: c.name }));
  const row = (exe, name, active, channel, running, device) => {
    const r = h("div", { class: "app-row" + (running ? "" : " idle"), draggable: "true", title: `${exe}${running ? "" : " (not running)"}. Drag onto a channel.` },
      appIcon(exe, "aico big") || h("i", { class: "st" + (active ? " on" : "") }),
      h("div", { class: "app-nm" }, h("b", { text: name }), h("small", { text: device ? `${exe}, also plays on ${deviceName("render", device) || "another device"}` : exe })),
      dropdown(chOpts, channel, (v) => jm("app.assign", { exe, channel: v }), { label: `Channel for ${name}`, cls: "app-dd" }));
    r.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-app", exe); e.dataTransfer.effectAllowed = "move"; });
    return r;
  };
  const playing = S.apps.filter((a) => match(a.name, a.exe));
  const assigned = [];
  const runningElsewhere = (exe) => (S.elsewhere || []).some((a) => a.exe === exe);
  for (const c of targets) for (const exe of c.apps) if (!S.apps.some((a) => a.exe === exe) && !runningElsewhere(exe) && match(exe, exe)) assigned.push([exe, c.id]);
  const search = textInput({ value: appFilter, placeholder: "Search apps", label: "Search apps", oninput: (v) => { appFilter = v; renderPanel(); } });
  search.setAttribute("data-k", "appsearch");
  const body = h("div", { class: "pbody" }, h("div", { class: "psearch" }, search), h("div", { class: "psec", text: `Playing (${playing.length})` }));
  if (!playing.length) body.append(h("div", { class: "pempty", text: q ? "No matches" : `No apps are playing on ${deviceName("render", S.model.sink) || "the apps device"}.` }));
  for (const a of playing) body.append(row(a.exe, a.name, a.active, a.channel, true, a.device));
  // Apps playing on another device: Jimmy Mixer can't hear them until they play into its device.
  const other = (S.elsewhere || []).filter((a) => match(a.name, a.exe) && !S.apps.some((x) => x.exe === a.exe)); // mixed in already: listed above
  if (other.length) {
    body.append(h("div", { class: "psec", text: `On another device (${other.length})` }),
      h("div", { class: "phint", text: `These play straight to a device, so Jimmy Mixer can't hear them. Send one through and it shows up above. A game may need a restart after.` }));
    for (const a of other) body.append(h("div", { class: "app-row else" },
      appIcon(a.exe, "aico big") || h("span", { class: "apic" }, icon("app")),
      h("div", { class: "app-nm" }, h("b", { text: a.name }), h("small", { text: `Plays on ${deviceName("render", a.device) || "another device"}` })),
      button("Send through", async () => {
        const r = await jm("app.route", { pid: a.pid });
        if (r.ok) toast(r.moved ? `${a.name} now plays through Jimmy Mixer. If it goes quiet, restart it.` : `Windows didn't let Jimmy Mixer move ${a.name}. In the window that opened, set its output to ${deviceName("render", S.model.sink) || "the apps device"}.`);
      }, { appearance: "subtle", title: `Play ${a.name} into ${deviceName("render", S.model.sink) || "the apps device"} so Jimmy Mixer can mix it` })));
  }
  if (assigned.length) {
    body.append(h("div", { class: "psec", text: `Not running (${assigned.length})` }));
    for (const [exe, ch] of assigned) body.append(row(exe, exe.replace(/\.exe$/, ""), false, ch, false));
  }
  keepFocus(box, () => box.replaceChildren(h("div", { class: "ph" }, h("span", { class: "t", text: "Apps" }), h("span", { class: "grow" }),
    button("Add an app", () => openAddApp(), { ic: "plus", appearance: "subtle" }), iconButton("x", "Close", closePanel)), body));
}

// "Add an app": put any program on a channel, running or not. It joins the channel the moment it plays.
async function openAddApp(channelId) {
  const targets = S.model.channels.filter((c) => c.kind === "apps");
  if (!targets.length) return toast("Make an apps channel first (Create channel).", true);
  let ch = targets.some((c) => c.id === channelId) ? channelId : targets[0].id;
  let q = "";
  const list = h("div", { class: "addapp-list", role: "list" }, h("div", { class: "pempty", text: "Looking for programs..." }));
  let running = [];
  const draw = () => {
    const shown = running.filter((a) => !q || (a.name + " " + a.exe).toLowerCase().includes(q));
    list.replaceChildren(...(shown.length ? shown.map((a) => {
      const on = S.model.channels.find((c) => c.id === a.channel);
      return h("div", { class: "addapp-row", role: "listitem" },
        a.icon ? h("img", { class: "aico big", src: a.icon, alt: "" }) : (appIcon(a.exe, "aico big") || h("span", { class: "apic" }, icon("app"))),
        h("div", { class: "app-nm" }, h("b", { text: a.name || a.exe }), h("small", { text: on && on.kind === "apps" ? `${a.exe}, on ${on.name}` : a.exe })),
        button(a.channel === ch ? "Added" : "Add", async () => {
          const r = await jm("app.assign", { exe: a.exe, channel: ch });
          if (r.ok) { a.channel = ch; draw(); toast(`${a.name || a.exe} goes on ${S.model.channels.find((c) => c.id === ch).name} whenever it plays.`); }
        }, { appearance: a.channel === ch ? "subtle" : "primary", disabled: a.channel === ch }));
    }) : [h("div", { class: "pempty", text: q ? "No matches. Use Browse to pick its .exe." : "No programs with a window are open. Use Browse to pick one." })]));
  };
  const pick = dropdown(targets.map((c) => ({ value: c.id, text: c.name })), ch, (v) => { ch = v; draw(); }, { label: "Channel", cls: "addapp-dd" });
  const search = textInput({ value: "", placeholder: "Search programs", label: "Search programs", oninput: (v) => { q = v.trim().toLowerCase(); draw(); } });
  modal(h("h2", { text: "Add an app" }),
    h("p", { class: "mhint", text: "Pick a program that's open, or browse for any .exe. It goes on the channel whenever it plays, even if it isn't playing yet." }),
    field("Channel", "", pick), search, list,
    actions(button("Browse...", () => { jm("app.browse", { channel: ch }); closeModal(); }, { ic: "folder" }), h("span", { class: "grow" }), button("Done", closeModal, { appearance: "primary" })));
  $("modal").classList.add("addapp-win");
  setTimeout(() => search.focus && search.focus(), 50);
  const r = await call({ cmd: "app.running" });
  running = (r && r.ok && r.apps) || [];
  draw();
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
const pluginType = (p) => (p.category || "").replace(/^Fx\|?/, "").replace(/\|/g, ", ") || "Effect";

// ---- channel kinds ----------------------------------------------------------------------------------
const KIND_TEXT = { input: "Input device", loopback: "Playback capture", apps: "Apps", system: "System (every other app)" };
const MODES = [{ value: "stereo", text: "Stereo" }, { value: "mono", text: "Mono (mix left + right)" }, { value: "left", text: "Left only" }, { value: "right", text: "Right only" }];
function fmtTrim(v) { return (v > 0 ? "+" : "") + Number(v).toFixed(1) + " dB"; }

function watchFx(id) {
  if (id === watched) return;
  watched = id;
  call({ cmd: "fx.watch", channel: id });
}
// ============================================================================ the pane: one channel's effects and settings
// Opens on the right when you click a channel (Settings) or its effects button (Effects). Effects shows every
// effect as a card with the knobs that matter and what it's doing right now; "All settings" opens the full editor.
let dockSig = "";
const dockKnobs = new Map(); // "uid:param" -> { k, at } (and "trim")
let paneTab = pref.get("paneTab", "effects") === "settings" ? "settings" : "effects";
let advSel = null;              // uid of the effect the full editor shows
function setDock(open) { dockOpen = open; pref.set("dock", open); dockSig = ""; render(); }
function openPane(c, tab) {
  selId = c.id;
  pref.set("selCh", c.id);
  if (tab) { paneTab = tab; pref.set("paneTab", tab); }
  dockOpen = true; pref.set("dock", true);
  dockSig = ""; panel = null;
  if (page !== "mixer") go("mixer"); else render();
}
function setPaneTab(t) { paneTab = t; pref.set("paneTab", t); dockSig = ""; renderDock(); }
function renderDock() {
  const box = $("dock"), c = selected();
  document.body.classList.toggle("pane-open", page === "mixer" && !!c && dockOpen);
  if (page !== "mixer" || !c || !dockOpen) { box.classList.add("hidden"); dockSig = ""; watchFx(""); drawFxEditor(); return; }
  box.classList.remove("hidden");
  if (!c.plugins.some((p) => p.uid === advSel)) advSel = c.plugins[0] ? c.plugins[0].uid : null;
  // Built-in editors update in place; their settings stay out of the signature so a drag isn't interrupted.
  for (const p of c.plugins) if (p.builtin && editors.has(p.uid)) editors.get(p.uid).update(p);
  const live = new Set(S.model.channels.flatMap((x) => x.plugins.map((p) => p.uid)));
  for (const uid of [...editors.keys()]) if (!live.has(uid)) editors.delete(uid); // removed effects don't keep their editors
  const dev = (S.devices[c.kind === "input" ? "capture" : "render"] || []).map((d) => [d.id, d.name, d.channels]);
  const sig = JSON.stringify([c.id, c.name, c.color, c.icon, c.kind, c.device, c.status, c.inputs, c.channels, c.invert, c.apps, c.sources, c.sourcesLive, c.fxLate, links.has(c.id),
    c.plugins.map((p) => [p.uid, p.name, p.bypass, p.error, p.pluginId, p.latencyMs, p.mono]), c.fxCrashed, c.fxCulprit, paneTab, chainClip, (S.builtins || []).length, dev,
    S.apps.filter((a) => a.channel === c.id), iconsVersion, mixList().map((m) => m.id), S.model.sink, S.status.monitorDevice, S.model.streamDevice, voiceOn(c)]);
  if (sig !== dockSig) { dockSig = sig; buildDock(box, c); }
  const now = performance.now(); // follow changes made elsewhere (an editor, a deck dial), but not while turning here
  for (const p of c.plugins) if (p.params) for (const [id, v] of Object.entries(p.params)) { const d = dockKnobs.get(p.uid + ":" + id); if (d && now - d.at > 600) d.k.set(v); }
  const t = dockKnobs.get("trim");
  if (t && now - t.at > 600) t.k.set(c.trim);
  watchFx(paneTab === "effects" || fxEd ? c.id : "");
  drawFxEditor();
}
function buildDock(box, c) {
  dockKnobs.clear();
  dockMeters.clear();
  const fxCount = c.plugins.length;
  const tab = (id, label) => h("button", { type: "button", class: "ptab", role: "tab", id: "ptab-" + id, "aria-selected": String(paneTab === id), "aria-controls": "pbody", tabindex: paneTab === id ? "0" : "-1", onclick: () => setPaneTab(id) }, label);
  const tabs = h("div", { class: "ptabs", role: "tablist", "aria-label": `${c.name}` }, tab("effects", fxCount ? `Effects (${fxCount})` : "Effects"), tab("settings", "Settings"));
  tabs.addEventListener("keydown", (e) => { const d = { ArrowRight: 1, ArrowLeft: -1 }[e.key]; if (!d) return; e.preventDefault(); setPaneTab(paneTab === "effects" ? "settings" : "effects"); requestAnimationFrame(() => { const b = $("ptab-" + paneTab); if (b) b.focus(); }); });
  const nm = h("h2", { text: c.name, title: "Double-click to rename" });
  nm.addEventListener("dblclick", () => inlineRename(nm, c.name, (v) => jm("channel.update", { id: c.id, name: v })));
  const head = h("div", { class: "pnhead" }, channelPic(c), h("div", { class: "pnw" }, nm, h("small", { text: KIND_TEXT[c.kind] || "" })),
    iconButton("edit", "Name, color and icon", () => openEditChannel(c)), iconButton("x", "Close", () => setDock(false)));
  box.replaceChildren(head, tabs, h("div", { class: "pbody", id: "pbody", role: "tabpanel", "aria-labelledby": "ptab-" + paneTab }, paneTab === "settings" ? identCard(c) : procCard(c)));
}
/** Left: the channel itself. Its name, where it comes from, how loud it comes in, and its settings. */
function identCard(c) {
  const myApps = (S.apps || []).filter((a) => a.channel === c.id);
  const out = [];
  if (c.kind === "input" || c.kind === "loopback") {
    const device = c.kind === "input" ? devicePicker("capture", c.device, { noneLabel: "No device", label: `${c.name} device` }, (v) => jm("channel.update", { id: c.id, device: v || "" }))
      : devicePicker("render", c.device, { noneLabel: "No device", label: `${c.name} device`, exclude: [S.model.sink, S.status.monitorDevice, S.model.streamDevice] }, (v) => jm("channel.update", { id: c.id, device: v || "" }));
    out.push(h("div", { class: "ifield" }, h("span", { class: "lbl", text: "Comes from" }), device), c.status !== "ok" ? h("p", { class: "hint bad", text: c.status }) : null);
  }
  let last = 0;
  const trim = knob({ label: "Input gain", min: -24, max: 24, step: 0.5, def: 0, value: c.trim, size: 46, format: (v) => (v > 0 ? "+" : v < 0 ? "−" : "") + Math.abs(v).toFixed(1) + " dB",
    onChange: (v, final) => { const d = dockKnobs.get("trim"); const now = performance.now(); if (d) d.at = now; if (final || now - last > 60) { last = now; call({ cmd: "channel.update", id: c.id, trim: v }); } } });
  dockKnobs.set("trim", { k: trim, at: 0 });
  out.push(h("div", { class: "ilevel" }, h("div", { class: "ilw" }, h("span", { class: "lbl", text: "Coming in" }), h("div", { class: "meter" }, meterEl(c.id + ":in", true))), trim.el));
  if (c.kind === "apps" || c.kind === "system") {
    const idle = c.kind === "apps" ? (c.apps || []).filter((e) => !myApps.some((a) => a.exe === e)) : [];
    out.push(h("div", { class: "ifield" }, h("span", { class: "lbl", text: myApps.length ? "Playing here" : c.kind === "system" ? "Everything else plays here" : "No apps here yet" }),
      myApps.length || idle.length ? h("div", { class: "chips" }, ...myApps.map((a) => h("span", { class: "chip" + (a.active ? "" : " idle"), title: a.active ? `${a.name} is playing` : `${a.name} is quiet` }, appIcon(a.exe), h("span", { text: a.name }))),
        ...idle.map((e) => h("span", { class: "chip idle", title: "Not running" }, h("span", { text: e.replace(/\.exe$/i, "") })))) : null,
      button("Manage apps", openApps, { appearance: "subtle", ic: "apps" })));
  }
  const allMuted = mixList().every((mx) => lv(c, mx.id).mute);
  out.push(h("div", { class: "irow" }, h("span", { text: "Mute everywhere" }),
    h("button", { type: "button", class: "mute", "data-muteall": c.id, title: allMuted ? `Unmute ${c.name} everywhere` : `Mute ${c.name} in every mix`, "aria-label": `Mute ${c.name} in every mix`,
      onclick: () => jm("channel.mute", { id: c.id, mix: "all", mute: !mixList().every((mx) => lv(S.model.channels.find((x) => x.id === c.id) || c, mx.id).mute) }) }, icon(allMuted ? "muted" : "speaker"))));
  out.push(h("div", { class: "irow" }, h("span", { text: "Move its faders together" }), fswitch(links.has(c.id), () => toggleLink(c.id), "Link faders: one move changes every mix")));
  // The rest of the settings, folded away until wanted.
  const capture = c.kind === "apps" || c.kind === "system" ? (c.sources ? `${c.sourcesLive} of ${c.sources} apps captured` : "No apps playing")
    : c.status && c.status !== "ok" ? c.status : c.sourcesLive ? "Running" : "Not running";
  const host = !c.plugins.length ? "Not needed (no effects)" : c.fxCrashed ? "Crashed" : "Running in its own process";
  const kv = (k, v, bad) => h("div", { class: "kv" }, h("span", { text: k }), h("b", { class: bad ? "bad" : "", text: v }));
  const more = h("details", { class: "imore" }, h("summary", {}, h("span", { text: "More settings" }), icon("chev")),
    c.kind === "input" ? hwChannelPicker(c) : null,
    h("div", { class: "ifield" }, h("span", { class: "lbl", text: "Channels" }), dropdown(MODES, c.channels || "stereo", (v) => jm("channel.update", { id: c.id, channels: v }), { label: "Channels" })),
    h("div", { class: "irow" }, h("span", { text: "Invert phase" }), fswitch(!!c.invert, (on) => jm("channel.update", { id: c.id, invert: on }), "Invert phase")),
    kv("Type", KIND_TEXT[c.kind] || c.kind), kv("Capture", capture, (c.kind === "input" || c.kind === "loopback") && capture !== "Running"), kv("Format", "48 kHz, 32-bit float, 5 ms blocks"),
    kv("Effects host", host, !!c.fxCrashed), c.fxLate ? kv("Late effect blocks", `${c.fxLate} (CPU was busy)`, true) : null,
    c.kind !== "system" ? button("Remove channel", () => removeChannel(c), { appearance: "danger", ic: "trash" }) : null);
  more.open = pref.get("identMore", false);
  more.addEventListener("toggle", () => pref.set("identMore", more.open));
  out.push(more);
  return h("section", { class: "ident", "aria-label": `${c.name} settings` }, ...out);
}
/** Right: the effects. */
function procCard(c) {
  const on = c.plugins.filter((p) => !p.bypass), lat = on.reduce((t, p) => t + (p.latencyMs || 0), 0);
  const allOff = c.plugins.length > 0 && c.plugins.every((p) => p.bypass);
  const pasteFrom = chainClip && chainClip !== c.id && S.model.channels.find((x) => x.id === chainClip);
  const summary = c.plugins.length ? `${on.length} of ${c.plugins.length} on${lat ? `, adds ${lat.toFixed(1)} ms` : ""}` : "None yet";
  const head = h("div", { class: "phead" },
    c.plugins.length ? h("label", { class: "onoff" }, fswitch(!allOff, () => jm("chain.bypass", { channel: c.id }), allOff ? "Turn every effect on" : "Bypass every effect"), h("span", { text: summary })) : h("span", { class: "dsub", text: summary }),
    h("span", { class: "grow" }),
    c.kind === "input" ? iconButton("wand", "Voice assistant: builds effects for your voice", () => openVoice(c.id)) : null,
    iconButton("copy", "Copy these effects", () => { chainClip = c.id; toast(`Copied ${c.plugins.length} effect${c.plugins.length === 1 ? "" : "s"}. Paste them on another channel.`); dockSig = ""; renderDock(); }, { disabled: !c.plugins.length }),
    iconButton("paste", pasteFrom ? `Paste the effects from ${pasteFrom.name}` : "Paste effects (copy them from another channel first)", (e) => pasteMenu(e, c, pasteFrom), { disabled: !pasteFrom }),
    button("Add effect", () => openFxPicker(c, null), { appearance: "primary", ic: "plus" }));
  const out = [head];
  if (c.fxCrashed) {
    const culprit = c.plugins.find((p) => p.uid === c.fxCulprit);
    out.push(msgBar("error", culprit ? `${culprit.name} crashed. Your audio kept playing without effects.` : "The effects on this channel stopped. Your audio kept playing without them.",
      button("Reload", () => jm("chain.reload", { channel: c.id }), { appearance: "primary", ic: "refresh", title: culprit ? `Restart the effects with ${culprit.name} switched off` : "Restart the effects" })));
  }
  if (!c.plugins.length) {
    out.push(h("div", { class: "fxnone" }, icon("fxwave"), h("b", { text: `No effects on ${c.name} yet` }),
      h("p", { text: c.kind === "input" ? "The voice assistant listens for 30 seconds and builds a chain for your voice. Or pick effects yourself." : "Add an effect, like an EQ or a limiter." }),
      h("div", { class: "row-flex" }, c.kind === "input" ? button("Voice assistant", () => openVoice(c.id), { appearance: "primary", ic: "wand" }) : null,
        button("Add effect", () => openFxPicker(c, null), { appearance: c.kind === "input" ? "secondary" : "primary", ic: "plus" }))));
  } else out.push(h("div", { class: "tiles" }, ...c.plugins.map((p, i) => fxTile(c, p, i))));
  return h("section", { class: "pmain", "aria-label": `${c.name} effects` }, ...out);
}
// The settings that matter most for each core effect (Simple shows these; Advanced shows the rest).
const FX_MAIN = { "builtin:denoise": ["amount"], "builtin:comp": ["thresh", "ratio"], "builtin:deess": ["thresh"], "builtin:gate": ["thresh"], "builtin:limiter": ["ceiling"], "builtin:eq": [] };
// Effects modelled on analog hardware wear the cream faceplate.
const ANALOG = new Set(["builtin:saturation", "builtin:exciter"]);
const dockMeters = new Map(); // uid -> { kind, el, v }
/** What the effect is doing right now: gain reduction, gate open or shut, the EQ's spectrum, or its output. */
function fxActivity(p) {
  const id = p.pluginId;
  if (id === "builtin:eq") {
    const bars = h("div", { class: "fxspec", "aria-hidden": "true" }, ...Array.from({ length: 24 }, () => h("i")));
    dockMeters.set(p.uid, { kind: "spec", el: bars, v: 0 });
    return bars;
  }
  if (id === "builtin:gate") {
    const el = h("div", { class: "fxgate", title: "Open while you talk, shut in the gaps" }, h("i"), h("span", { text: "Shut" }));
    dockMeters.set(p.uid, { kind: "gate", el, v: 0 });
    return el;
  }
  const spec = builtinSpec(id);
  const gr = ["builtin:comp", "builtin:deess", "builtin:limiter", "builtin:denoise"].includes(id) || !!(spec && spec.reduction);
  const el = h("div", { class: "fxmeter" + (gr ? " gr" : ""), title: gr ? "How much it's turning down right now" : "Output level" },
    h("span", { class: "fxml", text: gr ? "Turning down" : "Level" }), h("div", { class: "fxbar" }, h("i")), h("small", { text: gr ? "0.0 dB" : "" }));
  dockMeters.set(p.uid, { kind: gr ? "gr" : "out", el, v: 0 });
  return el;
}
function dockMeter(uid, m) {
  const d = dockMeters.get(uid);
  if (!d || !d.el.isConnected) return;
  if (d.kind === "gate") {
    const open = !(m.gate <= 0.5);
    d.el.classList.toggle("open", open);
    d.el.lastChild.textContent = open ? "Open" : "Shut";
  } else if (d.kind === "spec" && Array.isArray(m.spec)) {
    const bars = d.el.children, n = bars.length, per = m.spec.length / n;
    for (let i = 0; i < n; i++) { let v = -90; for (let j = Math.floor(i * per); j < Math.floor((i + 1) * per); j++) v = Math.max(v, m.spec[j]); bars[i].style.height = Math.max(4, Math.min(100, (v + 72) / 72 * 100)).toFixed(0) + "%"; }
  } else {
    const v = d.kind === "gr" ? Math.min(24, m.gr || 0) : Math.max(0, Math.min(1, ((m.out > 0 ? 20 * Math.log10(m.out) : -90) + 60) / 60)) * 24;
    d.v = Math.max(v, d.v * 0.8);
    d.el.querySelector(".fxbar i").style.width = (d.v / 24 * 100).toFixed(1) + "%";
    if (d.kind === "gr") d.el.lastChild.textContent = d.v >= 0.1 ? "−" + d.v.toFixed(1) + " dB" : "0.0 dB";
  }
}
/** Drag an effect onto another to put it there (left half: before it, right half: after it). */
function fxDrop(el, c, i) {
  el.addEventListener("dragover", (e) => { if (!e.dataTransfer.types.includes("text/x-jm-fx")) return; e.preventDefault(); const r = el.getBoundingClientRect(); const right = e.clientX > r.left + r.width / 2; el.classList.toggle("dropr", right); el.classList.toggle("dropl", !right); });
  el.addEventListener("dragleave", (e) => { if (!el.contains(e.relatedTarget)) el.classList.remove("dropl", "dropr"); });
  el.addEventListener("drop", (e) => {
    const right = el.classList.contains("dropr");
    el.classList.remove("dropl", "dropr");
    const uid = e.dataTransfer.getData("text/x-jm-fx");
    if (!uid) return;
    e.preventDefault();
    const from = c.plugins.findIndex((x) => x.uid === uid);
    let to = i + (right ? 1 : 0);
    if (from < to) to -= 1;
    if (from !== to && from >= 0) jm("plugin.move", { uid, index: to });
  });
}
const fxDrag = (handle, el, p) => {
  handle.draggable = true;
  handle.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-fx", p.uid); e.dataTransfer.effectAllowed = "move"; el.classList.add("dragging"); });
  handle.addEventListener("dragend", () => el.classList.remove("dragging"));
};
function fxPower(p) {
  return h("button", { type: "button", class: "pwr", "aria-pressed": String(!p.bypass), title: p.bypass ? `${p.name} is off. Click to turn it on.` : `${p.name} is on. Click to turn it off.`,
    "aria-label": `${p.name} on`, onclick: (e) => { e.stopPropagation(); jm("plugin.bypass", { uid: p.uid, bypass: !p.bypass }); } }, icon("power"));
}
/** Simple: one tile per effect with its main settings and what it's doing right now. */
function fxTile(c, p, i) {
  const spec = p.builtin ? builtinSpec(p.pluginId) : null;
  const open = () => { if (p.error) return; if (p.builtin) openFxEditor(c, p.uid); else jm("plugin.editor", { uid: p.uid }); };
  const nameEl = h("button", { type: "button", class: "fxn", text: p.name, title: p.builtin ? `${p.name}: all its settings` : `${p.name}: open the plugin's window`, onclick: open });
  const body = h("div", { class: "fxb" });
  if (p.error) body.append(h("p", { class: "err", text: p.error }));
  else if (spec && p.params) {
    const want = FX_MAIN[p.pluginId];
    const nums = spec.params.filter((q) => !(q.choices && q.choices.length));
    const pick = want ? want.map((id) => nums.find((q) => q.id === id)).filter(Boolean) : nums.slice(0, 1);
    const knobs = h("div", { class: "fxk" + (pick.length > 1 ? " two" : "") });
    for (const x of pick) {
      let last = 0;
      const k = knob({ label: x.name, min: x.min, max: x.max, log: x.log, step: x.step, def: x.def, value: p.params[x.id] ?? x.def, size: pick.length > 1 ? 40 : 52, format: (v) => fmtParam(x, v),
        onChange: (v, final) => {
          const d = dockKnobs.get(p.uid + ":" + x.id);
          const now = performance.now();
          if (d) d.at = now;
          if (final || now - last > 50) { last = now; call({ cmd: "fx.set", uid: p.uid, params: { [x.id]: v } }); }
        } });
      dockKnobs.set(p.uid + ":" + x.id, { k, at: 0 });
      knobs.append(k.el);
    }
    if (pick.length) body.append(knobs);
    body.append(fxActivity(p));
  } else body.append(h("p", { class: "fxvst", text: p.mono ? "VST3 plugin, mono" : "VST3 plugin" }), fxActivity(p));
  const top = h("div", { class: "ft" }, fxPower(p), nameEl, iconButton("dots", `${p.name} options`, (e) => fxMenu(e, c, p, i, nameEl)));
  const tile = h("div", { class: "fxt" + (p.bypass ? " off" : "") + (p.error ? " err" : ""), "data-uid": p.uid },
    top, body, h("button", { type: "button", class: "link", onclick: open, disabled: !!p.error }, p.builtin ? "All settings" : "Open plugin window"));
  fxDrag(top, tile, p);
  fxDrop(tile, c, i);
  return tile;
}
/** Advanced: the chain in order, then one effect with every setting (the RØDECaster's advanced editor). */
function advancedView(c) {
  const p = c.plugins.find((x) => x.uid === advSel) || c.plugins[0];
  const idx = c.plugins.indexOf(p);
  const go = (d) => { advSel = c.plugins[(idx + d + c.plugins.length) % c.plugins.length].uid; drawFxEditor(true); };
  const chain = h("div", { class: "chain", role: "tablist", "aria-label": "Effects, in the order they run" }, ...c.plugins.flatMap((x, i) => {
    const chip = h("button", { type: "button", class: "chn" + (x.bypass ? " off" : "") + (x.error ? " err" : ""), role: "tab", "aria-selected": String(x === p), tabindex: x === p ? "0" : "-1",
      title: x.bypass ? `${x.name} (off)` : x.name, onclick: () => { advSel = x.uid; drawFxEditor(true); } }, h("i", { class: "led" }), h("span", { text: x.name }));
    fxDrag(chip, chip, x);
    fxDrop(chip, c, i);
    return [i ? h("span", { class: "arr", "aria-hidden": "true" }, icon("chevr")) : null, chip];
  }));
  chain.addEventListener("keydown", (e) => { const d = { ArrowRight: 1, ArrowLeft: -1 }[e.key]; if (!d) return; e.preventDefault(); go(d); requestAnimationFrame(() => { const s = $("modal").querySelector('.chn[aria-selected="true"]'); if (s) s.focus(); }); });
  const nameEl = h("b", { class: "edn", text: p.name });
  const top = h("div", { class: "edtop" },
    h("div", { class: "sw2" }, iconButton("chevl", "Previous effect", () => go(-1), { disabled: c.plugins.length < 2 }), nameEl, iconButton("chevr", "Next effect", () => go(1), { disabled: c.plugins.length < 2 })),
    h("span", { class: "dsub", text: [p.latencyMs ? `${p.latencyMs.toFixed(1)} ms` : "", p.mono ? "mono" : "", p.builtin ? "" : (S.plugins.find((x) => x.id === p.pluginId) || {}).vendor || ""].filter(Boolean).join(", ") }),
    h("span", { class: "grow" }),
    h("label", { class: "onoff" }, fswitch(!p.bypass, (onNow) => jm("plugin.bypass", { uid: p.uid, bypass: !onNow }), `${p.name} on`), h("span", { text: p.bypass ? "Off" : "On" })),
    iconButton("dots", `${p.name} options`, (e) => fxMenu(e, c, p, idx, nameEl)));
  let body;
  if (p.error) body = msgBar("error", p.error);
  else if (p.builtin) { const ed = editorFor(p); body = ed ? ed.el : h("p", { class: "dim", text: "Loading..." }); }
  else body = h("div", { class: "vstbox" }, icon("plug"), h("div", {}, h("b", { text: p.name }), h("p", { text: "This plugin has its own window. Its settings open there." })),
    button("Open plugin window", () => jm("plugin.editor", { uid: p.uid }), { appearance: "primary", ic: "open" }));
  return [chain, h("div", { class: "ed" + (p.bypass ? " off" : ""), "data-uid": p.uid }, top, body)];
}
// ---- the full editor: every setting of one effect, with the chain across the top to step through
let fxEd = null, fxEdDrawing = false; // { ch, sig }: the full editor, while it's the dialog showing
function openFxEditor(c, uid) {
  advSel = uid || (c.plugins[0] && c.plugins[0].uid);
  fxEd = { ch: c.id, sig: "" };
  drawFxEditor(true);
}
function drawFxEditor(force) {
  if (!fxEd) return;
  const c = S.model.channels.find((x) => x.id === fxEd.ch);
  if (!c || !c.plugins.length) { fxEd = null; closeModal(); return; }
  if (!c.plugins.some((p) => p.uid === advSel)) advSel = c.plugins[0].uid;
  for (const p of c.plugins) if (p.builtin && editors.has(p.uid)) editors.get(p.uid).update(p);
  const sig = JSON.stringify([c.id, c.name, c.plugins.map((p) => [p.uid, p.name, p.bypass, p.error, p.latencyMs, p.mono]), advSel]);
  if (!force && sig === fxEd.sig) return;
  fxEd.sig = sig;
  const keepFocus = document.activeElement && $("modal").contains(document.activeElement) && document.activeElement.classList.contains("chn");
  fxEdDrawing = true;
  modal(h("h2", { text: `${c.name} effects` }), ...advancedView(c));
  fxEdDrawing = false;
  $("modal").classList.add("fxed-win");
  modalCleanup = () => { fxEd = null; };
  if (keepFocus) { const n = $("modal").querySelector('.chn[aria-selected="true"]'); if (n) n.focus(); }
}
function fxMenu(e, c, p, i, nameEl) {
  menu(e, [
    p.builtin ? ["sliders", "All settings", p.error ? null : () => openFxEditor(c, p.uid)]
      : ["open", "Open plugin window", p.error ? null : () => jm("plugin.editor", { uid: p.uid })],
    ["edit", "Rename", () => inlineRename(nameEl, p.name, (v) => jm("plugin.rename", { uid: p.uid, newName: v }))],
    ["plus", "Add an effect before this one", () => openFxPicker(c, i)],
    null,
    ["chevl", "Move earlier", i > 0 ? () => jm("plugin.move", { uid: p.uid, index: i - 1 }) : null],
    ["chevr", "Move later", i < c.plugins.length - 1 ? () => jm("plugin.move", { uid: p.uid, index: i + 1 }) : null],
    null,
    ["trash", "Remove", () => removeFx(c, p, i), "danger"],
  ]);
}
/** Remove an effect right away; Undo puts the same effect back, with its settings, where it was. */
async function removeFx(c, p, i) {
  const r = await jm("plugin.remove", { uid: p.uid });
  if (!r.ok) return;
  toast(`Removed ${p.name}`, false, { label: "Undo", run: async () => {
    const a = await jm("plugin.add", { channel: c.id, pluginId: p.pluginId, index: i });
    if (!a.ok) return;
    if (p.params && a.uid) jm("fx.set", { uid: a.uid, params: p.params });
    if (p.name && a.uid && p.name !== (S.plugins.find((x) => x.id === p.pluginId) || {}).name) jm("plugin.rename", { uid: a.uid, newName: p.name });
    if (p.bypass && a.uid) jm("plugin.bypass", { uid: a.uid, bypass: true });
  } });
}
function pasteMenu(e, c, from) {
  menu(e, [
    { header: `From ${from.name} (${from.plugins.length})` },
    [null, "Add them after these effects", () => jm("chain.copy", { from: from.id, to: c.id, mode: "append" })],
    [null, "Replace these effects", () => jm("chain.copy", { from: from.id, to: c.id, mode: "replace" })],
  ]);
}
// ---- the effect picker: everything you can add, searchable, grouped by what it does ------------------------
function openFxPicker(c, index) {
  let q = "", cat = "All types";
  const list = h("div", { class: "plist", role: "list" });
  const note = h("span", { class: "dim" });
  const draw = () => {
    const words = q.trim().toLowerCase();
    const match = (p) => { const k = CATS.find(([n]) => n === cat) || CATS[0]; return k[1](p) && (!words || (p.name + " " + p.vendor + " " + p.category + " " + ((builtinSpec(p.id) || {}).blurb || "")).toLowerCase().includes(words)); };
    const items = S.plugins.filter(match);
    const add = async (p) => {
      const args = { channel: c.id, pluginId: p.id };
      if (index !== null && index !== undefined) args.index = index;
      const r = await jm("plugin.add", args);
      if (r.ok) { closeModal(); toast(`Added ${p.name} to ${c.name}`); if (r.uid) advSel = r.uid; dockSig = ""; renderDock(); }
    };
    const row = (p) => h("button", { type: "button", class: "prow", role: "listitem", onclick: () => add(p) },
      h("span", { class: "pic" }, icon(p.builtin ? "fxwave" : "plug")),
      h("span", { class: "pw" }, h("b", { text: p.name }), h("small", { text: p.builtin ? (builtinSpec(p.id) || {}).blurb || pluginType(p) : `${p.vendor || "VST3"}, ${pluginType(p)}` })));
    const built = items.filter((p) => p.builtin), vst = items.filter((p) => !p.builtin);
    list.replaceChildren(
      ...(built.length ? [h("div", { class: "psec", text: `Built in (${built.length})` }), ...built.map(row)] : []),
      ...(vst.length ? [h("div", { class: "psec", text: `VST3 plugins (${vst.length})` }), ...vst.map(row)] : []),
      ...(items.length ? [] : [h("div", { class: "pempty", text: S.plugins.length ? "Nothing matches. Try another word or type." : "No plugins found." })]));
    note.textContent = S.scanning ? `Looking for plugins ${S.scanProgress || ""}` : `${S.plugins.filter((p) => !p.builtin).length} VST3 plugins found`;
  };
  const search = textInput({ placeholder: "Search effects", label: "Search effects", oninput: (v) => { q = v; draw(); } });
  const kind = dropdown(CATS.map(([n]) => ({ value: n, text: n })), cat, (v) => { cat = v; draw(); }, { label: "Type of effect" });
  draw();
  modal(h("h2", { text: index !== null && index !== undefined ? `Add an effect to ${c.name} (before ${c.plugins[index] ? c.plugins[index].name : "the end"})` : `Add an effect to ${c.name}` }),
    h("div", { class: "row-flex pick-tools" }, search, kind), list,
    actions(note, h("span", { class: "grow" }), button("Look for new plugins", () => jm("plugin.scan"), { appearance: "subtle", ic: "refresh", disabled: S.scanning }), button("Close", closeModal)));
  $("modal").classList.add("picker-win");
  setTimeout(() => search.focus(), 30);
}
/** Remove a channel: its levels and effects can't come back, so it asks first. */
function removeChannel(c) {
  confirmBox(`Remove ${c.name}?`, c.kind === "apps" ? "Its apps go back to System. Its effects and levels are removed." : "Its effects and levels are removed.", "Remove", () => jm("channel.remove", { id: c.id }));
}

// ============================================================================ page cards (Studio)
let homeSig = "";
function panelBox(title, ic, opts, ...kids) {
  const { span = 4, extra = null, cls = "" } = opts || {};
  return h("section", { class: "hp " + cls, style: { "--span": String(span) }, "aria-label": title },
    h("div", { class: "hp-h" }, icon(ic), h("b", { text: title }), h("span", { class: "grow" }), extra), h("div", { class: "hp-b" }, ...kids));
}
// ============================================================================ Studio: camera, lights, OBS
function renderStudioPage() {
  const st = studioUi();
  const sig = JSON.stringify(["studio", st.shape()]);
  const pg = $("page");
  if (sig !== homeSig || boardSig !== "studio") {
    boardSig = "studio"; homeSig = sig;
    pg.replaceChildren(h("div", { class: "home studio-pg" },
      panelBox("Camera", "camera", { span: 8, extra: iconButton("gear", "Camera settings", () => openSettings("cams")) }, st.camPanel(true)),
      h("div", { class: "hp-col", style: { "--span": "4" } },
        panelBox("Lights", "bulb", { span: 12, extra: iconButton("gear", "Light settings", () => openSettings("lights")) }, st.lightsPanel()),
        panelBox("OBS", "record", { span: 12, extra: iconButton("gear", "OBS settings", () => openSettings("obs")) }, st.obsPanel(true)))));
  }
  st.updateLights(pg);
  st.updateCams(pg);
}

// ============================================================================ dialogs
function modal(...content) {
  closeMenu(); // a dialog never opens under a menu
  if (!fxEdDrawing) fxEd = null; // another dialog took over from the effect editor
  const items = content.filter(Boolean);
  $("modal").className = "modal";
  // A dialog's title gets a close button beside it, like every Windows dialog.
  if (items[0] && items[0].tagName === "H2") items[0] = h("div", { class: "mtitlebar" }, items[0], iconButton("x", "Close (Esc)", closeModal));
  $("modal").replaceChildren(...items);
  $("modal").setAttribute("aria-label", items[0] && items[0].textContent ? items[0].textContent : "Dialog");
  $("modalBack").classList.remove("hidden");
}
let modalCleanup = null; // set by a dialog that holds something open (the voice assistant's recording)
function closeModal() {
  if (modalCleanup) { const f = modalCleanup; modalCleanup = null; f(); }
  $("modal").className = "modal";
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
const editable = (t) => t && t.closest && t.closest("input, textarea, select, [contenteditable='true'], .midilog, .selectable");
document.addEventListener("keydown", (e) => {
  const k = e.key.toLowerCase();
  // shortcuts
  if (e.ctrlKey && !e.shiftKey && !e.altKey && k === "s") { e.preventDefault(); if (S && S.presetModified) savePreset(); return; }
  if (e.ctrlKey && !e.shiftKey && !e.altKey && k === ",") { e.preventDefault(); if (page !== "settings") openSettings(); return; }
  if (e.ctrlKey && !e.shiftKey && !e.altKey && new RegExp(`^[1-${PAGES.length}]$`).test(e.key) && $("modalBack").classList.contains("hidden")) { e.preventDefault(); go(PAGES[Number(e.key) - 1][0]); return; }
  // browser keys that make no sense here: reload, print, find, zoom, save page, view source, history
  if (e.key === "F5" || e.key === "F7" || e.key === "F12" && !e.ctrlKey ||
      e.ctrlKey && ["r", "p", "f", "g", "u", "h", "j", "=", "+", "-", "0"].includes(k) ||
      e.altKey && (e.key === "ArrowLeft" || e.key === "ArrowRight") && !editable(e.target) ||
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
  if (t.matches(".wiz *, option")) return;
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
  if (!voiceUi) voiceUi = voiceAssistant({ h, button, iconButton, icon, msgBar, call, jm, toast, dropdown, pref, modal, closeModal, actions,
    setModalClass: (c) => $("modal").classList.add(c),
    onModalClose: (fn) => { modalCleanup = fn; },
    channel: (id) => S.model.channels.find((x) => x.id === id),
    openFx: (id) => { const c = S.model.channels.find((x) => x.id === id); if (c) showFx(c); } });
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
    field("Input gain", "Boost or cut the signal before the effects.", h("div", { class: "row-flex" }, trim, trimOut)),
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
// Settings is a page (Wave Link's are): the list of topics on the left, the topic on the right.
function openSettings(tab) {
  if (typeof tab === "string") { settingsTab = tab; pref.set("settingsTab", tab); }
  closeModal();
  if (page !== "settings") go("settings"); else renderSettings();
}
function leaveSettingsPage() {
  settingsOpen = false;
  if (ctl) { ctl = null; call({ cmd: "midi.monitor", on: false }); call({ cmd: "midi.learn", on: false }); }
}
function renderSettings() {
  if (!settingsOpen) return;
  if (!SETTINGS_PAGES.some((p) => p.id === settingsTab)) settingsTab = "devices";
  // Hardware controls listens to your devices only while its page is showing.
  if (settingsTab === "controls" && !ctl) { ctl = { log: [], learn: null, waiting: false, session: null, edit: null, hit: null }; call({ cmd: "midi.monitor", on: true }); }
  if (settingsTab !== "controls" && ctl) { ctl = null; call({ cmd: "midi.monitor", on: false }); call({ cmd: "midi.learn", on: false }); }
  const prev = $("page").querySelector(".spage");
  const scroll = prev && prev.dataset.tab === settingsTab ? prev.scrollTop : 0;
  const page = SETTINGS_PAGES.find((p) => p.id === settingsTab);
  const nav = h("nav", { class: "snav", "aria-label": "Settings topics" },
    ...SETTINGS_PAGES.map((p) => h("button", { class: "stab" + (p.id === settingsTab ? " on" : ""), "aria-current": p.id === settingsTab ? "page" : null,
      onclick: () => { settingsTab = p.id; pref.set("settingsTab", p.id); renderSettings(); } }, icon(p.ic), h("span", { text: p.name }))));
  const body = h("div", { class: "spage", "data-tab": settingsTab },
    h("header", { class: "shead" }, h("h3", { text: page.name }), page.lead ? h("p", { class: "slead", text: page.lead }) : null),
    h("div", { class: "sbody" }, ...settingsPage(settingsTab)));
  $("page").replaceChildren(h("div", { class: "swin" }, nav, body));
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
    const cur = applySignal(pref.get("signal", SIGNALS[0][0]));
    const pick = (hex) => { pref.set("signal", applySignal(hex)); renderSettings(); };
    const low = contrast(cur, PANEL_BG) < 3;
    const custom = h("input", { type: "color", class: "colorin", value: cur, "aria-label": "Pick any color", title: "Pick any color" });
    custom.addEventListener("input", () => applySignal(custom.value));
    custom.addEventListener("change", () => pick(custom.value));
    const swatches = h("div", { class: "swatches", role: "radiogroup", "aria-label": "Accent color" },
      ...SIGNALS.map(([hex, name]) => h("button", { type: "button", class: "swatch", role: "radio", "aria-checked": String(hex === cur), "aria-label": name, title: name, style: { "--sw": hex }, onclick: () => pick(hex) })),
      h("label", { class: "swatch custom" + (SIGNALS.some(([hex]) => hex === cur) ? "" : " on"), title: "Pick any color" }, custom, icon("palette")));
    return [sgroup("Look",
      srow("Accent color", "Slider handles, the page you're on, switches that are on and the main button in each place.", swatches),
      low ? msgBar("warning", "That color is hard to see on the dark panels. A brighter one works better.", button("Use the blue", () => pick(SIGNALS[0][0]))) : null),
      sgroup("Startup",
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
    return [sgroup("VST3 plugins",
      srow(S.scanning ? `Looking for plugins ${S.scanProgress || ""}` : `${S.plugins.filter((x) => !x.builtin).length} found`, "New plugins show up in Add effect after a look.",
        button(S.scanning ? "Looking..." : "Look for new plugins", () => jm("plugin.scan"), { ic: "refresh", disabled: S.scanning }))),
      sgroup("VST3 folders",
      srow("Always scanned", "C:\\Program Files\\Common Files\\VST3. Windows only lets administrators change it.", null),
      ...m.pluginFolders.map((f) => srow(f, "", iconButton("trash", "Remove folder", async () => { await jm("plugin.folders", { folders: m.pluginFolders.filter((x) => x !== f) }); renderSettings(); }))),
      srow("Add a folder", "Only add folders you trust. Each new plugin is checked in a separate process before it's used.", h("div", { class: "row-flex" }, folderIn, button("Add", addFolder, { ic: "plus" })), { wide: true }))];
  }
  // about
  if (!memView || Date.now() - memView.at > 4000) refreshMemory();
  return [sgroup("",
    h("div", { class: "sabout" }, h("div", { class: "logo" }, icon("bars")), h("div", {}, h("div", { class: "sname", text: "Jimmy Mixer" }), h("div", { class: "shint", text: S.version || "" }))),
    srow("Open-source parts", "JUCE, RNNoise, SDL, Tabler Icons, the Archivo typeface and VB-CABLE. Their licences are in THIRD-PARTY-NOTICES.txt in the install folder.", null)),
    memoryGroup()];
}
// ---- memory: what Jimmy Mixer uses, part by part, against its 500 MB budget
let memView = null; // { at, total, budget, parts }
async function refreshMemory() {
  if (memView && memView.loading) return;
  memView = { ...(memView || {}), loading: true, at: Date.now() };
  const r = await call({ cmd: "app.memory" });
  memView = r && r.ok ? { at: Date.now(), total: r.total, budget: r.budget, parts: r.parts || [] } : { at: Date.now(), error: true };
  if (page === "settings" && settingsTab === "about") { settingsSig = ""; renderSettings(); }
}
function memoryGroup() {
  const m = memView;
  if (!m || (m.loading && !m.parts)) return sgroup("Memory", srow("Checking...", "", null));
  if (m.error) return sgroup("Memory", srow("Couldn't read memory use", "", button("Check again", refreshMemory)));
  const over = m.total > m.budget;
  const bar = h("div", { class: "membar" + (over ? " over" : ""), role: "meter", "aria-label": "Memory used", "aria-valuemin": "0", "aria-valuemax": String(m.budget), "aria-valuenow": String(Math.round(m.total)) },
    h("i", { style: { width: Math.min(100, (m.total / m.budget) * 100).toFixed(1) + "%" } }));
  const sorted = [...m.parts].sort((a, b) => b.mb - a.mb);
  return sgroup("Memory",
    srow(`${Math.round(m.total)} MB`, `What Task Manager shows for Jimmy Mixer, every part added up. It aims for about ${m.budget} MB.` + (over ? " Plugins (VST3) use what their makers built them to use." : ""),
      h("div", { class: "row-flex" }, bar, iconButton("refresh", "Check again", refreshMemory))),
    ...sorted.map((p) => srow(p.label, p.detail || "", h("span", { class: "memmb", text: `${p.mb < 10 ? p.mb.toFixed(1) : Math.round(p.mb)} MB` }))));
}
// While About is showing, keep its numbers fresh.
setInterval(() => { if (!document.hidden && S && page === "settings" && settingsTab === "about") refreshMemory(); }, 60e3);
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
function closeControllers() { go("mixer"); }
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
    button("Change", () => wizGo(WIZ_STEPS.findIndex((s) => s.id === step)), { appearance: "subtle" }));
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
  setTimeout(() => t.remove(), act ? 8000 : err ? 6000 : 3000);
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
    elsewhere: [{ pid: 5252, exe: "lis-win64-shipping.exe", name: "Life is Strange", device: ren[0].id, channel: "system", active: true }],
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
    emit("meters", { ch: out, master: model.mixes.map(() => 0.15 + Math.random() * 0.17) });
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
        case "app.memory": return { ok: true, total: 188.4, budget: 500, parts: [
          { kind: "engine", label: "The mixer itself", mb: 41.2 },
          { kind: "window", label: "The window", mb: 118.6, detail: "5 WebView2 processes. Closed to the tray, they shut down after 30 seconds." },
          { kind: "fx", label: "Effects on Mic", mb: 28.6, detail: "6 built-in effects" }] };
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
        case "app.running": return { ok: true, apps: [{ exe: "lis-win64-shipping.exe", name: "Life is Strange", channel: "system" }, { exe: "obs64.exe", name: "OBS 30.2.3 - Profile: Stream", channel: "system" }, { exe: "spotify.exe", name: "Spotify Premium", channel: "music" }, { exe: "code.exe", name: "app.js - jimmy-mixer - Visual Studio Code", channel: "system" }] };
        case "app.browse": return { ok: true };
        case "app.route": { const a = st.elsewhere.find((x) => x.pid === r.pid); if (!a) return { ok: false, error: "That app isn't playing on another device anymore." }; st.elsewhere = st.elsewhere.filter((x) => x !== a); st.apps.push({ exe: a.exe, name: a.name, channel: a.channel, active: true }); emit("state", st); return { ok: true, moved: true }; }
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
  for (const [uid, m] of Object.entries(d.slots)) { const ed = editors.get(uid); if (ed) ed.meters(m); dockMeter(uid, m); }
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
  const chById = new Map(S ? S.model.channels.map((c) => [c.id, c]) : []);
  for (const [id, arr] of Object.entries(m.ch || {})) {
    setMeter(id + ":in", arr[0]);
    const c = chById.get(id);
    ids.forEach((mid, i) => {
      const L = c && lv(c, mid);
      // Muted in this mix: show what it would send (dimmed), so you can still see your mic is live.
      setMeter(id + ":" + mid, L && L.mute ? arr[0] * Math.pow(10, Math.max(-60, L.db) / 20) : arr[i + 1]);
    });
  }
  if (m.master) ids.forEach((mid, i) => setMeter("master:" + mid, m.master[i]));
  wizMeters(m);
});
document.addEventListener("visibilitychange", () => call({ cmd: "meters", on: !document.hidden }));
call({ cmd: "meters", on: !document.hidden });
call({ cmd: "state" }).then((v) => { if (v && v.model) { S = v; render(); studioUi().load(); } });
