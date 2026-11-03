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

// ============================================================================ tiny DOM helpers
const $ = (id) => document.getElementById(id);
function h(tag, attrs = {}, ...kids) {
  const el = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (v === undefined || v === null || v === false) continue;
    if (k === "class") el.className = v;
    else if (k === "text") el.textContent = v;
    else if (k.startsWith("on")) el.addEventListener(k.slice(2), v);
    else if (k === "style") Object.assign(el.style, v);
    else el.setAttribute(k, v === true ? "" : v);
  }
  for (const kid of kids.flat()) if (kid !== null && kid !== undefined && kid !== false) el.append(kid instanceof Node ? kid : document.createTextNode(String(kid)));
  return el;
}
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
  up: [["path", { d: "M18 15l-6-6-6 6" }]],
  down: [["path", { d: "M6 9l6 6 6-6" }]],
  left: [["path", { d: "M15 18l-6-6 6-6" }]],
  right: [["path", { d: "M9 18l6-6-6-6" }]],
  open: [["path", { d: "M14 3h7v7M10 14L21 3M21 14v7H3V3h7" }]],
  trash: [["path", { d: "M3 6h18M8 6V4h8v2M6 6l1 15h10l1-15" }]],
  save: [["path", { d: "M5 3h11l5 5v13H5zM8 3v5h8M8 21v-7h8v7" }]],
  refresh: [["path", { d: "M21 12a9 9 0 1 1-3-6.7L21 8M21 3v5h-5" }]],
  edit: [["path", { d: "M12 20h9M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4z" }]],
  alert: [["path", { d: "M12 9v4M12 17h.01M10.3 3.9L1.8 18a2 2 0 0 0 1.7 3h17a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z" }]],
  bars: [["path", { d: "M6 20V10M10 20V4M14 20v-8M18 20V7" }]],
};
const CH_ICONS = ["mic", "app", "game", "music", "chat", "browser", "system", "video", "speaker", "fx"];
const COLORS = ["#ff5c7a", "#7c5cff", "#2ec4b6", "#ffb020", "#4d9fff", "#e05cff", "#5cd65c", "#ff8a3d", "#c0c0d0"];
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
const fmtDb = (db) => (db <= MIN_DB ? "-inf" : (db > 0 ? "+" : "") + db.toFixed(1)) + " dB";
const peakToPos = (pk) => (pk <= 0.000001 ? 0 : Math.min(1, Math.max(0, (20 * Math.log10(pk) + 60) / 60)));

// ============================================================================ state
let S = null;          // latest view from the engine
let stripSig = "";     // rebuild strips only when the layout changes
const faders = new Map(); // key -> fader controller
const meters = new Map(); // key -> { el, target, shown }
let drawerChannel = null;
let setupShown = false;

async function refresh() {
  const v = await call({ cmd: "state" });
  if (v && v.model) { S = v; render(); }
}

// ============================================================================ meters
function setMeter(key, peak) {
  const m = meters.get(key);
  if (m) m.target = Math.max(m.target, peakToPos(peak));
}
let lastFrame = performance.now();
function animate(t) {
  const dt = Math.min(0.1, (t - lastFrame) / 1000);
  lastFrame = t;
  for (const m of meters.values()) {
    if (!m.el.isConnected) continue;
    // attack instantly, fall at ~24 dB per second
    m.shown = m.target > m.shown ? m.target : Math.max(m.target, m.shown - dt * 0.4);
    m.target = 0;
    m.el.style.height = ((1 - m.shown) * 100).toFixed(1) + "%"; // the cover shrinks as the level rises
  }
  requestAnimationFrame(animate);
}
requestAnimationFrame(animate);
function meterEl(key) {
  const lvl = h("div", { class: "lvl" });
  const el = h("div", { class: "meter" }, lvl);
  meters.set(key, { el: lvl, target: 0, shown: 0 });
  return el;
}

// ============================================================================ fader
function makeFader({ key, label, onSet }) {
  const fill = h("div", { class: "fill" });
  const track = h("div", { class: "track" }, fill);
  const thumb = h("div", { class: "thumb" });
  const el = h("div", { class: "fader", tabindex: 0, role: "slider", "aria-label": label, "aria-valuemin": MIN_DB, "aria-valuemax": MAX_DB }, h("div", { class: "rail" }, track, thumb), meterEl(key));
  const readout = h("div", { class: "db" });
  let value = 0, dragging = false, lastSent = 0, timer = null;

  function show(db) {
    const p = dbToPos(db);
    fill.style.height = (p * 100).toFixed(2) + "%";
    thumb.style.bottom = `calc(${(p * 100).toFixed(2)}% )`;
    readout.textContent = fmtDb(db);
    el.setAttribute("aria-valuenow", db);
    el.setAttribute("aria-valuetext", fmtDb(db));
  }
  function send(db, final) {
    value = db;
    show(db);
    const now = performance.now();
    clearTimeout(timer);
    if (final || now - lastSent > 45) { lastSent = now; onSet(db); }
    else timer = setTimeout(() => { lastSent = performance.now(); onSet(value); }, 50);
  }
  function fromEvent(e) {
    const r = track.getBoundingClientRect();
    return posToDb(1 - (e.clientY - r.top) / r.height);
  }
  el.addEventListener("pointerdown", (e) => {
    if (e.button !== 0) return;
    el.setPointerCapture(e.pointerId);
    dragging = true;
    el.focus();
    send(fromEvent(e), false);
  });
  el.addEventListener("pointermove", (e) => { if (dragging) send(fromEvent(e), false); });
  const end = (e) => { if (!dragging) return; dragging = false; send(fromEvent(e), true); };
  el.addEventListener("pointerup", end);
  el.addEventListener("pointercancel", () => { dragging = false; });
  el.addEventListener("dblclick", () => send(0, true));
  el.addEventListener("wheel", (e) => { e.preventDefault(); send(clampDb(value + (e.deltaY < 0 ? 0.5 : -0.5)), true); }, { passive: false });
  el.addEventListener("keydown", (e) => {
    const step = { ArrowUp: 0.5, ArrowDown: -0.5, PageUp: 3, PageDown: -3 }[e.key];
    if (step) { e.preventDefault(); send(clampDb(value + step), true); }
    else if (e.key === "Home") send(MIN_DB, true);
    else if (e.key === "End") send(MAX_DB, true);
    else if (e.key === "0") send(0, true);
  });
  const ctl = { el, readout, set(db, muted) { if (!dragging) { value = db; show(db); } el.parentElement && el.parentElement.classList.toggle("muted", !!muted); } };
  faders.set(key, ctl);
  return ctl;
}
const clampDb = (d) => Math.min(MAX_DB, Math.max(MIN_DB, Math.round(d * 2) / 2));

// ============================================================================ render
function render() {
  if (!S || !S.model) return;
  renderTop();
  renderStrips();
  renderMasters();
  renderBanner();
  if (drawerChannel) renderDrawer();
  if (!S.model.setupDone && !setupShown) { setupShown = true; openSetup(0); }
}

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
  box.append(h("div", { class: "preset-select" }, h("span", { class: "lbl", text: "Preset" }), sel, S.presetModified ? h("span", { class: "modified", title: "Changed since you saved it", text: "edited" }) : null));
  const active = S.presets.find((p) => p.id === S.model.activePreset);
  box.append(...[
    h("button", { class: "btn", disabled: !active, title: active ? `Save the current mix into "${active.name}"` : "Pick a preset first", onclick: () => jm("preset.save", { id: active.id }).then((r) => r.ok && toast(`Saved "${active.name}"`)) }, icon("save"), "Save"),
    h("button", { class: "btn", onclick: () => askName("New preset", "Saves everything: levels, mutes, effects and their settings, and which apps go where. Your mic mute is never changed by a preset.", "", (name) => jm("preset.save", { name }).then((r) => r.ok && toast(`Created "${name}"`))) }, icon("plus"), "New preset"),
    active ? h("button", { class: "icon-btn", title: "Rename or delete this preset", "aria-label": "Preset options", onclick: (e) => presetMenu(e, active) }, icon("dots")) : null,
  ].filter(Boolean));

  const pills = $("pills");
  pills.replaceChildren();
  const st = S.status;
  const monName = deviceName("render", st.monitorDevice) || "No output";
  pills.append(h("div", { class: "pill mon" + (st.monitor !== "ok" ? " bad" : ""), title: st.monitor === "ok" ? "Monitor mix plays here" : st.monitor, onclick: openSettings }, icon("headphones"), h("b", { text: monName })));
  const strName = S.model.streamDevice ? deviceName("render", S.model.streamDevice) || "Not connected" : "Off";
  pills.append(h("div", { class: "pill str" + (st.stream !== "ok" && st.stream !== "off" ? " bad" : ""), title: st.stream === "ok" ? "Stream mix goes here" : st.stream === "off" ? "No stream output set" : st.stream, onclick: openSettings }, icon("broadcast"), h("b", { text: strName })));
  const sb = $("settingsBtn");
  if (!sb.firstChild) sb.append(icon("gear"));
  sb.onclick = openSettings;
}

function presetMenu(e, p) {
  menu(e, [
    ["edit", "Rename", () => askName("Rename preset", "", p.name, (name) => jm("preset.rename", { id: p.id, name }))],
    null,
    ["trash", "Delete", () => confirmBox(`Delete "${p.name}"?`, "This can't be undone.", "Delete", () => jm("preset.delete", { id: p.id })), "danger"],
  ]);
}

function stripsSignature() {
  const m = S.model;
  return JSON.stringify([m.channels.map((c) => [c.id, c.name, c.kind, c.color, c.icon, c.device, c.status, c.plugins.map((p) => [p.uid, p.name, p.bypass, p.error || ""])]),
    S.apps.map((a) => [a.exe, a.channel, a.active, a.name]), S.devices.capture.map((d) => d.id), S.devices.render.map((d) => d.id)]);
}

function renderStrips() {
  const sig = stripsSignature();
  if (sig !== stripSig) {
    stripSig = sig;
    for (const k of [...faders.keys()]) if (!k.startsWith("master:")) faders.delete(k);
    for (const k of [...meters.keys()]) if (!k.startsWith("master:")) meters.delete(k);
    const box = $("strips");
    box.replaceChildren(...S.model.channels.map(stripEl), h("button", { class: "add-strip", onclick: openAddChannel }, icon("plus"), "Add channel"));
  }
  for (const c of S.model.channels) {
    for (const mix of ["monitor", "stream"]) {
      const f = faders.get(c.id + ":" + mix);
      if (f) f.set(c[mix].db, c[mix].mute);
      const b = document.querySelector(`[data-mute="${CSS.escape(c.id + ":" + mix)}"]`);
      if (b) { b.classList.toggle("on", c[mix].mute); b.replaceChildren(icon(c[mix].mute ? "muted" : "speaker")); b.setAttribute("aria-pressed", c[mix].mute); }
    }
  }
}

function stripEl(c) {
  const strip = h("div", { class: "strip", style: { "--ch": c.color }, "data-id": c.id });
  strip.style.setProperty("--ch", c.color);
  const name = h("div", { class: "ch-name", title: "Double-click to rename", text: c.name });
  name.addEventListener("dblclick", () => inlineRename(name, c));
  strip.append(h("div", { class: "strip-head" }, h("div", { class: "ch-icon" }, icon(c.icon)), name, h("button", { class: "dots", "aria-label": "Channel options", onclick: (e) => channelMenu(e, c) }, icon("dots"))));

  // what feeds this channel
  if (c.kind === "input" || c.kind === "loopback") {
    const dn = deviceName(c.kind === "input" ? "capture" : "render", c.device);
    const bad = c.status !== "ok";
    strip.append(h("div", { class: "ch-sub" + (bad ? " bad" : ""), title: bad ? c.status : dn, text: bad ? c.status : (c.kind === "loopback" ? "Everything on " : "") + dn }));
    strip.append(h("div", { class: "chips" }, h("span", { class: "empty", text: c.kind === "input" ? "Input device" : "Playback capture" })));
  } else {
    const mine = S.apps.filter((a) => a.channel === c.id);
    strip.append(h("div", { class: "ch-sub", text: c.kind === "system" ? "Everything else" : mine.length ? `${mine.length} app${mine.length > 1 ? "s" : ""}` : "Drag apps here" }));
    const chips = h("div", { class: "chips" });
    for (const a of mine) chips.append(appChip(a));
    // apps assigned here that aren't running right now
    for (const exe of c.apps.filter((e) => !mine.some((a) => a.exe === e))) chips.append(h("div", { class: "chip", title: exe + " (not playing)", draggable: "true", ondragstart: (e) => dragApp(e, exe), onclick: (e) => appMenu(e, exe) }, h("i", { class: "dot" }), h("span", { text: exe.replace(/\.exe$/, "") })));
    if (!chips.childNodes.length) chips.append(h("span", { class: "empty", text: c.kind === "system" ? "No apps playing" : "Drop an app chip here" }));
    strip.append(chips);
    strip.addEventListener("dragover", (e) => { if (e.dataTransfer.types.includes("text/x-jm-app")) { e.preventDefault(); strip.classList.add("drop"); } });
    strip.addEventListener("dragleave", () => strip.classList.remove("drop"));
    strip.addEventListener("drop", (e) => {
      strip.classList.remove("drop");
      const exe = e.dataTransfer.getData("text/x-jm-app");
      if (exe) { e.preventDefault(); jm("app.assign", { exe, channel: c.id }); }
    });
  }

  // effects
  const fx = h("div", { class: "fx-row" });
  for (const p of c.plugins) {
    fx.append(h("button", { class: "fx" + (p.bypass ? " off" : "") + (p.error ? " err" : ""), title: p.error ? p.error : `${p.name}: click to open, right-click to turn ${p.bypass ? "on" : "off"}`, onclick: () => p.error ? openDrawer(c.id) : jm("plugin.editor", { uid: p.uid }), oncontextmenu: (e) => { e.preventDefault(); jm("plugin.bypass", { uid: p.uid }); } }, h("i", { class: "led" }), h("span", { text: p.name })));
  }
  fx.append(h("button", { class: "fx add", title: "Effects for this channel", onclick: () => openDrawer(c.id) }, icon(c.plugins.length ? "fx" : "plus"), c.plugins.length ? "" : "Effects"));
  strip.append(fx);

  // two faders: what you hear, what the stream hears
  const faderBox = h("div", { class: "faders" });
  for (const [mix, ic, lbl] of [["monitor", "headphones", "Monitor"], ["stream", "broadcast", "Stream"]]) {
    const f = makeFader({ key: c.id + ":" + mix, label: `${c.name} ${lbl} level`, onSet: (db) => call({ cmd: "channel.level", id: c.id, mix, db }) });
    const mute = h("button", { class: "mute", "data-mute": c.id + ":" + mix, title: `Mute ${c.name} in the ${lbl} mix`, "aria-label": `Mute ${c.name} in the ${lbl} mix`, onclick: () => jm("channel.mute", { id: c.id, mix }) }, icon("speaker"));
    faderBox.append(h("div", { class: "fcol " + (mix === "monitor" ? "mon" : "str") }, h("div", { class: "tag", title: lbl + " mix" }, icon(ic), lbl === "Monitor" ? "Mon" : "Str"), f.el, f.readout, mute));
  }
  strip.append(faderBox);
  return strip;
}

function appChip(a) {
  return h("div", { class: "chip" + (a.active ? " active" : ""), title: `${a.name} (${a.exe})\nDrag to another channel, or click`, draggable: "true", ondragstart: (e) => dragApp(e, a.exe), ondragend: (e) => e.target.classList.remove("dragging"), onclick: (e) => appMenu(e, a.exe) }, h("i", { class: "dot" }), h("span", { text: a.name }));
}
function dragApp(e, exe) {
  e.dataTransfer.setData("text/x-jm-app", exe);
  e.dataTransfer.effectAllowed = "move";
  e.target.classList.add("dragging");
}
function appMenu(e, exe) {
  const targets = S.model.channels.filter((c) => c.kind === "apps" || c.kind === "system");
  menu(e, targets.map((c) => [c.icon, "Move to " + c.name, () => jm("app.assign", { exe, channel: c.id })]));
}

function inlineRename(el, c) {
  el.contentEditable = "true";
  el.focus();
  document.getSelection().selectAllChildren(el);
  const finish = (save) => {
    el.contentEditable = "false";
    const name = el.textContent.trim();
    if (save && name && name !== c.name) jm("channel.update", { id: c.id, name });
    else el.textContent = c.name;
  };
  el.onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); finish(true); el.blur(); } if (e.key === "Escape") { finish(false); el.blur(); } };
  el.onblur = () => el.contentEditable === "true" && finish(true);
}

function channelMenu(e, c) {
  const i = S.model.channels.findIndex((x) => x.id === c.id);
  menu(e, [
    ["edit", "Edit channel", () => openEditChannel(c)],
    ["fx", "Effects", () => openDrawer(c.id)],
    null,
    ["left", "Move left", i > 0 ? () => jm("channel.move", { id: c.id, index: i - 1 }) : null],
    ["right", "Move right", i < S.model.channels.length - 1 ? () => jm("channel.move", { id: c.id, index: i + 1 }) : null],
    null,
    c.kind === "system" ? null : ["trash", "Remove channel", () => confirmBox(`Remove ${c.name}?`, c.kind === "apps" ? "Its apps go back to System." : "", "Remove", () => jm("channel.remove", { id: c.id })), "danger"],
  ]);
}

function renderMasters() {
  const box = $("masters");
  if (!box.childNodes.length) {
    for (const [mix, ic, lbl] of [["monitor", "headphones", "Monitor"], ["stream", "broadcast", "Stream"]]) {
      const f = makeFader({ key: "master:" + mix, label: lbl + " mix level", onSet: (db) => call({ cmd: "master.level", mix, db }) });
      const mute = h("button", { class: "mute", "data-mute": "master:" + mix, "aria-label": `Mute the ${lbl} mix`, onclick: () => jm("master.mute", { mix }) }, icon("speaker"));
      box.append(h("div", { class: "master " + (mix === "monitor" ? "mon" : "str") }, h("h3", {}, icon(ic), lbl), h("div", { class: "dev", "data-dev": mix }), h("div", { class: "fcol " + (mix === "monitor" ? "mon" : "str"), style: { flex: "1", width: "100%" } }, f.el, f.readout, mute)));
    }
  }
  for (const mix of ["monitor", "stream"]) {
    const L = S.model[mix];
    faders.get("master:" + mix).set(L.db, L.mute);
    const b = box.querySelector(`[data-mute="master:${mix}"]`);
    b.classList.toggle("on", L.mute);
    b.replaceChildren(icon(L.mute ? "muted" : "speaker"));
    const dev = box.querySelector(`[data-dev="${mix}"]`);
    dev.textContent = mix === "monitor" ? deviceName("render", S.status.monitorDevice) || "No output" : S.model.streamDevice ? deviceName("render", S.model.streamDevice) || "Not connected" : "Not set. Pick one in Settings to send this mix to OBS or Discord.";
  }
}

function renderBanner() {
  const b = $("banner");
  const st = S.status;
  let msg = null, action = null;
  if (!S.model.sink) msg = "Pick the device apps play into, so the mixer can pick each app up.", action = ["Set up", () => openSetup(0)];
  else if (st.sink === "notDefault") msg = "Windows isn't sending sound to the mixer by default, so new apps will skip it.", action = ["Fix it", () => jm("sink.makeDefault").then((r) => r.ok && toast("Done. Apps now play through Jimmy Mixer."))];
  else if (!st.perApp) msg = "This version of Windows can't capture apps one by one. Update Windows (needs Windows 10 21H2 / build 20348 or newer, or Windows 11).";
  else if (st.monitor !== "ok") msg = st.monitor, action = ["Settings", openSettings];
  if (!msg) { b.classList.add("hidden"); return; }
  b.replaceChildren(...[icon("alert"), h("span", { text: msg }), action ? h("button", { class: "btn primary", onclick: action[1] }, action[0]) : null].filter(Boolean));
  b.classList.remove("hidden");
}

// ============================================================================ effects drawer
function openDrawer(id) { drawerChannel = id; renderDrawer(); }
function closeDrawer() { drawerChannel = null; $("drawer").classList.add("hidden"); }
let pluginFilter = "";
function renderDrawer() {
  const c = S.model.channels.find((x) => x.id === drawerChannel);
  const d = $("drawer");
  if (!c) return closeDrawer();
  const keepFocus = document.activeElement && document.activeElement.classList.contains("search");
  d.replaceChildren();
  d.append(h("div", { class: "drawer-head" }, h("div", { class: "ch-icon", style: { "--ch": c.color } }, icon("fx")), h("h2", { text: `${c.name} effects` }), h("button", { class: "icon-btn", "aria-label": "Close", onclick: closeDrawer }, icon("x"))));
  d.querySelector(".ch-icon").style.setProperty("--ch", c.color);
  const body = h("div", { class: "drawer-body" });
  body.append(h("div", { class: "note", text: "Effects run top to bottom. Click Open to show an effect's own window. Settings are saved automatically and inside presets." }));
  if (!c.plugins.length) body.append(h("div", { class: "note", text: "No effects on this channel yet." }));
  c.plugins.forEach((p, i) => {
    const meta = p.error ? h("small", { class: "err", text: p.error }) : h("small", { text: [p.mono ? "mono" : "stereo", p.latencyMs ? p.latencyMs.toFixed(1) + " ms delay" : ""].filter(Boolean).join(" · ") });
    body.append(h("div", { class: "fx-item" },
      h("button", { class: "toggle" + (p.bypass ? "" : " on"), role: "switch", "aria-checked": !p.bypass, title: p.bypass ? "Off: click to turn on" : "On: click to turn off", onclick: () => jm("plugin.bypass", { uid: p.uid }) }),
      h("div", { class: "nm" }, h("b", { text: p.name }), meta),
      h("button", { class: "mini", title: "Move up", disabled: i === 0, onclick: () => jm("plugin.move", { uid: p.uid, index: i - 1 }) }, icon("up")),
      h("button", { class: "mini", title: "Move down", disabled: i === c.plugins.length - 1, onclick: () => jm("plugin.move", { uid: p.uid, index: i + 1 }) }, icon("down")),
      h("button", { class: "mini", title: "Open", disabled: !!p.error, onclick: () => jm("plugin.editor", { uid: p.uid }) }, icon("open")),
      h("button", { class: "mini", title: "Remove", onclick: () => jm("plugin.remove", { uid: p.uid }) }, icon("trash"))));
  });

  body.append(h("div", { class: "section-title", text: "Add an effect" }));
  const search = h("input", { class: "search", type: "text", placeholder: "Search your VST3 plugins", value: pluginFilter, oninput: (e) => { pluginFilter = e.target.value; renderPluginList(list, c); } });
  body.append(search);
  const list = h("div", { class: "plugin-list" });
  renderPluginList(list, c);
  body.append(list);
  body.append(h("div", { class: "row spread" },
    h("span", { class: "note", text: S.scanning ? "Scanning " + (S.scanProgress || "...") : `${S.plugins.length} plugin${S.plugins.length === 1 ? "" : "s"} found` }),
    h("button", { class: "btn", disabled: S.scanning, onclick: () => jm("plugin.scan") }, icon("refresh"), "Scan again")));
  body.append(h("div", { class: "note", text: "Plugins come from C:\\Program Files\\Common Files\\VST3 plus any folders you add in Settings. Each plugin is checked in a separate process first, so a broken one can't crash the mixer." }));
  d.append(body);
  d.classList.remove("hidden");
  if (keepFocus) { search.focus(); search.setSelectionRange(search.value.length, search.value.length); }
}
function renderPluginList(list, c) {
  const q = pluginFilter.trim().toLowerCase();
  const items = S.plugins.filter((p) => !q || (p.name + " " + p.vendor + " " + p.category).toLowerCase().includes(q)).slice(0, 80);
  list.replaceChildren(...items.map((p) => h("button", { class: "plugin-row", onclick: async () => { const r = await jm("plugin.add", { channel: c.id, pluginId: p.id }); if (r.ok) toast(`Added ${p.name}`); } },
    icon("plus"), h("div", {}, h("b", { text: p.name }), h("small", { text: [p.vendor, p.category].filter(Boolean).join(" · ") })))));
  if (!items.length) list.append(h("div", { class: "note", text: S.plugins.length ? "Nothing matches." : "No plugins found yet. Install VST3 effects (like RNNoise or TDR Nova), then press Scan again." }));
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
document.addEventListener("keydown", (e) => { if (e.key === "Escape") { closeMenu(); if (!$("modalBack").classList.contains("hidden")) closeModal(); else if (drawerChannel) closeDrawer(); } });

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
    field("Input trim", "Boosts or cuts the signal before the effects. Use it if a mic or app is too quiet or too hot.", h("div", { class: "row" }, trim, trimOut)),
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
  const toggleRow = (label, hint, on, cb) => h("div", { class: "field" }, h("div", { class: "row spread" }, h("label", { text: label }), h("button", { class: "toggle" + (on ? " on" : ""), role: "switch", "aria-checked": on, onclick: async () => { await cb(!on); openSettings(); } })), hint ? h("div", { class: "hint", text: hint }) : null);
  const folderIn = h("input", { class: "search", type: "text", placeholder: "D:\\Plugins\\VST3" });
  const folders = h("div", { style: { display: "flex", flexDirection: "column", gap: "6px" } }, ...m.pluginFolders.map((f) => h("div", { class: "folder" }, h("span", { text: f, title: f }), h("button", { class: "mini", "aria-label": "Remove folder", onclick: async () => { await jm("plugin.folders", { folders: m.pluginFolders.filter((x) => x !== f) }); openSettings(); } }, icon("x")))));
  const addFolder = async () => { const v = folderIn.value.trim(); if (!v) return; const r = await jm("plugin.folders", { folders: [...m.pluginFolders, v] }); if (r.ok) { await jm("plugin.scan"); openSettings(); } };

  modal(h("h2", { text: "Settings" }),
    h("div", { class: "section-title", text: "Devices" }),
    field("Apps play into", "A virtual device nobody listens to directly (like VB-CABLE Input). Apps play into it, and the mixer picks each one up. " + (st.sink === "notDefault" ? "It isn't the Windows default yet." : ""), h("div", { class: "row" }, sink, h("button", { class: "btn", onclick: () => jm("sink.makeDefault").then((r) => r.ok && toast("It's the Windows default now.")) }, "Make default"))),
    field("Monitor (what you hear)", "Your headphones or speakers.", mon),
    field("Stream (what others hear)", "A second virtual device. In OBS, Discord or Zoom, pick its recording side as the microphone to send them the Stream mix.", str),
    h("div", { class: "section-title", text: "Audio" }),
    field("Latency", "Low is snappiest. Pick Safe if you hear crackles.", lat),
    toggleRow("Clip guard", "Gently limits both mixes so loud moments never distort.", m.clipGuard, (v) => jm("settings", { clipGuard: v })),
    h("div", { class: "section-title", text: "App" }),
    toggleRow("Start with Windows", "Opens in the tray when you sign in.", st.autostart, (v) => jm("autostart", { on: v })),
    h("div", { class: "section-title", text: "Plugin folders" }),
    h("p", { class: "note", text: "The standard VST3 folder is always included. Only add folders you trust: plugins are programs." }),
    folders,
    h("div", { class: "row", style: { marginTop: "8px" } }, folderIn, h("button", { class: "btn", onclick: addFolder }, icon("plus"), "Add")),
    h("div", { class: "row spread", style: { marginTop: "18px" } }, h("span", { class: "note", text: "Jimmy Mixer " + S.version }), h("div", { class: "row" }, h("button", { class: "btn", onclick: () => { closeModal(); setupShown = true; openSetup(0); } }, "Run setup again"), h("button", { class: "btn primary", onclick: closeModal }, "Done"))));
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
function menu(e, items) {
  e.stopPropagation();
  closeMenu();
  const m = h("div", { class: "menu", role: "menu" });
  for (const it of items) {
    if (!it) { if (m.lastChild && m.lastChild.tagName !== "HR") m.append(h("hr")); continue; }
    const [ic, label, fn, cls] = it;
    if (!fn) continue;
    m.append(h("button", { class: cls || "", role: "menuitem", onclick: () => { closeMenu(); fn(); } }, icon(ic), label));
  }
  if (m.lastChild && m.lastChild.tagName === "HR") m.lastChild.remove();
  document.body.append(m);
  const r = m.getBoundingClientRect();
  m.style.left = Math.min(e.clientX, innerWidth - r.width - 8) + "px";
  m.style.top = Math.min(e.clientY + 6, innerHeight - r.height - 8) + "px";
  openMenuEl = m;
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
  const cap = [{ id: "{0.0.1.00000000}.{mic}", name: "Microphone (Shure MV7)", default: true }, { id: "{0.0.1.00000000}.{cab}", name: "CABLE Output (VB-Audio)", default: false }];
  const ren = [{ id: "{0.0.0.00000000}.{hp}", name: "Headphones (USB Audio)", default: false }, { id: "{0.0.0.00000000}.{cab}", name: "CABLE Input (VB-Audio)", default: true }, { id: "{0.0.0.00000000}.{cab2}", name: "CABLE-A Input (VB-Audio)", default: false }];
  const lvl = (db = 0, mute = false) => ({ db, mute });
  const ch = (id, name, kind, color, icon_, extra = {}) => ({ id, name, kind, device: "", color, icon: icon_, trim: 0, apps: [], monitor: lvl(), stream: lvl(), plugins: [], status: "ok", ...extra });
  const model = {
    sink: ren[1].id, monitorDevice: ren[0].id, streamDevice: ren[2].id, monitor: lvl(), stream: lvl(), clipGuard: true, latency: 1, activePreset: "p-1", setupDone: true, pluginFolders: [],
    channels: [
      ch("mic", "Mic", "input", "#ff5c7a", "mic", { device: cap[0].id, monitor: lvl(0, true), plugins: [{ uid: "fx-1", pluginId: "a", name: "RNNoise", bypass: false, mono: true }, { uid: "fx-2", pluginId: "b", name: "TDR Nova", bypass: false, latencyMs: 0 }] }),
      ch("system", "System", "system", "#7c5cff", "system", { monitor: lvl(-6), stream: lvl(-12) }),
      ch("music", "Music", "apps", "#2ec4b6", "music", { apps: ["spotify.exe"], monitor: lvl(-8), stream: lvl(-18) }),
      ch("game", "Game", "apps", "#ffb020", "game", { apps: ["cs2.exe"], stream: lvl(-4) }),
      ch("chat", "Chat", "apps", "#4d9fff", "chat", { apps: ["discord.exe"], stream: lvl(0, true) }),
      ch("browser", "Browser", "apps", "#e05cff", "browser", { apps: ["brave.exe"], monitor: lvl(-3) }),
    ],
  };
  const st = {
    model, devices: { capture: cap, render: ren },
    apps: [{ exe: "spotify.exe", name: "Spotify", channel: "music", active: true }, { exe: "discord.exe", name: "Discord", channel: "chat", active: true }, { exe: "brave.exe", name: "Brave", channel: "browser", active: false }, { exe: "obs64.exe", name: "OBS", channel: "system", active: false }, { exe: "steamwebhelper.exe", name: "Steam", channel: "system", active: true }],
    presets: [{ id: "p-1", name: "Streaming" }, { id: "p-2", name: "Therapy" }, { id: "p-3", name: "Rap Vocals" }], presetModified: false,
    plugins: [{ id: "a", name: "RNNoise", vendor: "werman", category: "Fx" }, { id: "b", name: "TDR Nova", vendor: "Tokyo Dawn Labs", category: "Fx|EQ" }, { id: "c", name: "ReaComp", vendor: "Cockos", category: "Fx|Dynamics" }],
    scanning: false, scanProgress: "", status: { monitor: "ok", monitorDevice: ren[0].id, stream: "ok", sink: "ok", perApp: true, autostart: true }, version: "preview",
  };
  const emit = (e, d) => (listeners[e] || []).forEach((f) => f(d));
  const find = (id) => model.channels.find((c) => c.id === id);
  setInterval(() => {
    const out = {};
    for (const c of model.channels) {
      const base = c.kind === "input" ? 0.5 : st.apps.some((a) => a.channel === c.id && a.active) ? 0.35 : 0;
      const v = base * (0.4 + Math.random() * 0.6);
      out[c.id] = [v, c.monitor.mute ? 0 : v * Math.pow(10, c.monitor.db / 20), c.stream.mute ? 0 : v * Math.pow(10, c.stream.db / 20)];
    }
    emit("meters", { ch: out, master: [0.4 + Math.random() * 0.2, 0.5 + Math.random() * 0.2] });
  }, 50);
  return {
    on(e, f) { (listeners[e] = listeners[e] || []).push(f); if (e === "state") setTimeout(() => f(st), 0); },
    async call(r) {
      const c = find(r.id), mix = r.mix;
      switch (r.cmd) {
        case "state": return { ok: true, ...st };
        case "channel.level": for (const m of mix === "both" ? ["monitor", "stream"] : [mix]) c[m].db = r.db; st.presetModified = true; break;
        case "channel.mute": for (const m of mix === "both" ? ["monitor", "stream"] : [mix]) c[m].mute = r.mute ?? !c[m].mute; break;
        case "master.level": model[mix].db = r.db; break;
        case "master.mute": model[mix].mute = !model[mix].mute; break;
        case "app.assign": { const a = st.apps.find((x) => x.exe === r.exe); if (a) a.channel = r.channel; break; }
        case "plugin.bypass": for (const ch2 of model.channels) for (const p of ch2.plugins) if (p.uid === r.uid) p.bypass = !p.bypass; break;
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

$("presets").before(document.querySelector(".brand"));
document.querySelector(".logo").append(icon("bars"));
call({ cmd: "meters", on: !document.hidden });
refresh();
