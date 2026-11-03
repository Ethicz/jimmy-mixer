// Jimmy Mixer window. Talks to the engine through one native function (jm) and two events (state, meters).
// Rule for this file: text from the engine is only ever set with textContent, never parsed as HTML.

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

// ============================================================================ small helpers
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
const ICONS = {
  mic: [["rect", { x: 9, y: 3, width: 6, height: 11, rx: 3 }], ["path", { d: "M5 11a7 7 0 0 0 14 0M12 18v3" }]],
  headphones: [["path", { d: "M4 15v-3a8 8 0 0 1 16 0v3" }], ["rect", { x: 3, y: 14, width: 4, height: 6, rx: 1.5 }], ["rect", { x: 17, y: 14, width: 4, height: 6, rx: 1.5 }]],
  broadcast: [["circle", { cx: 12, cy: 12, r: 2 }], ["path", { d: "M16.2 7.8a6 6 0 0 1 0 8.4M7.8 16.2a6 6 0 0 1 0-8.4M19 5a10 10 0 0 1 0 14M5 19A10 10 0 0 1 5 5" }]],
  app: [["rect", { x: 3, y: 4, width: 18, height: 15, rx: 2.5 }], ["path", { d: "M3 9h18" }]],
  game: [["rect", { x: 2, y: 6, width: 20, height: 12, rx: 6 }], ["path", { d: "M7 12h4M9 10v4M15 11h.01M18 13h.01" }]],
  music: [["path", { d: "M9 18V5l12-2v13" }], ["circle", { cx: 6, cy: 18, r: 3 }], ["circle", { cx: 18, cy: 16, r: 3 }]],
  chat: [["path", { d: "M21 12a8 8 0 0 1-11.6 7.1L4 20l1-4.5A8 8 0 1 1 21 12z" }]],
  browser: [["circle", { cx: 12, cy: 12, r: 9 }], ["path", { d: "M3 12h18M12 3a14 14 0 0 1 0 18M12 3a14 14 0 0 0 0 18" }]],
  system: [["rect", { x: 3, y: 4, width: 18, height: 12, rx: 2 }], ["path", { d: "M8 20h8M12 16v4" }]],
  video: [["rect", { x: 3, y: 6, width: 13, height: 12, rx: 2 }], ["path", { d: "M16 10l5-3v10l-5-3z" }]],
  speaker: [["path", { d: "M11 5L6 9H3v6h3l5 4zM15.5 8.5a5 5 0 0 1 0 7M18.5 5.5a9 9 0 0 1 0 13" }]],
  muted: [["path", { d: "M11 5L6 9H3v6h3l5 4zM22 9l-6 6M16 9l6 6" }]],
  fx: [["path", { d: "M4 21v-7M4 10V3M12 21v-9M12 8V3M20 21v-5M20 12V3M1 14h6M9 8h6M17 16h6" }]],
  gear: [["circle", { cx: 12, cy: 12, r: 3 }], ["path", { d: "M19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1.1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1.1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9a1.7 1.7 0 0 0 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z" }]],
  plus: [["path", { d: "M12 5v14M5 12h14" }]],
  x: [["path", { d: "M18 6L6 18M6 6l12 12" }]],
  dots: [["circle", { cx: 5, cy: 12, r: 1 }], ["circle", { cx: 12, cy: 12, r: 1 }], ["circle", { cx: 19, cy: 12, r: 1 }]],
  grip: [["circle", { cx: 9, cy: 6, r: 1 }], ["circle", { cx: 15, cy: 6, r: 1 }], ["circle", { cx: 9, cy: 12, r: 1 }], ["circle", { cx: 15, cy: 12, r: 1 }], ["circle", { cx: 9, cy: 18, r: 1 }], ["circle", { cx: 15, cy: 18, r: 1 }]],
  up: [["path", { d: "M18 15l-6-6-6 6" }]],
  down: [["path", { d: "M6 9l6 6 6-6" }]],
  chev: [["path", { d: "M6 9l6 6 6-6" }]],
  open: [["path", { d: "M14 3h7v7M10 14L21 3M21 14v7H3V3h7" }]],
  trash: [["path", { d: "M3 6h18M8 6V4h8v2M6 6l1 15h10l1-15" }]],
  save: [["path", { d: "M5 3h11l5 5v13H5zM8 3v5h8M8 21v-7h8v7" }]],
  refresh: [["path", { d: "M21 12a9 9 0 1 1-3-6.7L21 8M21 3v5h-5" }]],
  edit: [["path", { d: "M12 20h9M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4z" }]],
  alert: [["path", { d: "M12 9v4M12 17h.01M10.3 3.9L1.8 18a2 2 0 0 0 1.7 3h17a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z" }]],
  bars: [["path", { d: "M6 20V10M10 20V4M14 20v-8M18 20V7" }]],
  power: [["path", { d: "M12 3v9M18.4 6.6a9 9 0 1 1-12.8 0" }]],
  link: [["path", { d: "M10 13a5 5 0 0 0 7.5.5l3-3a5 5 0 0 0-7-7l-1.7 1.7M14 11a5 5 0 0 0-7.5-.5l-3 3a5 5 0 0 0 7 7l1.7-1.7" }]],
  copy: [["rect", { x: 9, y: 9, width: 12, height: 12, rx: 2 }], ["path", { d: "M5 15H4a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1h10a1 1 0 0 1 1 1v1" }]],
  paste: [["path", { d: "M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2" }], ["rect", { x: 8, y: 2, width: 8, height: 4, rx: 1 }]],
  rows: [["path", { d: "M4 6h16M4 12h16M4 18h16" }]],
  console: [["path", { d: "M6 4v16M12 4v16M18 4v16" }], ["rect", { x: 4, y: 8, width: 4, height: 3, rx: 1 }], ["rect", { x: 10, y: 13, width: 4, height: 3, rx: 1 }], ["rect", { x: 16, y: 6, width: 4, height: 3, rx: 1 }]],
  library: [["rect", { x: 3, y: 3, width: 7, height: 7, rx: 1.5 }], ["rect", { x: 14, y: 3, width: 7, height: 7, rx: 1.5 }], ["rect", { x: 3, y: 14, width: 7, height: 7, rx: 1.5 }], ["rect", { x: 14, y: 14, width: 7, height: 7, rx: 1.5 }]],
  output: [["path", { d: "M4 12h12M12 6l6 6-6 6M20 4v16" }]],
};
const CH_ICONS = ["mic", "app", "game", "music", "chat", "browser", "system", "video", "speaker", "fx"];
const COLORS = ["#ff6b8a", "#8b7bff", "#2fd3c0", "#ffb547", "#5cc8ff", "#e07bff", "#6ee07a", "#ff8f4d", "#c3c9d8"];
function icon(name) {
  const s = document.createElementNS(SVGNS, "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.setAttribute("class", "i");
  s.setAttribute("aria-hidden", "true");
  for (const [tag, attrs] of ICONS[name] || ICONS.app) {
    const e = document.createElementNS(SVGNS, tag);
    for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
    s.append(e);
  }
  return s;
}
const MIXES = [
  { id: "monitor", name: "Monitor", short: "Mon", icon: "headphones", cls: "mon", blurb: "What you hear" },
  { id: "stream", name: "Stream", short: "Str", icon: "broadcast", cls: "str", blurb: "What others hear" },
];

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
function dbToPos(db) {
  db = Math.min(MAX_DB, Math.max(MIN_DB, db));
  for (let i = 1; i < TAPER.length; i++) {
    const [p0, d0] = TAPER[i - 1], [p1, d1] = TAPER[i];
    if (db <= d1) return p0 + ((db - d0) / (d1 - d0)) * (p1 - p0);
  }
  return 1;
}
const clampDb = (d) => Math.min(MAX_DB, Math.max(MIN_DB, Math.round(d * 2) / 2));
const fmtDb = (db) => (db <= MIN_DB ? "-inf" : (db > 0 ? "+" : "") + db.toFixed(1)) + " dB";
const peakToPos = (pk) => (pk <= 0.000001 ? 0 : Math.min(1, Math.max(0, (20 * Math.log10(pk) + 60) / 60)));

// ============================================================================ state
let S = null;                       // latest view from the engine
let page = "mixer";                 // mixer | effects
let view = pref.get("view", "rows"); // rows | console
let fxChannel = null;               // channel whose effects are open in the inspector
let insertAt = null;                // where the next added effect goes
let pluginFilter = "", pluginCat = "All";
let chainClip = null;               // channel id copied with "Copy chain"
const links = new Set(pref.get("links", []));
let boardSig = "";
let setupShown = false;
const faders = new Map();           // "id:mix" -> controller

// ============================================================================ meters
const meters = new Map(); // key -> Set of { el, horiz, target, shown }
function meterEl(key, horiz, cls = "lvl") {
  const el = h(horiz === "bar" ? "i" : "div", { class: cls });
  const entry = { el, horiz: horiz !== false, target: 0, shown: 0 };
  if (!meters.has(key)) meters.set(key, new Set());
  meters.get(key).add(entry);
  return el;
}
function setMeter(key, peak) {
  const set = meters.get(key);
  if (set) for (const m of set) m.target = Math.max(m.target, peakToPos(peak));
}
let lastFrame = performance.now();
function animate(t) {
  const dt = Math.min(0.1, (t - lastFrame) / 1000);
  lastFrame = t;
  for (const [key, set] of meters) {
    for (const m of set) {
      if (!m.el.isConnected) { set.delete(m); continue; }
      m.shown = m.target > m.shown ? m.target : Math.max(m.target, m.shown - dt * 0.42); // fall ~25 dB/s
      m.target = 0;
      const rest = ((1 - m.shown) * 100).toFixed(1) + "%"; // clip the full-length gradient so colors stay put
      m.el.style.clipPath = m.horiz ? `inset(0 ${rest} 0 0)` : `inset(${rest} 0 0 0)`;
    }
    if (!set.size) meters.delete(key);
  }
  requestAnimationFrame(animate);
}
requestAnimationFrame(animate);

// ============================================================================ faders (horizontal for rows, vertical for console)
function makeFader({ key, label, horizontal, onSet }) {
  const fill = h("div", { class: "fill" });
  const track = h("div", { class: "track" }, fill, meterEl(key, horizontal));
  const unity = h("div", { class: "unity" });
  const knob = h("div", { class: "knob" });
  const el = h("div", { class: horizontal ? "hfader" : "vfader", tabindex: 0, role: "slider", "aria-label": label, "aria-orientation": horizontal ? "horizontal" : "vertical", "aria-valuemin": MIN_DB, "aria-valuemax": MAX_DB }, track, unity, knob);
  if (horizontal) unity.style.left = (dbToPos(0) * 100).toFixed(2) + "%";
  else unity.style.bottom = (dbToPos(0) * 100).toFixed(2) + "%";
  const readout = h("div", { class: "db" });
  let value = 0, dragging = false, lastSent = 0, timer = null;

  function show(db) {
    const p = (dbToPos(db) * 100).toFixed(2) + "%";
    if (horizontal) { fill.style.width = p; knob.style.left = p; } else { fill.style.height = p; knob.style.bottom = p; }
    readout.textContent = fmtDb(db);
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
  function fromEvent(e) {
    const r = track.getBoundingClientRect();
    return posToDb(horizontal ? (e.clientX - r.left) / r.width : 1 - (e.clientY - r.top) / r.height);
  }
  el.addEventListener("pointerdown", (e) => {
    if (e.button !== 0) return;
    el.setPointerCapture(e.pointerId);
    dragging = true;
    el.focus();
    send(fromEvent(e), false);
  });
  el.addEventListener("pointermove", (e) => { if (dragging) send(fromEvent(e), false); });
  el.addEventListener("pointerup", (e) => { if (!dragging) return; dragging = false; send(fromEvent(e), true); });
  el.addEventListener("pointercancel", () => { dragging = false; });
  el.addEventListener("dblclick", () => send(0, true));
  el.addEventListener("wheel", (e) => { e.preventDefault(); const up = (horizontal ? -e.deltaY - e.deltaX : -e.deltaY) > 0; send(clampDb(value + (up ? 0.5 : -0.5)), true); }, { passive: false });
  el.addEventListener("keydown", (e) => {
    const step = { ArrowUp: 0.5, ArrowRight: 0.5, ArrowDown: -0.5, ArrowLeft: -0.5, PageUp: 3, PageDown: -3 }[e.key];
    if (step) { e.preventDefault(); send(clampDb(value + step), true); }
    else if (e.key === "Home") send(MIN_DB, true);
    else if (e.key === "End") send(MAX_DB, true);
    else if (e.key === "0") send(0, true);
  });
  const ctl = { el, readout, get value() { return value; }, get dragging() { return dragging; }, set(db) { if (!dragging) { value = db; show(db); } } };
  faders.set(key, ctl);
  return ctl;
}

/** A channel's level changed in one mix; if its mixes are linked, move the other by the same amount. */
function channelLevel(c, mix, db, prev) {
  call({ cmd: "channel.level", id: c.id, mix, db });
  if (!links.has(c.id)) return;
  const other = mix === "monitor" ? "stream" : "monitor";
  const f = faders.get(c.id + ":" + other);
  const next = clampDb((f ? f.value : c[other].db) + (db - prev));
  if (f) f.set(next);
  call({ cmd: "channel.level", id: c.id, mix: other, db: next });
}
function toggleLink(id) {
  if (links.has(id)) links.delete(id); else links.add(id);
  pref.set("links", [...links]);
  boardSig = "";
  render();
}

// ============================================================================ render
function render() {
  if (!S || !S.model) return;
  if (fxChannel && !S.model.channels.some((c) => c.id === fxChannel)) fxChannel = null;
  renderRail();
  renderTop();
  renderBanner();
  if (page === "mixer") renderMixer(); else renderEffectsPage();
  renderInspector();
  if (!S.model.setupDone && !setupShown) { setupShown = true; openSetup(0); }
}

function renderRail() {
  if (!$("mark").firstChild) {
    $("mark").append(icon("bars"));
    $("navMixer").append(icon("rows"));
    $("navEffects").append(icon("fx"));
    $("navSettings").append(icon("gear"));
    $("navMixer").onclick = () => go("mixer");
    $("navEffects").onclick = () => go("effects");
    $("navSettings").onclick = openSettings;
  }
  $("navMixer").classList.toggle("on", page === "mixer");
  $("navEffects").classList.toggle("on", page === "effects");
}
function go(p) { page = p; boardSig = ""; render(); }

function deviceName(list, id) {
  const d = (S.devices[list] || []).find((x) => x.id === id);
  return d ? d.name : "";
}

function renderTop() {
  const box = $("presets");
  box.replaceChildren();
  const sel = h("select", { "aria-label": "Preset", onchange: (e) => { if (e.target.value) jm("preset.apply", { id: e.target.value }); } });
  sel.append(h("option", { value: "", text: S.presets.length ? "No preset" : "No presets yet" }));
  for (const p of S.presets) sel.append(h("option", { value: p.id, text: p.name, selected: p.id === S.model.activePreset }));
  box.append(h("div", { class: "preset-select", title: "Presets save levels, mutes, effects and their settings, and which apps go where" }, icon("save"), sel));
  if (S.presetModified) box.append(h("span", { class: "edited", title: "Changed since you saved it", text: "Edited" }));
  const active = S.presets.find((p) => p.id === S.model.activePreset);
  box.append(...[
    active ? h("button", { class: "btn", title: `Save the current mix into "${active.name}"`, disabled: !S.presetModified, onclick: () => jm("preset.save", { id: active.id }).then((r) => r.ok && toast(`Saved "${active.name}"`)) }, "Save") : null,
    h("button", { class: "btn ghost", onclick: () => askName("New preset", "Saves everything: levels, mutes, effects and their settings, and which apps go where. A preset never changes your mic mute.", "", (name) => jm("preset.save", { name }).then((r) => r.ok && toast(`Created "${name}"`))) }, icon("plus"), "New preset"),
    active ? h("button", { class: "icon-btn", title: "Rename or delete this preset", "aria-label": "Preset options", onclick: (e) => presetMenu(e, active) }, icon("dots")) : null,
  ].filter(Boolean));

  const right = $("topRight");
  right.replaceChildren();
  if (page === "mixer") {
    right.append(h("div", { class: "seg", role: "group", "aria-label": "Layout" },
      h("button", { class: view === "rows" ? "on" : "", "aria-pressed": view === "rows", title: "Inputs as rows, mixes as columns", onclick: () => setView("rows") }, icon("rows"), "Rows"),
      h("button", { class: view === "console" ? "on" : "", "aria-pressed": view === "console", title: "Vertical channel strips", onclick: () => setView("console") }, icon("console"), "Console")));
  }
}
function setView(v) { view = v; pref.set("view", v); boardSig = ""; render(); }

function presetMenu(e, p) {
  menu(e, [
    ["edit", "Rename", () => askName("Rename preset", "", p.name, (name) => jm("preset.rename", { id: p.id, name }))],
    null,
    ["trash", "Delete", () => confirmBox(`Delete "${p.name}"?`, "This can't be undone.", "Delete", () => jm("preset.delete", { id: p.id })), "danger"],
  ]);
}

function renderBanner() {
  const b = $("banner");
  const st = S.status;
  let msg = null, action = null;
  if (!S.model.sink) msg = "Pick the device apps play into, so the mixer can pick each app up.", action = ["Set up", () => openSetup(0)];
  else if (st.sink === "notDefault") msg = "Windows isn't sending sound to the mixer by default, so new apps will skip it.", action = ["Fix it", () => jm("sink.makeDefault").then((r) => r.ok && toast("Apps now play through Jimmy Mixer."))];
  else if (!st.perApp) msg = "This version of Windows can't capture apps one by one. It needs Windows 11, or Windows 10 build 20348 or newer.";
  else if (st.monitor !== "ok") msg = st.monitor, action = ["Settings", openSettings];
  if (!msg) { b.classList.add("hidden"); return; }
  b.replaceChildren(...[icon("alert"), h("span", { text: msg }), action ? h("button", { class: "btn primary small", onclick: action[1] }, action[0]) : null].filter(Boolean));
  b.classList.remove("hidden");
}

// ---------------------------------------------------------------------------- mixer
function mixerSignature() {
  const m = S.model;
  return JSON.stringify([page, view, fxChannel, [...links], m.monitorDevice, m.streamDevice, S.status.monitorDevice, S.status.stream,
    m.channels.map((c) => [c.id, c.name, c.kind, c.color, c.icon, c.device, c.status, c.apps, c.plugins.map((p) => [p.uid, p.bypass, !!p.error])]),
    S.apps.map((a) => [a.exe, a.channel, a.active, a.name]), S.devices.capture.map((d) => d.id + d.name), S.devices.render.map((d) => d.id + d.name)]);
}

function renderMixer() {
  const sig = mixerSignature();
  if (sig !== boardSig) {
    boardSig = sig;
    faders.clear();
    $("page").replaceChildren(view === "rows" ? rowsView() : consoleView());
  }
  // live values only (cheap): faders, mutes
  for (const c of S.model.channels)
    for (const mx of MIXES) {
      const f = faders.get(c.id + ":" + mx.id);
      if (f) f.set(c[mx.id].db);
      for (const cell of document.querySelectorAll(`[data-cell="${CSS.escape(c.id + ":" + mx.id)}"]`)) cell.classList.toggle("off", c[mx.id].mute);
      for (const b of document.querySelectorAll(`[data-mute="${CSS.escape(c.id + ":" + mx.id)}"]`)) setMuteBtn(b, c[mx.id].mute);
    }
  for (const mx of MIXES) {
    const L = S.model[mx.id];
    const f = faders.get("master:" + mx.id);
    if (f) f.set(L.db);
    for (const b of document.querySelectorAll(`[data-mute="master:${mx.id}"]`)) setMuteBtn(b, L.mute);
    for (const card of document.querySelectorAll(`[data-mix="${mx.id}"]`)) card.classList.toggle("muted", L.mute);
  }
}
function setMuteBtn(b, muted) {
  if (b.classList.contains("on") === muted && b.firstChild) return;
  b.classList.toggle("on", muted);
  b.setAttribute("aria-pressed", muted);
  b.replaceChildren(icon(muted ? "muted" : "speaker"));
}

function outputLabel(mx) {
  if (mx.id === "monitor") return { text: deviceName("render", S.status.monitorDevice) || "No output", bad: S.status.monitor !== "ok" };
  if (!S.model.streamDevice) return { text: "Not sent anywhere", bad: false };
  return { text: deviceName("render", S.model.streamDevice) || "Disconnected", bad: S.status.stream !== "ok" };
}
function outputMenu(e, mx) {
  const role = mx.id;
  const cur = role === "monitor" ? S.model.monitorDevice : S.model.streamDevice;
  const items = [[null, mx.id === "monitor" ? "Windows default output" : "Off", () => jm("device.set", { role, id: "" }), cur === "" ? "cur" : ""]];
  for (const d of S.devices.render) {
    if (d.id === S.model.sink) continue; // that one is where apps play into
    items.push([null, d.name, () => jm("device.set", { role, id: d.id }), d.id === cur ? "cur" : ""]);
  }
  menu(e, [{ header: `Send the ${mx.name} mix to` }, ...items]);
}
function mixCard(mx, inConsole) {
  const L = S.model[mx.id];
  const out = outputLabel(mx);
  const f = makeFader({ key: "master:" + mx.id, label: `${mx.name} mix level`, horizontal: !inConsole, onSet: (db) => call({ cmd: "master.level", mix: mx.id, db }) });
  const mute = h("button", { class: "mute", "data-mute": "master:" + mx.id, "aria-label": `Mute the ${mx.name} mix`, onclick: () => jm("master.mute", { mix: mx.id }) });
  setMuteBtn(mute, L.mute);
  const outBtn = h("button", { class: "outbtn" + (out.bad ? " bad" : ""), title: `${mx.name} mix plays on: ${out.text}`, onclick: (e) => outputMenu(e, mx) }, icon("output"), h("span", { text: out.text }), icon("chev"));
  if (inConsole) {
    return h("div", { class: `strip master ${mx.cls}` + (L.mute ? " muted" : ""), "data-mix": mx.id },
      h("div", { class: "strip-head" }, h("div", { class: "tile", style: { color: `var(--${mx.cls})` } }, icon(mx.icon)), h("b", { text: mx.name })),
      outBtn,
      h("div", { class: "vpair one" }, h("div", { class: "vcol " + mx.cls }, f.el, f.readout, mute)));
  }
  return h("div", { class: `mixcard ${mx.cls}` + (L.mute ? " muted" : ""), "data-mix": mx.id },
    h("div", { class: "mix-title" }, h("div", { class: "badge" }, icon(mx.icon)), h("div", { class: "nm" }, h("b", { text: mx.name }), h("small", { text: mx.blurb })), outBtn),
    h("div", { class: "ctl" }, mute, f.el, f.readout));
}

function channelSub(c) {
  if (c.kind === "input" || c.kind === "loopback") {
    const dn = deviceName(c.kind === "input" ? "capture" : "render", c.device);
    if (c.status !== "ok") return { text: c.status, bad: true };
    return { text: (c.kind === "loopback" ? "Everything on " : "") + dn, bad: false };
  }
  const n = S.apps.filter((a) => a.channel === c.id).length;
  return { text: c.kind === "system" ? "Every other app" : n ? `${n} app${n > 1 ? "s" : ""}` : "Drag apps here", bad: false };
}
function chipsFor(c) {
  const chips = h("div", { class: "chips" });
  if (c.kind === "input" || c.kind === "loopback") return null;
  const mine = S.apps.filter((a) => a.channel === c.id);
  for (const a of mine) chips.append(appChip(a.exe, a.name, a.active ? "active" : ""));
  for (const exe of c.apps.filter((e) => !mine.some((a) => a.exe === e))) chips.append(appChip(exe, exe.replace(/\.exe$/, ""), "idle"));
  if (!chips.childNodes.length) chips.append(h("span", { class: "hint", text: c.kind === "system" ? "No other apps playing" : "Drop an app here" }));
  return chips;
}
function appChip(exe, name, state) {
  return h("button", { class: "chip " + state, title: `${name} (${exe})${state === "idle" ? ", not playing" : ""}. Drag to another channel, or click to move.`, draggable: "true",
    ondragstart: (e) => { e.dataTransfer.setData("text/x-jm-app", exe); e.dataTransfer.effectAllowed = "move"; e.currentTarget.classList.add("dragging"); },
    ondragend: (e) => e.currentTarget.classList.remove("dragging"),
    onclick: (e) => appMenu(e, exe) }, h("span", { class: "av", text: name.slice(0, 1).toUpperCase() }), name);
}
function appMenu(e, exe) {
  const current = S.model.channels.find((c) => c.apps.includes(exe)) || S.model.channels.find((c) => c.kind === "system");
  const targets = S.model.channels.filter((c) => c.kind === "apps" || c.kind === "system");
  menu(e, [{ header: "Move " + exe.replace(/\.exe$/, "") + " to" }, ...targets.map((c) => [c.icon, c.name, () => jm("app.assign", { exe, channel: c.id }), current && current.id === c.id ? "cur" : ""])]);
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
function fxPill(c) {
  const n = c.plugins.length, on = c.plugins.filter((p) => !p.bypass).length, err = c.plugins.some((p) => p.error);
  return h("button", { class: "fxpill" + (on ? " live" : "") + (err ? " err" : ""), title: n ? `${on} of ${n} effects on. Click to edit.` : "Add effects", "aria-label": `Effects for ${c.name}`, onclick: () => openInspector(c.id) },
    h("i", { class: "led" }), n ? `FX ${on}/${n}` : "FX");
}

function rowsView() {
  const grid = h("div", { class: "matrix" });
  grid.append(h("div", { class: "inputs-head" }, h("h2", { text: "Inputs" }),
    h("div", { class: "row-flex" }, h("button", { class: "btn small", onclick: openAddChannel }, icon("plus"), "Add channel"))));
  for (const mx of MIXES) grid.append(mixCard(mx, false));

  S.model.channels.forEach((c, index) => {
    const sub = channelSub(c);
    const name = h("b", { text: c.name, title: "Double-click to rename" });
    name.addEventListener("dblclick", () => inlineRename(name, c.name, (v) => jm("channel.update", { id: c.id, name: v })));
    const grip = h("button", { class: "grip", draggable: "true", title: "Drag to reorder", "aria-label": `Reorder ${c.name}` }, icon("grip"));
    const ident = h("div", { class: "ident", style: { "--ch": c.color } },
      grip,
      h("div", { class: "tile" }, icon(c.icon)),
      h("div", { class: "who" }, h("div", { class: "who-name" }, name, h("small", { class: sub.bad ? "bad" : "", text: sub.text, title: sub.text })), chipsFor(c)),
      h("div", { class: "ident-tools" },
        fxPill(c),
        h("button", { class: "tool" + (links.has(c.id) ? " on" : ""), title: links.has(c.id) ? "Mixes linked: moving one moves both" : "Link Monitor and Stream levels", "aria-pressed": links.has(c.id), onclick: () => toggleLink(c.id) }, icon("link")),
        h("button", { class: "tool", "aria-label": `${c.name} options`, onclick: (e) => channelMenu(e, c) }, icon("dots"))));
    ident.style.setProperty("--ch", c.color);
    acceptApps(ident, c);
    // reorder channels by dragging the grip
    grip.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-ch", c.id); e.dataTransfer.effectAllowed = "move"; });
    ident.addEventListener("dragover", (e) => { if (e.dataTransfer.types.includes("text/x-jm-ch")) { e.preventDefault(); ident.classList.add("rowdrop"); } });
    ident.addEventListener("dragleave", () => ident.classList.remove("rowdrop"));
    ident.addEventListener("drop", (e) => {
      ident.classList.remove("rowdrop");
      const id = e.dataTransfer.getData("text/x-jm-ch");
      if (!id || id === c.id) return;
      e.preventDefault();
      const from = S.model.channels.findIndex((x) => x.id === id);
      jm("channel.move", { id, index: from < index ? index - 1 : index });
    });

    const row = h("div", { class: "row" + (fxChannel === c.id ? " sel" : "") }, ident);
    for (const mx of MIXES) {
      const f = makeFader({ key: c.id + ":" + mx.id, label: `${c.name} level in the ${mx.name} mix`, horizontal: true, onSet: (db, prev) => channelLevel(c, mx.id, db, prev) });
      const mute = h("button", { class: "mute", "data-mute": c.id + ":" + mx.id, title: `Mute ${c.name} in the ${mx.name} mix`, "aria-label": `Mute ${c.name} in the ${mx.name} mix`, onclick: () => jm("channel.mute", { id: c.id, mix: mx.id }) });
      setMuteBtn(mute, c[mx.id].mute);
      row.append(h("div", { class: `cell ${mx.cls}` + (c[mx.id].mute ? " off" : ""), "data-cell": c.id + ":" + mx.id }, mute, f.el, f.readout));
    }
    grid.append(row);
  });
  grid.append(h("button", { class: "add-row", onclick: openAddChannel }, icon("plus"), "Add channel"));
  return grid;
}

function consoleView() {
  const box = h("div", { class: "console" });
  for (const c of S.model.channels) {
    const sub = channelSub(c);
    const strip = h("div", { class: "strip" + (fxChannel === c.id ? " sel" : ""), style: { "--ch": c.color } },
      h("div", { class: "strip-head" }, h("div", { class: "tile" }, icon(c.icon)), h("b", { text: c.name, title: c.name }), h("button", { class: "tool", "aria-label": `${c.name} options`, onclick: (e) => channelMenu(e, c) }, icon("dots"))),
      h("div", { class: "sub", text: sub.text, title: sub.text }),
      chipsFor(c) || h("div", { class: "nochips" }),
      fxPill(c));
    strip.style.setProperty("--ch", c.color);
    acceptApps(strip, c);
    const pair = h("div", { class: "vpair" });
    for (const mx of MIXES) {
      const f = makeFader({ key: c.id + ":" + mx.id, label: `${c.name} level in the ${mx.name} mix`, horizontal: false, onSet: (db, prev) => channelLevel(c, mx.id, db, prev) });
      const mute = h("button", { class: "mute", "data-mute": c.id + ":" + mx.id, "aria-label": `Mute ${c.name} in the ${mx.name} mix`, onclick: () => jm("channel.mute", { id: c.id, mix: mx.id }) });
      setMuteBtn(mute, c[mx.id].mute);
      pair.append(h("div", { class: "vcol " + mx.cls, "data-cell": c.id + ":" + mx.id }, h("div", { class: "tag", title: mx.name }, icon(mx.icon)), f.el, f.readout, mute));
    }
    strip.append(pair);
    box.append(strip);
  }
  box.append(h("button", { class: "add-row", style: { width: "120px", height: "auto", flex: "none", flexDirection: "column" }, onclick: openAddChannel }, icon("plus"), "Add channel"), h("div", { class: "gap" }));
  for (const mx of MIXES) box.append(mixCard(mx, true));
  return box;
}

function inlineRename(el, current, save) {
  el.contentEditable = "true";
  el.focus();
  document.getSelection().selectAllChildren(el);
  const finish = (keep) => {
    if (el.contentEditable !== "true") return;
    el.contentEditable = "false";
    const v = el.textContent.trim();
    if (keep && v && v !== current) save(v);
    else el.textContent = current;
  };
  el.onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); finish(true); } if (e.key === "Escape") { e.stopPropagation(); finish(false); } };
  el.onblur = () => finish(true);
}

function channelMenu(e, c) {
  const i = S.model.channels.findIndex((x) => x.id === c.id);
  menu(e, [
    ["edit", "Edit channel", () => openEditChannel(c)],
    ["fx", "Effects", () => openInspector(c.id)],
    null,
    ["up", "Move up", i > 0 ? () => jm("channel.move", { id: c.id, index: i - 1 }) : null],
    ["down", "Move down", i < S.model.channels.length - 1 ? () => jm("channel.move", { id: c.id, index: i + 1 }) : null],
    null,
    c.kind === "system" ? null : ["trash", "Remove channel", () => confirmBox(`Remove ${c.name}?`, c.kind === "apps" ? "Its apps go back to System." : "", "Remove", () => jm("channel.remove", { id: c.id })), "danger"],
  ]);
}

// ============================================================================ effects inspector
function openInspector(id) {
  fxChannel = fxChannel === id ? null : id;
  insertAt = null;
  boardSig = "";
  render();
}
function closeInspector() { fxChannel = null; insertAt = null; boardSig = ""; render(); }

const CATS = [
  ["All", () => true],
  ["Clean-up", (p) => /restor|noise|denois|rnnoise|gate|de-?ess|voice/i.test(p.category + " " + p.name)],
  ["EQ", (p) => /eq|filter/i.test(p.category + " " + p.name)],
  ["Dynamics", (p) => /dynamic|compress|limit|expand|clip/i.test(p.category + " " + p.name)],
  ["Space", (p) => /reverb|delay|echo|spatial|room/i.test(p.category + " " + p.name)],
  ["Character", (p) => /distort|saturat|pitch|modulat|chorus|vocod|tube|tape/i.test(p.category + " " + p.name)],
];
const pluginMatches = (p) => {
  const q = pluginFilter.trim().toLowerCase();
  const cat = CATS.find(([n]) => n === pluginCat) || CATS[0];
  return cat[1](p) && (!q || (p.name + " " + p.vendor + " " + p.category).toLowerCase().includes(q));
};

let inspSig = "";
function renderInspector() {
  const box = $("inspector");
  const c = fxChannel && S.model.channels.find((x) => x.id === fxChannel);
  if (!c || page !== "mixer") { box.classList.add("hidden"); inspSig = ""; return; }
  box.classList.remove("hidden");
  const sig = JSON.stringify([c, insertAt, pluginFilter, pluginCat, chainClip, S.plugins.length, S.scanning, S.scanProgress]);
  if (sig === inspSig) return;
  inspSig = sig;
  const keepSearch = document.activeElement && document.activeElement.classList.contains("search") && box.contains(document.activeElement);

  const total = c.plugins.reduce((t, p) => t + (p.bypass ? 0 : p.latencyMs || 0), 0);
  const allOff = c.plugins.length && c.plugins.every((p) => p.bypass);
  const head = h("div", { class: "insp-head" },
    h("div", { class: "tile", style: { "--ch": c.color } }, icon(c.icon)),
    h("div", { class: "grow" }, h("h2", { text: c.name }), h("small", { text: "Effects run top to bottom, then split into both mixes" })),
    h("button", { class: "icon-btn", "aria-label": "Close effects", onclick: closeInspector }, icon("x")));
  head.querySelector(".tile").style.setProperty("--ch", c.color);
  const pasteFrom = chainClip && chainClip !== c.id && S.model.channels.find((x) => x.id === chainClip);
  const tools = h("div", { class: "insp-tools" },
    h("button", { class: "btn small", disabled: !c.plugins.length, title: allOff ? "Turn every effect on" : "Turn every effect off", onclick: () => jm("chain.bypass", { channel: c.id }) }, icon("power"), allOff ? "All on" : "All off"),
    h("button", { class: "btn small", disabled: !c.plugins.length, title: "Copy these effects and their settings", onclick: () => { chainClip = c.id; toast(`Copied ${c.name}'s effects`); inspSig = ""; renderInspector(); } }, icon("copy"), "Copy"),
    h("button", { class: "btn small", disabled: !pasteFrom, title: pasteFrom ? `Paste ${pasteFrom.name}'s effects here` : "Copy another channel's effects first", onclick: (e) => pasteMenu(e, c, pasteFrom) }, icon("paste"), "Paste"),
    h("span", { class: "grow" }),
    h("span", { class: "lat", text: total ? `${total.toFixed(1)} ms added` : "No added delay" }));

  const body = h("div", { class: "insp-body" });
  const path = h("div", { class: "path" });
  path.style.setProperty("--ch", c.color);
  const inName = c.kind === "input" || c.kind === "loopback" ? deviceName(c.kind === "input" ? "capture" : "render", c.device) || "No device" : c.kind === "system" ? "Every other app" : `${S.apps.filter((a) => a.channel === c.id).length} app(s)`;
  path.append(h("div", { class: "node" }, h("div", { class: "dot" }, h("i")),
    h("div", { class: "node-body" }, h("b", { text: "Input" }), h("small", { text: inName }), h("div", { class: "inmeter" }, meterEl(c.id + ":in", "bar")))));

  const slot = (i) => {
    const s = h("div", { class: "slot" + (insertAt === i ? " target" : "") },
      h("button", { class: "ins", title: "Add an effect here", "aria-label": `Add an effect at position ${i + 1}`, onclick: () => { insertAt = insertAt === i ? null : i; inspSig = ""; renderInspector(); } }, icon("plus")));
    s.addEventListener("dragover", (e) => { if (e.dataTransfer.types.includes("text/x-jm-fx")) { e.preventDefault(); s.classList.add("dropline"); } });
    s.addEventListener("dragleave", () => s.classList.remove("dropline"));
    s.addEventListener("drop", (e) => {
      s.classList.remove("dropline");
      const uid = e.dataTransfer.getData("text/x-jm-fx");
      if (!uid) return;
      e.preventDefault();
      const from = c.plugins.findIndex((p) => p.uid === uid);
      const to = from < i ? i - 1 : i;
      if (from !== to) jm("plugin.move", { uid, index: to });
    });
    return s;
  };

  path.append(slot(0));
  if (!c.plugins.length) {
    path.append(h("div", { class: "empty-chain" }, h("b", { text: "No effects yet" }), "Pick one from the list below, like noise removal, an EQ or a compressor."));
    path.append(h("div", { class: "slot" }));
  }
  c.plugins.forEach((p, i) => {
    path.append(moduleEl(c, p, i));
    path.append(slot(i + 1));
  });
  path.append(h("div", { class: "split" }, ...MIXES.map((mx) => h("div", { class: `outnode ${mx.cls}` + (c[mx.id].mute ? " off" : "") },
    h("b", {}, icon(mx.icon), mx.name), h("span", { text: c[mx.id].mute ? "Muted" : fmtDb(c[mx.id].db) })))));
  body.append(path);

  // library
  const lib = h("div", { class: "lib" });
  const where = insertAt === null ? "at the end" : `at position ${insertAt + 1}`;
  lib.append(h("h3", {}, "Add an effect", h("span", { class: "grow" }), h("small", { text: insertAt === null ? "" : `Goes in ${where}` })));
  const search = h("input", { class: "search", type: "text", placeholder: "Search your VST3 plugins", value: pluginFilter, "aria-label": "Search plugins", oninput: (e) => { pluginFilter = e.target.value; inspSig = ""; renderInspector(); } });
  lib.append(search, h("div", { class: "cats", role: "group", "aria-label": "Plugin type" }, ...CATS.map(([n]) => h("button", { class: n === pluginCat ? "on" : "", "aria-pressed": n === pluginCat, onclick: () => { pluginCat = n; inspSig = ""; renderInspector(); } }, n))));
  const list = h("div", { class: "plist" });
  const items = S.plugins.filter(pluginMatches).slice(0, 60);
  for (const p of items) {
    list.append(h("button", { class: "prow", onclick: async () => {
      const args = { channel: c.id, pluginId: p.id };
      if (insertAt !== null) args.index = insertAt;
      const r = await jm("plugin.add", args);
      if (r.ok) { insertAt = null; toast(`Added ${p.name} to ${c.name}`); }
    } }, h("span", { class: "ph" }, icon("fx")), h("div", {}, h("b", { text: p.name }), h("small", { text: [p.vendor, (p.category || "").replace(/^Fx\|?/, "")].filter(Boolean).join(", ") })), h("span", { class: "add" }, icon("plus"))));
  }
  if (!items.length) list.append(h("p", { class: "note", text: S.plugins.length ? "Nothing matches." : "No plugins found yet. Install VST3 effects (RNNoise and TDR Nova are free), then scan." }));
  lib.append(list);
  lib.append(h("div", { class: "row-flex spread", style: { marginTop: "12px" } },
    h("span", { class: "note", text: S.scanning ? "Scanning " + (S.scanProgress || "...") : `${S.plugins.length} plugin${S.plugins.length === 1 ? "" : "s"} installed` }),
    h("button", { class: "btn small", disabled: S.scanning, onclick: () => jm("plugin.scan") }, icon("refresh"), "Scan again")));
  body.append(lib);

  box.replaceChildren(head, tools, body);
  if (keepSearch) { search.focus(); search.setSelectionRange(search.value.length, search.value.length); }
}

function moduleEl(c, p, i) {
  const name = h("b", { text: p.name, title: "Double-click to rename. Stream Deck keys use this name." });
  name.addEventListener("dblclick", (e) => { e.stopPropagation(); inlineRename(name, p.name, (v) => jm("plugin.rename", { uid: p.uid, newName: v })); });
  const meta = p.error ? h("small", { class: "err", text: p.error }) : h("small", { text: S.plugins.find((x) => x.id === p.pluginId)?.vendor || "VST3 effect" });
  const nameBox = h("div", { class: "m-name", draggable: "true", title: "Drag to reorder" }, name, meta);
  const mod = h("div", { class: "module" + (p.bypass ? " off" : "") + (p.error ? " err" : "") },
    h("div", { class: "m-main" },
      h("button", { class: "power", role: "switch", "aria-checked": !p.bypass, title: p.bypass ? "Off. Click to turn on." : "On. Click to turn off.", "aria-label": `${p.name} on or off`, onclick: () => jm("plugin.bypass", { uid: p.uid }) }, icon("power")),
      nameBox,
      h("button", { class: "mbtn open", disabled: !!p.error, title: "Show the plugin's own window", onclick: () => jm("plugin.editor", { uid: p.uid }) }, icon("open"), "Open"),
      h("button", { class: "mbtn", "aria-label": `${p.name} options`, onclick: (e) => fxMenu(e, c, p, i, name) }, icon("dots"))),
    p.error ? null : h("div", { class: "tags" }, ...[p.mono ? "Mono" : "Stereo", p.latencyMs ? `${p.latencyMs.toFixed(1)} ms` : null, p.bypass ? "Bypassed" : null].filter(Boolean).map((t) => h("span", { text: t }))));
  nameBox.addEventListener("dragstart", (e) => { e.dataTransfer.setData("text/x-jm-fx", p.uid); e.dataTransfer.effectAllowed = "move"; mod.classList.add("dragging"); });
  nameBox.addEventListener("dragend", () => mod.classList.remove("dragging"));
  return mod;
}
function fxMenu(e, c, p, i, nameEl) {
  menu(e, [
    ["edit", "Rename", () => inlineRename(nameEl, p.name, (v) => jm("plugin.rename", { uid: p.uid, newName: v }))],
    ["open", "Open window", p.error ? null : () => jm("plugin.editor", { uid: p.uid })],
    null,
    ["up", "Move up", i > 0 ? () => jm("plugin.move", { uid: p.uid, index: i - 1 }) : null],
    ["down", "Move down", i < c.plugins.length - 1 ? () => jm("plugin.move", { uid: p.uid, index: i + 1 }) : null],
    null,
    ["trash", "Remove", () => jm("plugin.remove", { uid: p.uid }), "danger"],
  ]);
}
function pasteMenu(e, c, from) {
  menu(e, [
    { header: `Paste ${from.name}'s ${from.plugins.length} effect${from.plugins.length === 1 ? "" : "s"}` },
    ["plus", "Add after this channel's effects", () => jm("chain.copy", { from: from.id, to: c.id, mode: "append" }).then((r) => r.ok && toast("Pasted"))],
    ["refresh", "Replace this channel's effects", () => jm("chain.copy", { from: from.id, to: c.id, mode: "replace" }).then((r) => r.ok && toast("Replaced"))],
  ]);
}

// ============================================================================ effects library page
function renderEffectsPage() {
  const sig = JSON.stringify(["fx", S.plugins, S.scanning, S.scanProgress, pluginFilter, pluginCat, S.model.channels.map((c) => [c.id, c.name, c.color, c.plugins.map((p) => p.pluginId)]), S.model.pluginFolders]);
  if (sig === boardSig) return;
  boardSig = sig;
  const keepSearch = document.activeElement && document.activeElement.classList.contains("search") && $("page").contains(document.activeElement);
  const search = h("input", { class: "search", type: "text", placeholder: "Search", value: pluginFilter, "aria-label": "Search plugins", style: { maxWidth: "320px" }, oninput: (e) => { pluginFilter = e.target.value; boardSig = ""; render(); } });
  const grid = h("div", { class: "fxgrid" });
  for (const p of S.plugins.filter(pluginMatches)) {
    const users = S.model.channels.filter((c) => c.plugins.some((x) => x.pluginId === p.id));
    grid.append(h("div", { class: "fxcard" },
      h("div", { class: "tl" }, h("span", { class: "tile", style: { "--ch": "var(--led)", width: "36px", height: "36px" } }, icon("fx")), h("div", {}, h("b", { text: p.name }), h("small", { text: [p.vendor, (p.category || "").replace(/^Fx\|?/, "")].filter(Boolean).join(", ") }))),
      h("div", { class: "used" }, ...(users.length ? users.map((c) => { const s = h("span", { text: c.name }); s.style.setProperty("--ch", c.color); return s; }) : [h("small", { text: "Not used yet" })])),
      h("button", { class: "btn small", onclick: (e) => menu(e, [{ header: `Add ${p.name} to` }, ...S.model.channels.map((c) => [c.icon, c.name, () => jm("plugin.add", { channel: c.id, pluginId: p.id }).then((r) => r.ok && toast(`Added ${p.name} to ${c.name}`))])]) }, icon("plus"), "Add to channel")));
  }
  const page_ = h("div", { class: "fxpage" },
    h("h1", { text: "Effects library" }),
    h("p", { class: "lead", text: "Every VST3 effect on this PC. The standard VST3 folder is always scanned, plus any folders you add in Settings. New plugins are checked in a separate process first, so a broken one can't crash the mixer." }),
    h("div", { class: "row-flex" }, search,
      h("div", { class: "cats", style: { margin: "0" } }, ...CATS.map(([n]) => h("button", { class: n === pluginCat ? "on" : "", onclick: () => { pluginCat = n; boardSig = ""; render(); } }, n))),
      h("span", { style: { flex: "1" } }),
      h("span", { class: "note", text: S.scanning ? "Scanning " + (S.scanProgress || "...") : "" }),
      h("button", { class: "btn small", disabled: S.scanning, onclick: () => jm("plugin.scan") }, icon("refresh"), "Scan again")),
    S.plugins.length ? grid : h("p", { class: "note", style: { marginTop: "18px" }, text: "No plugins found. Install VST3 effects, then press Scan again." }));
  $("page").replaceChildren(page_);
  if (keepSearch) { search.focus(); search.setSelectionRange(search.value.length, search.value.length); }
}

// ============================================================================ modals
function modal(...content) {
  const m = $("modal");
  m.replaceChildren(...content.filter(Boolean));
  $("modalBack").classList.remove("hidden");
  const first = m.querySelector("input, select, button.primary");
  if (first) setTimeout(() => first.focus(), 30);
}
function closeModal() { $("modalBack").classList.add("hidden"); $("modal").replaceChildren(); }
$("modalBack").addEventListener("mousedown", (e) => { if (e.target === $("modalBack")) closeModal(); });
document.addEventListener("keydown", (e) => { if (e.key === "Escape") { closeMenu(); if (!$("modalBack").classList.contains("hidden")) closeModal(); else if (fxChannel) closeInspector(); } });

function askName(title, lead, value, done) {
  const input = h("input", { type: "text", maxlength: 32, value });
  const submit = () => { const v = input.value.trim(); if (v) { closeModal(); done(v); } };
  input.addEventListener("keydown", (e) => e.key === "Enter" && submit());
  modal(h("h2", { text: title }), lead ? h("p", { class: "lead", text: lead }) : null, h("div", { class: "field" }, h("label", { text: "Name" }), input),
    h("div", { class: "actions" }, h("button", { class: "btn", onclick: closeModal }, "Cancel"), h("button", { class: "btn primary", onclick: submit }, "Save")));
  setTimeout(() => { input.focus(); input.select(); }, 30);
}
function confirmBox(title, lead, verb, done) {
  modal(h("h2", { text: title }), lead ? h("p", { class: "lead", text: lead }) : null,
    h("div", { class: "actions" }, h("button", { class: "btn", onclick: closeModal }, "Cancel"), h("button", { class: "btn primary", onclick: () => { closeModal(); done(); } }, verb)));
}
function deviceSelect(list, value, { allowNone, noneLabel, exclude = [] } = {}) {
  const sel = h("select", {});
  if (allowNone) sel.append(h("option", { value: "", text: noneLabel || "None" }));
  for (const d of S.devices[list]) if (!exclude.includes(d.id) || d.id === value) sel.append(h("option", { value: d.id, text: d.name + (d.default ? "  (Windows default)" : ""), selected: d.id === value }));
  if (value && !S.devices[list].some((d) => d.id === value)) sel.append(h("option", { value, text: "Disconnected device", selected: true }));
  return sel;
}
function field(label, hint, control) { return h("div", { class: "field" }, h("label", { text: label }), control, hint ? h("div", { class: "hint", text: hint }) : null); }

function openAddChannel() {
  let kind = "apps";
  const name = h("input", { type: "text", maxlength: 32, placeholder: "e.g. Music, Game, Guitar" });
  const devBox = h("div", {});
  const seg = h("div", { class: "seg" });
  const kinds = [["apps", "Apps"], ["input", "Input device"], ["loopback", "Playback capture"]];
  const draw = () => {
    seg.replaceChildren(...kinds.map(([k, l]) => h("button", { class: k === kind ? "on" : "", onclick: () => { kind = k; draw(); } }, l)));
    devBox.replaceChildren();
    if (kind === "input") devBox.append(field("Device", "A mic, an interface input, or a virtual cable's recording side.", deviceSelect("capture", "", {})));
    if (kind === "loopback") devBox.append(field("Device", "Captures everything playing on this playback device. Don't pick your Monitor or Stream output.", deviceSelect("render", "", { exclude: [S.model.sink, S.status.monitorDevice, S.model.streamDevice] })));
    if (kind === "apps") devBox.append(h("p", { class: "note", text: "Make the channel, then drag app chips onto it." }));
  };
  draw();
  const submit = async () => {
    const sel = devBox.querySelector("select");
    const r = await jm("channel.add", { kind, name: name.value.trim(), device: sel ? sel.value : undefined });
    if (r.ok) closeModal();
  };
  modal(h("h2", { text: "Add a channel" }), h("p", { class: "lead", text: "Each channel has its own level in both mixes, its own mute, and its own effects." }),
    field("Type", "", seg), field("Name", "", name), devBox,
    h("div", { class: "actions" }, h("button", { class: "btn", onclick: closeModal }, "Cancel"), h("button", { class: "btn primary", onclick: submit }, "Add channel")));
}

function openEditChannel(c) {
  let color = c.color, ic = c.icon;
  const name = h("input", { type: "text", maxlength: 32, value: c.name });
  const sw = h("div", { class: "swatches" });
  const ics = h("div", { class: "icons" });
  const draw = () => {
    sw.replaceChildren(...COLORS.map((col) => { const b = h("button", { class: "swatch" + (col === color ? " on" : ""), "aria-label": col, onclick: () => { color = col; draw(); } }); b.style.background = col; return b; }));
    ics.replaceChildren(...CH_ICONS.map((n) => h("button", { class: n === ic ? "on" : "", "aria-label": n, onclick: () => { ic = n; draw(); } }, icon(n))));
  };
  draw();
  const dev = c.kind === "input" ? deviceSelect("capture", c.device, { allowNone: true, noneLabel: "No device" }) : c.kind === "loopback" ? deviceSelect("render", c.device, { allowNone: true, noneLabel: "No device", exclude: [S.model.sink, S.status.monitorDevice, S.model.streamDevice] }) : null;
  const trimOut = h("b", { text: (c.trim > 0 ? "+" : "") + c.trim.toFixed(1) + " dB" });
  const trim = h("input", { type: "range", min: -24, max: 24, step: 0.5, value: c.trim, oninput: (e) => { const v = Number(e.target.value); trimOut.textContent = (v > 0 ? "+" : "") + v.toFixed(1) + " dB"; } });
  const save = async () => {
    const args = { id: c.id, name: name.value.trim(), color, icon: ic, trim: Number(trim.value) };
    if (dev) args.device = dev.value;
    const r = await jm("channel.update", args);
    if (r.ok) closeModal();
  };
  modal(h("h2", { text: "Edit channel" }), field("Name", "", name), field("Color", "", sw), field("Icon", "", ics),
    dev ? field("Device", "", dev) : null,
    field("Input trim", "Boosts or cuts the signal before the effects. Use it if a mic or app is too quiet or too hot.", h("div", { class: "row-flex" }, trim, trimOut)),
    h("div", { class: "actions" }, h("button", { class: "btn", onclick: closeModal }, "Cancel"), h("button", { class: "btn primary", onclick: save }, "Save")));
}

function openSettings() {
  const m = S.model, st = S.status;
  const sink = deviceSelect("render", m.sink, { allowNone: true, noneLabel: "Not set" });
  const mon = deviceSelect("render", m.monitorDevice, { allowNone: true, noneLabel: "Windows default output" });
  const str = deviceSelect("render", m.streamDevice, { allowNone: true, noneLabel: "Off" });
  const setDev = (role, sel) => sel.addEventListener("change", () => jm("device.set", { role, id: sel.value }));
  setDev("sink", sink); setDev("monitor", mon); setDev("stream", str);
  const lat = h("div", { class: "seg" }, ...[["Low", 0], ["Normal", 1], ["Safe", 2]].map(([l, v]) => h("button", { class: m.latency === v ? "on" : "", onclick: async () => { await jm("settings", { latency: v }); openSettings(); } }, l)));
  const toggleRow = (label, hint, on, cb) => h("div", { class: "field" }, h("div", { class: "row-flex spread" }, h("label", { text: label }), h("button", { class: "toggle" + (on ? " on" : ""), role: "switch", "aria-checked": on, onclick: async () => { await cb(!on); openSettings(); } })), hint ? h("div", { class: "hint", text: hint }) : null);
  const folderIn = h("input", { class: "search", type: "text", placeholder: "D:\\Plugins\\VST3" });
  const folders = h("div", { style: { display: "flex", flexDirection: "column", gap: "6px" } }, ...m.pluginFolders.map((f) => h("div", { class: "folder" }, h("span", { text: f, title: f }), h("button", { class: "mini", "aria-label": "Remove folder", onclick: async () => { await jm("plugin.folders", { folders: m.pluginFolders.filter((x) => x !== f) }); openSettings(); } }, icon("x")))));
  const addFolder = async () => { const v = folderIn.value.trim(); if (!v) return; const r = await jm("plugin.folders", { folders: [...m.pluginFolders, v] }); if (r.ok) { await jm("plugin.scan"); openSettings(); } };

  modal(h("h2", { text: "Settings" }),
    h("div", { class: "section first", text: "Devices" }),
    field("Apps play into", "A virtual device nobody listens to directly (like VB-CABLE Input). Apps play into it, and the mixer picks each one up. " + (st.sink === "notDefault" ? "It isn't the Windows default yet." : ""), h("div", { class: "row-flex" }, sink, h("button", { class: "btn", onclick: () => jm("sink.makeDefault").then((r) => r.ok && toast("It's the Windows default now.")) }, "Make default"))),
    field("Monitor (what you hear)", "Your headphones or speakers.", mon),
    field("Stream (what others hear)", "A second virtual device. In OBS, Discord or Zoom, pick its recording side as the microphone to send them the Stream mix.", str),
    h("div", { class: "section", text: "Audio" }),
    field("Latency", "Low is snappiest. Pick Safe if you hear crackles.", lat),
    toggleRow("Clip guard", "Gently limits both mixes so loud moments never distort.", m.clipGuard, (v) => jm("settings", { clipGuard: v })),
    h("div", { class: "section", text: "App" }),
    toggleRow("Start with Windows", "Opens in the tray when you sign in.", st.autostart, (v) => jm("autostart", { on: v })),
    h("div", { class: "section", text: "Plugin folders" }),
    h("p", { class: "note", text: "The standard VST3 folder is always included. Only add folders you trust: plugins are programs." }),
    folders,
    h("div", { class: "row-flex", style: { marginTop: "8px" } }, folderIn, h("button", { class: "btn", onclick: addFolder }, icon("plus"), "Add")),
    h("div", { class: "row-flex spread", style: { marginTop: "18px" } }, h("span", { class: "note", text: "Jimmy Mixer " + S.version }), h("div", { class: "row-flex" }, h("button", { class: "btn", onclick: () => { closeModal(); setupShown = true; openSetup(0); } }, "Run setup again"), h("button", { class: "btn primary", onclick: closeModal }, "Done"))));
}

function openSetup(step) {
  const steps = 4;
  const bar = h("div", { class: "steps" }, ...Array.from({ length: steps }, (_, i) => h("i", { class: i <= step ? "on" : "" })));
  const nav = (sel, apply) => h("div", { class: "actions" },
    step > 0 ? h("button", { class: "btn", onclick: () => openSetup(step - 1) }, "Back") : h("button", { class: "btn", onclick: closeModal }, "Later"),
    h("button", { class: "btn primary", onclick: async () => { if (apply) { const r = await apply(sel ? sel.value : ""); if (r && r.ok === false) return; } if (step + 1 < steps) openSetup(step + 1); else finishSetup(); } }, step + 1 < steps ? "Next" : "Finish"));
  if (step === 0) {
    const guess = S.devices.render.find((d) => /cable input|virtual|voicemeeter|vb-audio/i.test(d.name));
    const sel = deviceSelect("render", S.model.sink || (guess && guess.id) || "", { allowNone: true, noneLabel: "Pick a device" });
    modal(bar, h("h2", { text: "1. Where should apps play?" }),
      h("p", { class: "lead", text: "Pick a virtual playback device that nobody listens to directly, like \"CABLE Input\" from the free VB-CABLE, or a virtual device from your interface. Apps play into it silently, and Jimmy Mixer picks up each app on its own so you can mix them." }),
      field("Apps play into", "Don't pick your headphones here.", sel), nav(sel, (id) => id ? jm("device.set", { role: "sink", id }) : (toast("Pick a device first", true), { ok: false })));
  } else if (step === 1) {
    const sel = deviceSelect("render", S.model.monitorDevice, { allowNone: true, noneLabel: "Windows default output", exclude: [S.model.sink] });
    modal(bar, h("h2", { text: "2. What do you listen on?" }), h("p", { class: "lead", text: "Your headphones or speakers. The Monitor mix plays here." }), field("Monitor output", "", sel), nav(sel, (id) => jm("device.set", { role: "monitor", id })));
  } else if (step === 2) {
    const mic = S.model.channels.find((c) => c.kind === "input");
    const sel = deviceSelect("capture", mic ? mic.device : "", { allowNone: true, noneLabel: "No mic" });
    modal(bar, h("h2", { text: "3. Which mic?" }), h("p", { class: "lead", text: "This feeds the Mic channel. You can add more inputs later." }), field("Microphone", "", sel),
      nav(sel, (id) => mic ? jm("channel.update", { id: mic.id, device: id }) : jm("channel.add", { kind: "input", name: "Mic", device: id })));
  } else {
    const sel = deviceSelect("render", S.model.streamDevice, { allowNone: true, noneLabel: "Skip for now", exclude: [S.model.sink, S.status.monitorDevice] });
    modal(bar, h("h2", { text: "4. Send a mix to OBS or Discord (optional)" }),
      h("p", { class: "lead", text: "Pick a second virtual device. Then in OBS, Discord or Zoom, choose its recording side as your microphone. They'll get the Stream mix, with its own levels, while you hear the Monitor mix." }),
      field("Stream output", "", sel), nav(sel, (id) => jm("device.set", { role: "stream", id })));
  }
}
async function finishSetup() {
  closeModal();
  if (S.model.sink && S.status.sink !== "ok") await jm("sink.makeDefault");
  await jm("setup.done");
  toast("You're set. Drag app chips between channels to sort them.");
}


// ============================================================================ menu / toast
let openMenuEl = null;
function closeMenu() { if (openMenuEl) { openMenuEl.remove(); openMenuEl = null; } }
/** items: [icon, label, fn, class] | null (divider) | { header } ; items with no fn are skipped */
function menu(e, items) {
  e.stopPropagation();
  closeMenu();
  const m = h("div", { class: "menu", role: "menu" });
  for (const it of items) {
    if (!it) { if (m.lastChild && m.lastChild.tagName !== "HR") m.append(h("hr")); continue; }
    if (it.header) { m.append(h("div", { class: "mh", text: it.header })); continue; }
    const [ic, label, fn, cls] = it;
    if (!fn) continue;
    m.append(h("button", { class: cls || "", role: "menuitem", onclick: () => { closeMenu(); fn(); } }, ic ? icon(ic) : null, label));
  }
  if (m.lastChild && m.lastChild.tagName === "HR") m.lastChild.remove();
  document.body.append(m);
  const r = m.getBoundingClientRect();
  m.style.left = Math.max(8, Math.min(e.clientX, innerWidth - r.width - 8)) + "px";
  m.style.top = Math.max(8, Math.min(e.clientY + 6, innerHeight - r.height - 8)) + "px";
  openMenuEl = m;
  const first = m.querySelector("button");
  if (first) first.focus();
}
document.addEventListener("mousedown", (e) => { if (openMenuEl && !openMenuEl.contains(e.target)) closeMenu(); });
function toast(text, err = false) {
  const t = h("div", { class: "toast" + (err ? " err" : ""), text });
  $("toasts").append(t);
  setTimeout(() => t.remove(), err ? 5000 : 2600);
}

// ============================================================================ preview mode (plain browser, no engine)
// Lets the page be opened in a normal browser for design work. Never used inside the app.
const mock = (() => {
  const listeners = {};
  const cap = [{ id: "{0.0.1.00000000}.{mic}", name: "Fader1 (RØDECaster)", default: true }, { id: "{0.0.1.00000000}.{cab}", name: "CABLE Output (VB-Audio)", default: false }];
  const ren = [{ id: "{0.0.0.00000000}.{sys}", name: "System (RØDECaster)", default: false }, { id: "{0.0.0.00000000}.{rt}", name: "Realtek Digital Output", default: true }, { id: "{0.0.0.00000000}.{va}", name: "Virtual A (RØDECaster)", default: false }];
  const lvl = (db = 0, mute = false) => ({ db, mute });
  const ch = (id, name, kind, color, icon_, extra = {}) => ({ id, name, kind, device: "", color, icon: icon_, trim: 0, apps: [], monitor: lvl(), stream: lvl(), plugins: [], status: "ok", ...extra });
  const model = {
    sink: ren[1].id, monitorDevice: ren[0].id, streamDevice: ren[2].id, monitor: lvl(), stream: lvl(-2), clipGuard: true, latency: 1, activePreset: "p-2", setupDone: true, pluginFolders: [],
    channels: [
      ch("mic", "Mic", "input", "#ff6b8a", "mic", { device: cap[0].id, monitor: lvl(-6, true), plugins: [{ uid: "fx-1", pluginId: "a", name: "RNNoise", bypass: false, mono: true }, { uid: "fx-2", pluginId: "b", name: "TDR Nova", bypass: false, latencyMs: 0 }, { uid: "fx-3", pluginId: "c", name: "Leveler", bypass: true, latencyMs: 1.5 }] }),
      ch("system", "System", "system", "#8b7bff", "system", { monitor: lvl(-6), stream: lvl(-12) }),
      ch("music", "Music", "apps", "#2fd3c0", "music", { apps: ["spotify.exe"], monitor: lvl(-8), stream: lvl(-18) }),
      ch("game", "Game", "apps", "#ffb547", "game", { apps: ["cs2.exe"], stream: lvl(-4) }),
      ch("chat", "Chat", "apps", "#5cc8ff", "chat", { apps: ["discord.exe"], stream: lvl(0, true) }),
      ch("browser", "Browser", "apps", "#e07bff", "browser", { apps: ["brave.exe"], monitor: lvl(-3) }),
    ],
  };
  const st = {
    model, devices: { capture: cap, render: ren },
    apps: [{ exe: "spotify.exe", name: "Spotify", channel: "music", active: true }, { exe: "discord.exe", name: "Discord", channel: "chat", active: true }, { exe: "brave.exe", name: "Brave", channel: "browser", active: true }, { exe: "obs64.exe", name: "OBS", channel: "system", active: false }, { exe: "rodecaster app.exe", name: "RØDECaster App", channel: "system", active: true }],
    presets: [{ id: "p-1", name: "Streaming" }, { id: "p-2", name: "Therapy" }, { id: "p-3", name: "Rap Vocals" }], presetModified: true,
    plugins: [{ id: "a", name: "RNNoise", vendor: "werman", category: "Fx|Restoration" }, { id: "b", name: "TDR Nova", vendor: "Tokyo Dawn Labs", category: "Fx|EQ" }, { id: "c", name: "ReaComp", vendor: "Cockos", category: "Fx|Dynamics" }, { id: "d", name: "Valhalla Supermassive", vendor: "Valhalla DSP", category: "Fx|Reverb" }, { id: "e", name: "TDR Kotelnikov", vendor: "Tokyo Dawn Labs", category: "Fx|Dynamics" }],
    scanning: false, scanProgress: "", status: { monitor: "ok", monitorDevice: ren[0].id, stream: "ok", sink: "ok", perApp: true, autostart: true }, version: "preview",
  };
  const emit = (e, d) => (listeners[e] || []).forEach((f) => f(d));
  const find = (id) => model.channels.find((c) => c.id === id);
  const findFx = (uid) => { for (const c of model.channels) { const i = c.plugins.findIndex((p) => p.uid === uid); if (i >= 0) return [c, i]; } return [null, -1]; };
  setInterval(() => {
    const out = {};
    for (const c of model.channels) {
      const base = c.kind === "input" ? 0.55 : st.apps.some((a) => a.channel === c.id && a.active) ? 0.4 : 0;
      const v = base * (0.35 + Math.random() * 0.65);
      out[c.id] = [v, c.monitor.mute ? 0 : v * Math.pow(10, c.monitor.db / 20), c.stream.mute ? 0 : v * Math.pow(10, c.stream.db / 20)];
    }
    emit("meters", { ch: out, master: [0.35 + Math.random() * 0.2, 0.45 + Math.random() * 0.2] });
  }, 50);
  return {
    on(e, f) { (listeners[e] = listeners[e] || []).push(f); if (e === "state") setTimeout(() => f(st), 0); },
    async call(r) {
      const c = find(r.id), mix = r.mix;
      switch (r.cmd) {
        case "state": return { ok: true, ...st };
        case "meters": return { ok: true };
        case "channel.level": for (const m of mix === "both" ? ["monitor", "stream"] : [mix]) c[m].db = r.db; st.presetModified = true; break;
        case "channel.mute": for (const m of mix === "both" ? ["monitor", "stream"] : [mix]) c[m].mute = r.mute ?? !c[m].mute; break;
        case "master.level": model[mix].db = r.db; break;
        case "master.mute": model[mix].mute = !model[mix].mute; break;
        case "app.assign": { const a = st.apps.find((x) => x.exe === r.exe); if (a) a.channel = r.channel; break; }
        case "plugin.bypass": { const [cc, i] = findFx(r.uid); if (cc) cc.plugins[i].bypass = !cc.plugins[i].bypass; break; }
        case "plugin.rename": { const [cc, i] = findFx(r.uid); if (cc) cc.plugins[i].name = r.newName; break; }
        case "plugin.remove": { const [cc, i] = findFx(r.uid); if (cc) cc.plugins.splice(i, 1); break; }
        case "plugin.move": { const [cc, i] = findFx(r.uid); if (cc) { const [p] = cc.plugins.splice(i, 1); cc.plugins.splice(r.index, 0, p); } break; }
        case "plugin.add": { const cc = find(r.channel); const p = st.plugins.find((x) => x.id === r.pluginId); cc.plugins.splice(r.index ?? cc.plugins.length, 0, { uid: "fx-" + Math.random().toString(16).slice(2, 8), pluginId: p.id, name: p.name, bypass: false }); break; }
        case "chain.bypass": { const cc = find(r.channel); const off = !cc.plugins.every((p) => p.bypass); cc.plugins.forEach((p) => (p.bypass = off)); break; }
        case "chain.copy": { const a = find(r.from), b = find(r.to); if (r.mode === "replace") b.plugins = []; b.plugins.push(...a.plugins.map((p) => ({ ...p, uid: "fx-" + Math.random().toString(16).slice(2, 8) }))); break; }
        case "channel.move": { const i = model.channels.findIndex((x) => x.id === r.id); const [x] = model.channels.splice(i, 1); model.channels.splice(r.index, 0, x); break; }
        case "preset.apply": model.activePreset = r.id; st.presetModified = false; break;
        case "plugin.editor": return { ok: false, error: "Plugin windows only open in the app." };
        default: return { ok: true };
      }
      emit("state", st);
      return { ok: true };
    },
  };
})();

// ============================================================================ boot
on("state", (v) => { S = v; render(); });
on("meters", (m) => {
  for (const [id, arr] of Object.entries(m.ch || {})) {
    setMeter(id + ":in", arr[0]);
    setMeter(id + ":monitor", arr[1]);
    setMeter(id + ":stream", arr[2]);
  }
  if (m.master) { setMeter("master:monitor", m.master[0]); setMeter("master:stream", m.master[1]); }
});
document.addEventListener("visibilitychange", () => call({ cmd: "meters", on: !document.hidden }));
call({ cmd: "meters", on: !document.hidden });
call({ cmd: "state" }).then((v) => { if (v && v.model) { S = v; render(); } });
