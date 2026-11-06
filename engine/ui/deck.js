// Deck page: Jimmy Mixer's own deck software. Set up keys and dials, use the on-screen deck as a dashboard,
// and pick which decks Jimmy Mixer runs. The engine draws every key; this page shows those pictures.
// Rule for this file: text from the engine is only ever set with textContent, never parsed as HTML.
import { ICON_PATHS } from "./icons.js";
import { camLabel, obsbotFamily, AI_MODES, TRACK_STYLES, FRAMING } from "./studio.js";

const SVGNS = "http://www.w3.org/2000/svg";

// ---------------------------------------------------------------------------------------------- catalog
const ACTIONS = [
  { group: "Mixer", items: [["mute", "Mute", "muted"], ["vol", "Volume", "speaker"], ["setvol", "Set volume", "sliders"], ["fx", "Effects on/off", "fx"],
    ["voice", "Voice FX", "masks"], ["preset", "Preset", "save"], ["switch", "Headphones / speakers", "headphones"], ["outdev", "Windows output", "output"]] },
  { group: "Sound", items: [["sound", "Play sound", "music"], ["soundstop", "Stop sounds", "stop"]] },
  { group: "Studio", items: [["light", "Light", "bulb"], ["cam", "Camera", "camera"], ["obs", "OBS", "record"]] },
  { group: "Computer", items: [["hotkey", "Hotkey", "keyboard"], ["macro", "Macro", "command"], ["text", "Type text", "text"], ["open", "Open", "rocket"],
    ["close", "Close app", "x"], ["media", "Media", "playpause"], ["http", "Web request", "bolt"], ["power", "Lock / screens off", "lock"]] },
  { group: "Show", items: [["clock", "Clock", "clock"], ["stat", "CPU / RAM", "cpu"], ["counter", "Counter", "hash"], ["stopwatch", "Stopwatch", "stopwatch"], ["timer", "Timer", "hourglass"]] },
  { group: "Pages", items: [["page", "Change page", "next"], ["folder", "Folder", "folder"], ["layout", "Switch layout", "layers"]] },
  { group: "More", items: [["multi", "Multi-action", "multi"], ["switch2", "Two-state", "repeat"], ["random", "Random", "sparkles"], ["bright", "Deck brightness", "sun"], ["sleep", "Deck sleep", "moon"]] },
];
const ACTION = Object.fromEntries(ACTIONS.flatMap((g) => g.items.map(([id, name, ic]) => [id, { name, ic }])));
const DIAL_TURN = ["vol", "bright", "page", "light", "cam"];
const CAM_DO = [["look", "Apply a look"], ["pos", "Go to a position"], ["home", "Home (centre, zoom out)"], ["zoomin", "Zoom in"], ["zoomout", "Zoom out"],
  ["left", "Pan left"], ["right", "Pan right"], ["up", "Tilt up"], ["down", "Tilt down"], ["af", "Autofocus on / off"], ["ae", "Auto exposure on / off"]];
const LIGHT_DO = [["toggle", "Turn on / off"], ["on", "Turn on"], ["off", "Turn off"], ["up", "Brighter"], ["down", "Dimmer"], ["warmer", "Warmer"], ["cooler", "Cooler"], ["set", "Set a look"]];
const OBS_DO = [["scene", "Switch scene"], ["record", "Record"], ["recpause", "Pause recording"], ["stream", "Stream"], ["vcam", "Virtual camera"], ["replay", "Replay buffer"],
  ["replaysave", "Save replay"], ["mute", "Mute a source"], ["source", "Show / hide a source"]];
const OBS_ICON = { scene: "screen", record: "record", recpause: "pause", stream: "broadcast", vcam: "camera", replay: "repeat", replaysave: "save", mute: "mic", source: "eye" };
// What can go inside a multi-action, a random key, a two-state key or a long press (matches the engine's stepOk).
const STEP_TYPES = ["mute", "vol", "setvol", "fx", "voice", "preset", "switch", "outdev", "sound", "soundstop", "light", "cam", "obs", "hotkey", "macro", "text", "open", "close", "media", "http", "power", "bright", "sleep"];
const SUB_TYPES = STEP_TYPES.concat(["multi"]);
const MEDIA = [["playpause", "Play / pause"], ["next", "Next track"], ["previous", "Previous track"], ["stop", "Stop"], ["volup", "Volume up"], ["voldown", "Volume down"], ["mute", "Mute"]];
const MEDIA_ICON = { playpause: "playpause", next: "skipf", previous: "skipb", stop: "stop", volup: "speaker", voldown: "vol2", mute: "muted" };
const COLORS = ["", "#2dd4bf", "#8b5cf6", "#3b82f6", "#ef4444", "#f59e0b", "#22c55e", "#ec4899", "#94a3b8"];
const TITLE_COLORS = ["", "#ffffff", "#0e1525", "#2dd4bf", "#a78bfa", "#fbbf24", "#f87171"];
const DECK_ICONS = Object.keys(ICON_PATHS).filter((n) => !["x", "dots", "grip", "chev", "chevl", "chevr", "up", "down", "plus", "check", "trash", "edit", "copy", "paste", "search", "move", "pin", "link"].includes(n));
const SLEEP = [[0, "Never"], [5, "5 min"], [10, "10 min"], [15, "15 min"], [30, "30 min"], [60, "1 hour"], [120, "2 hours"]];
const MACRO_BITS = [["Enter", "{{enter}}"], ["Tab", "{{tab}}"], ["Wait", "{{pause:500}}"], ["Copy", "{{ctrl}{c}}"], ["Paste", "{{ctrl}{v}}"], ["Win+R", "{{win}{r}}"]];

// Codes from KeyboardEvent.code -> the names the engine understands.
const CODE_NAMES = { Space: "Space", Enter: "Enter", Tab: "Tab", Escape: "Esc", Backspace: "Backspace", Delete: "Delete", Insert: "Insert", Home: "Home", End: "End",
  PageUp: "PageUp", PageDown: "PageDown", ArrowUp: "Up", ArrowDown: "Down", ArrowLeft: "Left", ArrowRight: "Right", PrintScreen: "PrintScreen", Pause: "Pause",
  ScrollLock: "ScrollLock", NumLock: "NumLock", CapsLock: "CapsLock", ContextMenu: "Menu", Minus: "-", Equal: "=", BracketLeft: "[", BracketRight: "]",
  Backslash: "\\", Semicolon: ";", Quote: "'", Comma: ",", Period: ".", Slash: "/", Backquote: "`", NumpadAdd: "NumpadAdd", NumpadSubtract: "NumpadSubtract",
  NumpadMultiply: "NumpadMultiply", NumpadDivide: "NumpadDivide", NumpadDecimal: "NumpadDecimal" };
function keyFromEvent(e) {
  if (/^Key[A-Z]$/.test(e.code)) return e.code.slice(3);
  if (/^Digit\d$/.test(e.code)) return e.code.slice(5);
  if (/^Numpad\d$/.test(e.code)) return e.code;
  if (/^F([1-9]|1\d|2[0-4])$/.test(e.code)) return e.code;
  return CODE_NAMES[e.code] || "";
}

// ---------------------------------------------------------------------------------------------- icon pack
// Tabler icons (MIT), loaded the first time they're needed: "t:name" outline, "tf:name" filled.
let PACK = null, packWait = null;
function loadPack() {
  if (!packWait) packWait = import("./iconpack.js").then((m) => (PACK = m.default)).catch(() => { packWait = null; return null; });
  return packWait;
}
const isPackIcon = (n) => /^tf?:/.test(n || "");
function packSvg(name) {
  const filled = name.startsWith("tf:");
  const s = document.createElementNS(SVGNS, "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.setAttribute("class", "i" + (filled ? " fill" : ""));
  s.setAttribute("aria-hidden", "true");
  const put = () => {
    for (const d of (PACK && PACK[filled ? "f" : "o"][name.slice(filled ? 3 : 2)]) || []) {
      const p = document.createElementNS(SVGNS, "path");
      p.setAttribute("d", d);
      s.append(p);
    }
  };
  if (PACK) put(); else loadPack().then(put);
  return s;
}

export function deckPage(ui) {
  const { h, icon, button, iconButton, dropdown, fswitch, textInput, toast, menu, modal, closeModal, actions, call, jm, pref, askName, confirmBox } = ui;
  let D = null;                       // the engine's deck view
  let prof = pref.get("deckProfile", "");
  let pageId = "";
  let trail = [];                     // folders opened on screen (for the breadcrumb)
  let sel = null;                     // { kind: "key" | "dial", index }
  let mode = pref.get("deckMode", "edit"); // edit | use
  let imgs = {};                      // "k3" / "d0" -> data URI for the page on screen
  let box = null, watchSig = "";
  // The page is built once and then updated in place. The editor is only rebuilt when you pick another key,
  // so typing in it is never interrupted by the deck updates that keep arriving.
  let root = null, barEl = null, faceBox = null, editBox = null, editorFor = "";
  let choosing = false;               // the action picker is open in the editor
  let draft = null;                   // the key being edited (saved on every change)
  let held = new Set();               // on-screen keys held down (use mode)
  let pickTarget = null, soundTarget = null;
  let editing = null;                 // { prof, page, sel, draft }: the key the editor shows (delayed saves go here, even after you pick another key)

  const anyIcon = (n) => (isPackIcon(n) ? packSvg(n) : icon(n));
  const profiles = () => (D && D.profiles) || [];
  const profile = () => profiles().find((p) => p.id === prof) || profiles()[0] || null;
  const modelOf = (p) => (D && p ? D.models.find((m) => m.id === p.model) : null);
  const pageOf = (p, id) => (p ? p.pages.find((x) => x.id === id) || p.pages[0] : null);
  const rootPages = (p) => (p ? p.pages.filter((x) => !x.parent) : []);
  const channels = () => ui.channels();
  const chName = (id) => (id === "__master" ? "Master" : (channels().find((c) => c.id === id) || {}).name || "");
  const editorKey = () => (sel ? `${prof}/${pageId}/${sel.kind}/${sel.index}` : "none");
  const keyNow = () => { const pg = pageOf(profile(), pageId); return sel && pg ? ((sel.kind === "dial" ? pg.dials : pg.keys) || {})[String(sel.index)] : null; };

  // ---------------------------------------------------------------------------------------- engine
  function setView(v) {
    if (!v || !v.models) return;
    D = v;
    const p = profile();
    if (p && p.id !== prof) { prof = p.id; pref.set("deckProfile", prof); }
    if (p && !p.pages.some((x) => x.id === pageId)) { pageId = p.pages[0].id; trail = []; }
    if (box && box.isConnected && ui.active()) draw(); // only while the Deck page is the one on screen
  }
  async function load() { const r = await call({ cmd: "deck.view" }); if (r && r.ok) setView(r); }
  function watch() {
    const p = profile();
    const sig = p ? p.id + "/" + pageId : "";
    if (!p || sig === watchSig) return;
    watchSig = sig;
    imgs = {};
    call({ cmd: "deck.watch", profile: p.id, page: pageId });
  }
  function onKeys(ev) {
    const p = profile();
    if (!p || ev.profile !== p.id || ev.page !== pageId) return;
    for (const [i, uri] of Object.entries(ev.keys || {})) imgs["k" + i] = uri;
    for (const [i, uri] of Object.entries(ev.dials || {})) imgs["d" + i] = uri;
    if (!faceBox) return;
    for (const el of faceBox.querySelectorAll("[data-img]")) {
      const uri = imgs[el.dataset.img];
      if (!uri) continue;
      let im = el.querySelector("img");
      if (!im) { im = h("img", { alt: "", draggable: "false" }); el.replaceChildren(im); el.classList.add("pic"); }
      if (im.getAttribute("src") !== uri) im.setAttribute("src", uri);
    }
  }
  const save = (value) => {
    const p = profile();
    if (!p || !sel) return Promise.resolve();
    return jm("deck.set", { profile: p.id, page: pageId, kind: sel.kind, index: sel.index, value });
  };

  // ---------------------------------------------------------------------------------------- describe (for keys without a picture yet)
  function describe(k, dial) {
    if (!k) return { title: "", ic: "", empty: true };
    const a = k.a || {};
    let title = "", ic = (ACTION[a.t] || {}).ic || "";
    if (["mute", "vol", "setvol", "fx"].includes(a.t)) title = chName(a.ch);
    if (a.t === "mute") { const c = channels().find((x) => x.id === a.ch); if (c && c.icon) ic = c.icon; }
    if (a.t === "preset") title = ((ui.presets().find((x) => x.id === a.id) || {}).name) || "";
    if (a.t === "voice") title = (ui.voices().find((v) => v.id === a.voice) || {}).name || "";
    if (a.t === "folder") title = (pageOf(profile(), a.page) || {}).name || "";
    if (a.t === "hotkey") title = a.keys || "";
    if (a.t === "media") ic = MEDIA_ICON[a.key] || ic;
    if (a.t === "page") ic = a.to === "prev" ? "prev" : "next";
    if (a.t === "sound" || a.t === "outdev") title = a.name || "";
    if (a.t === "close") title = (a.exe || "").replace(/\.exe$/, "");
    if (a.t === "layout") title = (profiles().find((x) => x.id === a.id) || {}).name || "";
    if (a.t === "power" && a.what === "screens") ic = "moon";
    if (a.t === "light") { const l = ((ui.lights() || {}).lights || []).find((x) => x.id === a.id); title = a.id === "all" || !l ? "Lights" : l.name; }
    if (a.t === "cam") {
      const c = (((ui.cams() || {}).cams) || []).find((x) => x.id === a.id) || { looks: [], positions: [] };
      title = a.do === "look" ? ((c.looks.find((l) => l.id === a.look) || {}).name || "") : a.do === "pos" ? ((c.positions.find((p) => p.id === a.pos) || {}).name || "")
        : a.do === "dial" ? camLabel(a.key) : (CAM_DO.find(([v]) => v === a.do) || [])[1] || "";
    }
    if (a.t === "obs") { ic = OBS_ICON[a.do] || "record"; title = a.do === "scene" ? a.scene : a.do === "mute" ? a.input : a.do === "source" ? a.source : (OBS_DO.find(([v]) => v === a.do) || [])[1] || ""; }
    if (dial && a.t === "vol") ic = ((channels().find((c) => c.id === a.ch) || {}).icon) || "speaker";
    return { title: k.title || title, ic: k.icon || ic, empty: !a.t && !k.title && !k.icon && !k.img };
  }
  function fallback(k, dial) {
    const d = describe(k, dial);
    return d.empty ? [] : [d.ic ? anyIcon(d.ic) : null, d.title ? h("span", { class: "dkt", text: d.title }) : null];
  }

  // ---------------------------------------------------------------------------------------- page
  function render(target) {
    box = target;
    root = null;
    if (!D) { box.replaceChildren(h("div", { class: "deck-loading" })); load(); return; }
    draw();
  }
  function draw() {
    const p = profile();
    if (!p) return drawEmpty();
    const m = modelOf(p);
    const page = pageOf(p, pageId);
    if (page && page.id !== pageId) pageId = page.id;
    watch();
    if (!root || root.parentNode !== box) {
      barEl = h("div", { class: "deck-bar" });
      faceBox = h("div", { class: "deck-stage" });
      editBox = h("aside", { class: "deck-edit", "aria-label": "Key settings" });
      root = h("div", { class: "deck" }, barEl, h("div", { class: "deck-main" }, faceBox, editBox));
      box.replaceChildren(root);
      editorFor = "";
    }
    const bar = toolbar(p, m, page);
    barEl.replaceWith(bar);
    barEl = bar;
    faceBox.className = "deck-stage" + (mode === "use" ? " use" : "");
    faceBox.replaceChildren(face(p, m, page));
    editBox.hidden = mode !== "edit";
    if (mode !== "edit") return;
    // A new folder gets its page from the engine: pick it up so the folder's settings show.
    if (draft && draft.a && draft.a.t === "folder" && !draft.a.page) {
      const k = keyNow();
      if (k && k.a && k.a.page) { draft.a.page = k.a.page; editorFor = ""; }
    }
    if (editorKey() !== editorFor) { if (sel) loadDraft(); drawEditor(); }
  }
  function drawEmpty() {
    root = null;
    const models = (D.models || []).filter((m) => m.keys > 0);
    box.replaceChildren(h("div", { class: "deck" },
      h("div", { class: "deck-bar" }, h("b", { class: "deck-h", text: "Deck" }), h("span", { class: "grow" }), importButton(), devicesButton()),
      h("div", { class: "deck-empty" }, icon("deck"), h("b", { text: "Which deck do you have?" }),
        h("div", { class: "deck-models" }, ...models.map((m) => h("button", { class: "deck-model", onclick: () => newProfile(m.id) },
          miniFace(m), h("span", { text: m.name })))))));
  }
  function miniFace(m) {
    const g = h("span", { class: "deck-mini", style: { "--cols": String(Math.max(1, m.cols)) } });
    for (let i = 0; i < Math.min(m.screenKeys, 32); i++) g.append(h("i", { class: i === m.wide ? "w" : "" }));
    return g;
  }
  async function newProfile(model) {
    const r = await jm("deck.profile.add", { model });
    if (r.ok) { prof = r.id; pref.set("deckProfile", prof); pageId = ""; sel = null; await load(); }
  }

  // ---------------------------------------------------------------------------------------- toolbar
  function toolbar(p, m, page) {
    const opts = profiles().map((x) => ({ value: x.id, text: x.name }));
    const layoutDd = dropdown(opts, p.id, (v) => { prof = v; pref.set("deckProfile", v); pageId = ""; trail = []; sel = null; watchSig = ""; draw(); }, { label: "Layout", cls: "deck-dd" });
    const tabList = h("div", { class: "deck-tablist", role: "tablist", "aria-label": "Pages" });
    const tabs = h("div", { class: "deck-tabs" }, tabList);
    const roots = rootPages(p);
    const curRoot = page.parent ? (trail[0] || roots[0].id) : page.id;
    for (const pg of roots) {
      const t = h("button", { class: "deck-tab" + (pg.id === curRoot ? " on" : "") + (pg.app ? " follows" : ""), role: "tab", "aria-selected": String(pg.id === curRoot),
        title: pg.app ? `${pg.name}: shows while ${pg.app} is in front` : pg.name,
        onclick: () => { pageId = pg.id; trail = []; sel = null; draw(); },
        ondblclick: () => askName("Rename page", "", pg.name, (name) => jm("deck.page.rename", { profile: p.id, page: pg.id, name })),
        oncontextmenu: (e) => { e.preventDefault(); pageMenu(e, p, pg); } }, pg.name, pg.app ? icon("app") : null);
      tabList.append(t);
    }
    tabs.append(iconButton("plus", "Add page", async () => { const r = await jm("deck.page.add", { profile: p.id }); if (r.ok) { pageId = r.id; trail = []; sel = null; await load(); } }));
    const crumbs = page.parent ? h("div", { class: "deck-crumbs" },
      iconButton("back", "Back", () => { pageId = trail.pop() || curRoot; sel = null; draw(); }),
      h("span", { text: (pageOf(p, curRoot) || {}).name || "" }), icon("chevr"), h("b", { text: page.name })) : null;
    const seg = h("div", { class: "deck-seg", role: "group", "aria-label": "Mode" },
      ...[["edit", "Edit", "edit"], ["use", "Use", "pointer"]].map(([id, label, ic]) => h("button", { class: mode === id ? "on" : "", "aria-pressed": String(mode === id),
        onclick: () => { mode = id; pref.set("deckMode", id); sel = mode === "use" ? null : sel; editorFor = ""; draw(); } }, icon(ic), label)));
    return h("div", { class: "deck-bar" },
      layoutDd, iconButton("dots", "Layout options", (e) => profileMenu(e, p)), h("span", { class: "deck-sep" }),
      crumbs || tabs, h("span", { class: "grow" }), seg, devicesButton());
  }
  function pageMenu(e, p, pg) {
    const roots = rootPages(p);
    const i = roots.findIndex((x) => x.id === pg.id);
    menu(e, [
      ["edit", "Rename", () => askName("Rename page", "", pg.name, (name) => jm("deck.page.rename", { profile: p.id, page: pg.id, name }))],
      ["app", pg.app ? `Follows ${pg.app}` : "Follow an app", () => followApp(p, pg)],
      i > 0 ? ["chevl", "Move left", () => jm("deck.page.move", { profile: p.id, page: pg.id, index: p.pages.indexOf(roots[i - 1]) })] : null,
      i < roots.length - 1 ? ["chevr", "Move right", () => jm("deck.page.move", { profile: p.id, page: pg.id, index: p.pages.indexOf(roots[i + 1]) })] : null,
      null,
      roots.length > 1 ? ["trash", "Delete page", () => confirmBox(`Delete ${pg.name}?`, "", "Delete", () => jm("deck.page.remove", { profile: p.id, page: pg.id })), "danger"] : null,
    ]);
  }
  /** A page can follow an app: while that app is in front the deck shows this page, and goes back after. */
  function followApp(p, pg) {
    const send = async (app) => {
      app = String(app || "").trim().toLowerCase();
      if (app && !/\.exe$/.test(app)) app += ".exe";
      const r = await jm("deck.page.app", { profile: p.id, page: pg.id, app });
      if (r.ok) closeModal();
    };
    const input = textInput({ value: pg.app || "", label: "Program", placeholder: "obs64.exe", maxlength: 64, onenter: () => send(input.value) });
    modal(h("h2", { text: `Show ${pg.name} while an app is in front` }),
      h("div", { class: "de-row wide" }, h("label", { text: "Program" }), input),
      actions(pg.app ? button("Stop following", () => send("")) : null, button("Cancel", closeModal), button("Save", () => send(input.value), { appearance: "primary" })));
    setTimeout(() => input.focus(), 50);
  }
  function profileMenu(e, p) {
    const models = (D.models || []).filter((m) => m.keys > 0);
    menu(e, [
      ["edit", "Rename layout", () => askName("Rename layout", "", p.name, (name) => jm("deck.profile.rename", { profile: p.id, name }))],
      ["plus", "New layout", () => modal(h("h2", { text: "New layout" }),
        h("div", { class: "deck-models" }, ...models.map((m) => h("button", { class: "deck-model", onclick: () => { closeModal(); newProfile(m.id); } }, miniFace(m), h("span", { text: m.name })))),
        actions(button("Cancel", closeModal)))],
      ["file", "Import Stream Deck profile", openImport],
      null,
      profiles().length > 1 ? ["trash", "Delete layout", () => confirmBox(`Delete ${p.name}?`, "", "Delete", async () => { await jm("deck.profile.remove", { profile: p.id }); prof = ""; await load(); }), "danger"] : null,
    ]);
  }
  function devicesButton() {
    const on = D && D.enabled;
    const live = D ? D.devices.filter((d) => d.connected).length : 0;
    return h("button", { type: "button", class: "btn secondary deck-devbtn", onclick: openDevices, title: "Decks" },
      h("i", { class: "ddot" + (on && live ? " live" : on ? " on" : ""), slot: "start" }), on ? (live ? `${live} connected` : "Decks") : "Decks off");
  }
  function importButton() { return button("Import Stream Deck profile", openImport, { ic: "file" }); }

  // ---------------------------------------------------------------------------------------- import
  function openImport() {
    let model = "";
    const models = (D.models || []).filter((m) => m.keys > 0);
    const list = h("div", { class: "dimps" }, h("div", { class: "ddnone", text: "Looking for Stream Deck profiles..." }));
    const forDd = dropdown([{ value: "", text: "The deck it was made for" }, ...models.map((m) => ({ value: m.id, text: m.name }))], "", (v) => { model = v; }, { label: "For", cls: "wide" });
    modal(h("h2", { text: "Import a Stream Deck profile" }),
      h("div", { class: "de-row wide" }, h("label", { text: "For" }), forDd), list,
      actions(button("Choose a file", () => call({ cmd: "deck.import", model }), { ic: "file" }), button("Close", closeModal)));
    call({ cmd: "deck.import.list" }).then((r) => {
      const ps = (r && r.profiles) || [];
      if (!list.isConnected) return;
      list.replaceChildren(...(ps.length ? ps.map((x) => h("div", { class: "dimp" }, icon("deck"),
        h("div", { class: "ddn" }, h("b", { text: x.name }), h("small", { text: x.pages === 1 ? "1 page" : `${x.pages} pages` })),
        button("Import", async () => onImported(await call({ cmd: "deck.import", from: "installed", id: x.id, model })), { appearance: "primary" })))
        : [h("div", { class: "ddnone", text: "No Stream Deck profiles on this PC. Choose an exported .streamDeckProfile file instead." })]));
    });
  }
  function onImported(res) {
    if (!res) return;
    if (!res.ok) return toast(res.error || "That profile couldn't be read.", true);
    prof = res.id; pref.set("deckProfile", prof); pageId = ""; trail = []; sel = null; watchSig = "";
    load();
    const sk = res.skipped || [];
    modal(h("h2", { text: `Imported ${res.name}` }),
      h("p", { class: "lead", text: `${res.keys} key${res.keys === 1 ? "" : "s"} brought over.` }),
      sk.length ? h("div", { class: "dimp-skip" }, h("b", { text: "Left out" }), h("ul", {}, ...sk.slice(0, 40).map((s) => h("li", { text: s })))) : null,
      actions(button("Done", closeModal, { appearance: "primary" })));
  }

  // ---------------------------------------------------------------------------------------- devices
  function openDevices() {
    const draw = () => {
      const devs = D.devices || [];
      const sameModel = (d) => profiles().filter((p) => p.model === d.model).map((p) => ({ value: p.id, text: p.name }));
      const rows = devs.map((d) => h("div", { class: "ddev" + (d.on ? " on" : "") },
        h("input", { type: "checkbox", class: "cb", "aria-label": `Run ${d.name} with Jimmy Mixer`, checked: d.on ? "" : null, disabled: !D.enabled ? "" : null,
          onchange: (e) => jm("deck.device", { key: d.key, on: e.target.checked }).then(load).then(draw) }),
        h("div", { class: "ddn" }, h("b", { text: d.name }), h("small", { class: d.connected ? "ok" : d.error ? "bad" : "", text: d.connected ? "Connected" : d.error && d.on ? d.error : d.present ? (d.on ? "Connecting" : "Plugged in") : "Not plugged in" })),
        d.on && sameModel(d).length ? dropdown(sameModel(d), d.profile, (v) => jm("deck.device", { key: d.key, profile: v }), { label: "Layout", cls: "ddl" }) : h("span"),
        d.on ? dropdown(SLEEP.map(([v, t]) => ({ value: String(v), text: v ? `Sleep ${t}` : "No sleep" })), String(d.sleep || 0), (v) => jm("deck.device", { key: d.key, sleep: Number(v) }), { label: `${d.name}: sleep after`, cls: "ddl" }) : h("span"),
        d.connected ? h("input", { type: "range", min: "0", max: "100", step: "5", value: String(d.brightness), class: "dbright", "aria-label": `${d.name} brightness`, title: "Brightness",
          onchange: (e) => jm("deck.device", { key: d.key, brightness: Number(e.target.value) }) }) : h("span"),
        d.connected ? iconButton("hash", "Show key numbers", () => jm("deck.identify", { key: d.key })) : !d.present ? iconButton("trash", "Forget", () => jm("deck.forget", { key: d.key }).then(load).then(draw)) : h("span")));
      modal(h("h2", { text: "Decks" }),
        h("div", { class: "row-flex spread ddmaster" }, h("b", { text: "Run my decks with Jimmy Mixer" }),
          fswitch(D.enabled, async (v) => { await jm("deck.enable", { on: v }); await load(); draw(); }, "Run my decks with Jimmy Mixer")),
        D.enabled && D.elgatoRunning ? ui.msgBar("warning", "Elgato's Stream Deck app is open. Quit it so the two don't fight over your decks.") : null,
        D.enabled ? (rows.length ? h("div", { class: "ddevs" }, ...rows) : h("div", { class: "ddnone", text: "Looking for decks..." })) : null,
        actions(button("Done", closeModal, { appearance: "primary" })));
    };
    draw();
  }

  // ---------------------------------------------------------------------------------------- the deck face
  function face(p, m, page) {
    const folder = !!page.parent;
    const keys = page.keys || {}, dials = page.dials || {};
    const slab = h("div", { class: "deck-face", style: { "--cols": String(Math.max(1, m.cols)), "--ar": String(m.aspect || 1) } });
    const grid = h("div", { class: "dk-grid" });
    for (let i = 0; i < m.screenKeys; i++) {
      const locked = folder && i === 0;
      const k = keys[String(i)];
      const el = keyEl("key", i, locked ? { a: { t: "back" }, title: "Back", icon: "back" } : k, locked);
      if (i === m.wide) el.classList.add("wide");
      grid.append(el);
    }
    slab.append(grid);
    if (m.buttons) {
      const row = h("div", { class: "dk-buttons" });
      for (let i = m.screenKeys; i < m.keys; i++) row.append(keyEl("key", i, keys[String(i)], false, true));
      slab.append(row);
    }
    if (m.dials) {
      const row = h("div", { class: "dk-dials" + (m.strip ? " dk-strip" : ""), style: { "--n": String(m.dials) } });
      for (let i = 0; i < m.dials; i++) row.append(dialEl(i, dials[String(i)], m.strip));
      slab.append(row);
    }
    return slab;
  }
  function keyEl(kind, i, k, locked, small) {
    const id = kind === "key" ? "k" + i : "d" + i;
    const d = describe(k);
    const label = `${small ? "Button" : "Key"} ${i + 1}${d.title ? ": " + d.title : d.empty ? ", empty" : ""}`;
    const el = h("button", { class: "dk" + (small ? " small" : "") + (d.empty ? " empty" : "") + (sel && sel.kind === kind && sel.index === i ? " sel" : "") + (locked ? " locked" : ""),
      "data-img": small ? null : id, "aria-label": label, title: label });
    if (!small && imgs[id]) { el.classList.add("pic"); el.append(h("img", { src: imgs[id], alt: "", draggable: "false" })); }
    else el.append(...fallback(k).filter(Boolean));
    if (mode === "edit") {
      el.onclick = () => { if (locked) return; select(kind, i); };
      el.ondblclick = () => press(kind, i);
      if (!locked) {
        el.draggable = true;
        el.ondragstart = (e) => { e.dataTransfer.setData("text/x-jm-key", String(i)); el.classList.add("dragging"); };
        el.ondragend = () => el.classList.remove("dragging");
        el.ondragover = (e) => { if (e.dataTransfer.types.includes("text/x-jm-key") || e.dataTransfer.types.includes("text/x-jm-action")) { e.preventDefault(); el.classList.add("drop"); } };
        el.ondragleave = () => el.classList.remove("drop");
        el.ondrop = (e) => {
          e.preventDefault();
          el.classList.remove("drop");
          const act = e.dataTransfer.getData("text/x-jm-action");
          if (act) { select(kind, i); draft.a = defaults(act); choosing = false; commit(); drawEditor(); return; }
          const from = Number(e.dataTransfer.getData("text/x-jm-key"));
          if (Number.isFinite(from) && from !== i) jm("deck.swap", { profile: prof, page: pageId, kind: "key", a: from, b: i }).then(() => { if (sel && sel.kind === "key") sel.index = i; });
        };
      }
    } else {
      el.onpointerdown = (e) => { e.preventDefault(); held.add(i); press(kind, i, true); };
      const up = () => { if (held.delete(i)) press(kind, i, false); };
      el.onpointerup = up;
      el.onpointerleave = up;
    }
    return el;
  }
  function dialEl(i, k, strip) {
    const d = describe(k, true);
    const seg = h("div", { class: "dseg", "data-img": strip ? "d" + i : null }, ...(strip && imgs["d" + i] ? [h("img", { src: imgs["d" + i], alt: "" })] : [h("span", { text: d.title || "" })]));
    if (strip && imgs["d" + i]) seg.classList.add("pic");
    const knob = h("button", { class: "dknob" + (sel && sel.kind === "dial" && sel.index === i ? " sel" : "") + (d.empty ? " empty" : ""), "aria-label": `Dial ${i + 1}${d.title ? ": " + d.title : ""}`, title: `Dial ${i + 1}` },
      d.ic ? anyIcon(d.ic) : null);
    const wrap = h("div", { class: "dial" }, seg, knob);
    if (mode === "edit") {
      wrap.onclick = () => select("dial", i);
    } else {
      knob.onpointerdown = (e) => { e.preventDefault(); call({ cmd: "deck.press", profile: prof, page: pageId, kind: "dial", index: i, down: true }); };
      knob.onpointerup = () => call({ cmd: "deck.press", profile: prof, page: pageId, kind: "dial", index: i, down: false });
      wrap.onwheel = (e) => { e.preventDefault(); call({ cmd: "deck.press", profile: prof, page: pageId, kind: "dial", index: i, turn: e.deltaY < 0 ? 1 : -1 }); };
    }
    return wrap;
  }
  async function press(kind, i, down) {
    const p = profile();
    const args = { cmd: "deck.press", profile: p.id, page: pageId, kind, index: i };
    let r;
    if (down === undefined) { r = await call({ ...args, down: true }); await call({ ...args, down: false }); }
    else r = await call({ ...args, down });
    if (r && r.ok && r.page && r.page !== pageId) { // a page or folder key: follow it on screen too
      const target = pageOf(p, r.page);
      if (target && target.parent) trail.push(pageId); else trail = [];
      pageId = r.page;
      sel = null;
      draw();
    }
  }
  function loadDraft() {
    draft = JSON.parse(JSON.stringify(keyNow() || {}));
    choosing = !draft.a;
    editing = { prof, page: pageId, sel: { ...sel }, draft };
  }
  function select(kind, i) {
    sel = { kind, index: i };
    loadDraft();
    for (const el of faceBox.querySelectorAll(".dk.sel, .dknob.sel")) el.classList.remove("sel");
    const el = kind === "dial" ? faceBox.querySelectorAll(".dknob")[i] : faceBox.querySelectorAll(".dk")[i];
    if (el) el.classList.add("sel");
    drawEditor();
  }

  // ---------------------------------------------------------------------------------------- editor
  function saveTo(ed) {
    const v = ed.draft && Object.keys(ed.draft).length ? ed.draft : null;
    return jm("deck.set", { profile: ed.prof, page: ed.page, kind: ed.sel.kind, index: ed.sel.index, value: v });
  }
  function commit() {
    if (!editing) return save(draft && Object.keys(draft).length ? draft : null);
    editing.draft = draft;
    return saveTo(editing);
  }
  /** A save that waits for typing to pause. It always saves the key it was typed into. */
  function typingSave(done, ms) {
    const ed = editing;
    let t = 0;
    const run = () => { clearTimeout(t); t = 0; if (ed && ed !== editing) saveTo(ed); else done(); };
    return { soon: () => { clearTimeout(t); t = setTimeout(run, ms); }, now: run };
  }
  function drawEditor() {
    if (!editBox) return;
    editorFor = editorKey();
    if (!sel) {
      // Like the Stream Deck app: the actions, searchable, ready to drag onto a key.
      const lib = catalog(() => toast("Drag it onto a key, or click a key first"));
      const q = textInput({ placeholder: "Search actions", label: "Search actions", oninput: (v) => {
        const t = String(v || "").trim().toLowerCase();
        for (const g of lib.querySelectorAll(".de-group")) {
          let any = false;
          for (const b of g.querySelectorAll(".de-tile")) { const hit = !t || b.textContent.toLowerCase().includes(t); b.hidden = !hit; any = any || hit; }
          g.hidden = !any;
        }
      } });
      editBox.replaceChildren(h("div", { class: "de-head" }, h("b", { text: "Actions" }), h("span", { class: "grow" })),
        h("div", { class: "de-body" }, h("div", { class: "de-libtop" }, q, h("small", { class: "de-hint", text: "Drag an action onto a key, or click a key to set it up." })), lib));
      return;
    }
    const dial = sel.kind === "dial";
    const name = dial ? `Dial ${sel.index + 1}` : `Key ${sel.index + 1}`;
    const head = h("div", { class: "de-head" }, h("b", { text: name }), h("span", { class: "grow" }),
      draft.a ? iconButton("play", "Try it", () => dial ? call({ cmd: "deck.press", profile: prof, page: pageId, kind: "dial", index: sel.index, turn: 1 }) : press("key", sel.index)) : null,
      iconButton("trash", "Clear", () => { draft = {}; choosing = true; commit(); drawEditor(); }, { disabled: !Object.keys(draft).length }));
    const body = h("div", { class: "de-body" });
    if (dial) {
      body.append(section("Turn", actionPicker(draft.a, DIAL_TURN, (a) => { draft.a = a; commit(); drawEditor(); }, { turn: true })));
      body.append(section("Press", actionPicker(draft.p, STEP_TYPES.concat(["page", "timer"]), (a) => { if (a) draft.p = a; else delete draft.p; commit(); drawEditor(); }, { none: "Default" })));
    } else if (choosing || !draft.a) {
      body.append(catalog((t) => { draft.a = defaults(t); choosing = false; commit(); drawEditor(); }));
      if (draft.a) body.append(h("div", { class: "row-flex" }, button("Cancel", () => { choosing = false; drawEditor(); }, { appearance: "subtle" })));
    } else {
      const info = ACTION[draft.a.t] || {};
      body.append(h("div", { class: "de-action" }, h("span", { class: "de-aic" }, icon(info.ic || "app")), h("b", { text: info.name || draft.a.t }), h("span", { class: "grow" }),
        button("Change", () => { choosing = true; drawEditor(); }, { appearance: "subtle" })));
      body.append(...fields(draft.a, () => commit(), () => drawEditor()));
      if (holdable(draft.a)) body.append(section("When held", actionPicker(draft.h, SUB_TYPES, (a) => { if (a) draft.h = a; else delete draft.h; commit(); drawEditor(); }, { none: "Nothing", label: "When held" })));
    }
    if (draft.a || dial) body.append(section("Look", ...looks(dial, "")));
    if (!dial && draft.a && draft.a.t === "switch2") body.append(section("Second look", ...looks(false, "2")));
    editBox.replaceChildren(head, body);
  }
  /** Keys that already use holding (hold-to-talk, counters...) don't get a long press. */
  function holdable(a) {
    if (!a || sel.kind !== "key") return false;
    if (["counter", "stopwatch", "folder", "page", "layout"].includes(a.t)) return false;
    return !a.hold && a.mode !== "hold";
  }
  function section(title, ...kids) { return h("section", { class: "de-sec" }, h("h4", { text: title }), ...kids); }
  function catalog(pick) {
    return h("div", { class: "de-cat" }, ...ACTIONS.map((g) => h("div", { class: "de-group" }, h("h4", { text: g.group }),
      h("div", { class: "de-tiles" }, ...g.items.map(([id, label, ic]) => h("button", { class: "de-tile", "data-action": id, draggable: "true", onclick: () => pick(id),
        ondragstart: (e) => { e.dataTransfer.setData("text/x-jm-action", id); e.dataTransfer.effectAllowed = "copy"; } }, icon(ic), h("span", { text: label })))))));
  }
  function actionPicker(a, types, onPick, { turn = false, none = "", label = "" } = {}) {
    const names = { vol: "Volume", bright: "Deck brightness", page: "Scroll pages", light: "Lights", cam: "Camera" };
    const opts = (none ? [{ value: "", text: turn ? "Nothing" : none }] : []).concat(types.map((t) => ({ value: t, text: turn ? names[t] : (ACTION[t] || {}).name })));
    const wrap = h("div", { class: "de-picker" });
    wrap.append(dropdown(opts, (a && a.t) || "", (v) => onPick(v ? defaults(v) : null), { label: label || (turn ? "When turned" : "When pressed"), cls: "wide" }));
    if (a && a.t) wrap.append(...fields(a, () => commit(), () => drawEditor(), turn));
    return wrap;
  }
  function defaults(t) {
    const mic = channels().find((c) => c.kind === "input") || channels()[0] || {};
    const first = channels()[0] || {};
    const out = (ui.outputs ? ui.outputs() : [])[0] || {};
    switch (t) {
      case "mute": return { t, ch: mic.id || "", mix: "all" };
      case "vol": return { t, ch: first.id || "", mix: "monitor", step: 2 };
      case "setvol": return { t, ch: first.id || "", mix: "monitor", db: 0 };
      case "fx": return { t, ch: mic.id || "" };
      case "voice": return { t, ch: mic.id || "", voice: "robot", hold: false };
      case "preset": return { t, id: (ui.presets()[0] || {}).id || "" };
      case "page": return { t, to: "next" };
      case "folder": return { t };
      case "hotkey": return { t, keys: "", hold: false };
      case "text": return { t, text: "", enter: false };
      case "open": return { t, target: "" };
      case "media": return { t, key: "playpause" };
      case "multi": return { t, steps: [] };
      case "random": return { t, steps: [] };
      case "timer": return { t, sec: 300 };
      case "bright": return { t, step: 10 };
      case "outdev": return { t, id: out.id || "", name: out.name || "" };
      case "sound": return { t, file: "", name: "", db: 0, mix: "both", mode: "play" };
      case "macro": return { t, script: "", enter: true, delay: 0 };
      case "close": return { t, exe: "" };
      case "http": return { t, method: "GET", url: "", body: "", type: "json" };
      case "power": return { t, what: "lock" };
      case "clock": return { t, fmt: "24", date: false };
      case "stat": return { t, what: "cpu" };
      case "counter": return { t, step: 1 };
      case "layout": return { t, id: (profiles().find((x) => x.id !== prof) || {}).id || "" };
      case "light": return { t, id: "all", do: "toggle", step: 10, kstep: 200, bri: 50, kelvin: 4500 };
      case "cam": {
        const c = (((ui.cams() || {}).cams) || []).find((x) => x.ticked && x.present) || { id: "", looks: [] };
        return { t, id: c.id, do: (c.looks || []).length ? "look" : "zoomin", look: ((c.looks || [])[0] || {}).id || "", pos: "", key: "zoom", step: 2 };
      }
      case "obs": { const o = ui.obs() || {}; return { t, do: "scene", scene: (o.scenes || [])[0] || "", input: "", source: "", mode: "toggle" }; }
      default: return { t };
    }
  }
  function row(label, control) { return h("div", { class: "de-row" }, h("label", { text: label }), control); }
  function note(text) { return h("p", { class: "de-note", text }); }
  function chanPick(a, done, inputsOnly) {
    const list = channels().filter((c) => !inputsOnly || c.kind === "input").map((c) => ({ value: c.id, text: c.name }));
    if (!inputsOnly) list.push({ value: "__master", text: "Master" });
    return row(inputsOnly ? "Mic" : "Channel", dropdown(list, a.ch, (v) => { a.ch = v; done(); }, { label: "Channel", cls: "wide" }));
  }
  function mixPick(a, done, withAll) {
    const list = (withAll ? [{ value: "all", text: "Every mix" }] : []).concat(ui.mixes().map((m) => ({ value: m.id, text: m.name })));
    return row("Mix", dropdown(list, a.mix, (v) => { a.mix = v; done(); }, { label: "Mix", cls: "wide" }));
  }
  function num(a, k, { min, max, step, label, suffix }, done) {
    const inp = h("input", { type: "number", class: "de-num", min: String(min), max: String(max), step: String(step), value: String(a[k] ?? 0), "aria-label": label,
      onchange: (e) => { const v = Math.min(max, Math.max(min, Number(e.target.value) || 0)); a[k] = v; e.target.value = String(v); done(); } });
    return row(label, h("div", { class: "de-numwrap" }, inp, suffix ? h("span", { text: suffix }) : null));
  }
  function textField(a, k, label, max, done, { multiline = false, placeholder = "", fix } = {}) {
    const el = multiline
      ? h("textarea", { class: "de-area", maxlength: String(max), rows: "3", "aria-label": label, placeholder })
      : h("input", { type: "text", class: "de-text", maxlength: String(max), "aria-label": label, placeholder });
    el.value = a[k] || "";
    const later = typingSave(done, 600);
    el.oninput = () => { a[k] = el.value; later.soon(); };
    el.onchange = () => { if (fix) el.value = fix(el.value); a[k] = el.value; later.now(); };
    return row(label, el);
  }
  /** Buttons that pick one of a few values. */
  function seg(value, opts, pick) {
    return h("div", { class: "deck-seg small", role: "group" }, ...opts.map(([v, label]) => h("button", { class: value === v ? "on" : "", "aria-pressed": String(value === v),
      onclick: (e) => { for (const b of e.currentTarget.parentNode.children) { b.classList.toggle("on", b === e.currentTarget); b.setAttribute("aria-pressed", String(b === e.currentTarget)); } pick(v); } }, label)));
  }
  function recordCombo(onCombo, onPartial) {
    // Listens for the next key combo. Returns a stop function.
    const onKey = (e) => {
      e.preventDefault();
      e.stopPropagation();
      const mods = [e.ctrlKey && "Ctrl", e.shiftKey && "Shift", e.altKey && "Alt", e.metaKey && "Win"].filter(Boolean);
      const k = keyFromEvent(e);
      if (!k) { onPartial(mods); return; }
      stop();
      onCombo(mods, k);
    };
    const stop = () => window.removeEventListener("keydown", onKey, true);
    window.addEventListener("keydown", onKey, true);
    return stop;
  }
  function hotkeyField(a, done) {
    const shown = h("span", { class: "de-combo", text: a.keys || "None" });
    const rec = h("button", { class: "de-rec", type: "button" }, icon("keyboard"), shown);
    let stop = null;
    const end = () => { if (stop) stop(); stop = null; rec.classList.remove("on"); };
    rec.onclick = () => {
      if (stop) return end();
      rec.classList.add("on");
      shown.textContent = "Press keys";
      stop = recordCombo((mods, k) => { a.keys = [...mods, k].join("+"); shown.textContent = a.keys; stop = null; rec.classList.remove("on"); done(); },
        (mods) => { shown.textContent = mods.join("+") + (mods.length ? "+..." : "Press keys"); });
    };
    return row("Keys", rec);
  }
  function macroField(a, done) {
    const ta = h("textarea", { class: "de-area de-mono", rows: "5", maxlength: "5000", "aria-label": "Macro", spellcheck: "false", placeholder: "{{ctrl}{c}}{{pause:200}}Hello{{enter}}" });
    ta.value = a.script || "";
    const later = typingSave(done, 600);
    ta.oninput = () => { a.script = ta.value; later.soon(); };
    ta.onchange = () => { a.script = ta.value; later.now(); };
    const insert = (tok) => {
      const s = ta.selectionStart ?? ta.value.length, e = ta.selectionEnd ?? s;
      ta.value = (ta.value.slice(0, s) + tok + ta.value.slice(e)).slice(0, 5000);
      ta.focus();
      ta.selectionStart = ta.selectionEnd = s + tok.length;
      a.script = ta.value;
      done();
    };
    const chip = (label, onclick) => h("button", { class: "de-chip", type: "button", onmousedown: (e) => e.preventDefault(), onclick }, label);
    const rec = chip("Record keys", () => {
      rec.classList.add("on");
      rec.textContent = "Press keys";
      recordCombo((mods, k) => { rec.classList.remove("on"); rec.textContent = "Record keys"; insert("{" + [...mods, k].map((x) => "{" + x.toLowerCase() + "}").join("") + "}"); },
        (mods) => { rec.textContent = mods.length ? mods.join("+") + "+..." : "Press keys"; });
    });
    return h("div", { class: "de-macro" }, ta, h("div", { class: "de-chips" }, ...MACRO_BITS.map(([l, tok]) => chip(l, () => insert(tok))), rec));
  }
  function soundMixes() {
    const extra = ui.mixes().filter((m) => m.id !== "monitor" && m.id !== "stream").map((m) => ({ value: m.id, text: m.name }));
    return [{ value: "both", text: "Me and stream" }, { value: "monitor", text: "Just me" }, { value: "stream", text: "Just stream" }, ...extra];
  }
  /** The settings for one action. `a` is changed in place; done() saves, redraw() redraws the editor. */
  function fields(a, done, redraw, turn) {
    const out = [];
    switch (a.t) {
      case "mute": out.push(chanPick(a, done), mixPick(a, done, true)); break;
      case "vol":
        out.push(chanPick(a, done), mixPick(a, done, true));
        if (turn) out.push(num(a, "step", { min: 0.5, max: 6, step: 0.5, label: "Per click", suffix: "dB" }, done));
        else {
          const by = { amt: Math.abs(a.step) };
          out.push(row("Direction", seg(a.step >= 0 ? "up" : "down", [["up", "Up"], ["down", "Down"]], (v) => { a.step = (v === "up" ? 1 : -1) * Math.abs(a.step); done(); })),
            num(by, "amt", { min: 0.5, max: 12, step: 0.5, label: "By", suffix: "dB" }, () => { a.step = (a.step < 0 ? -1 : 1) * by.amt; done(); }));
        }
        break;
      case "setvol": out.push(chanPick(a, done), mixPick(a, done, true), num(a, "db", { min: -60, max: 12, step: 0.5, label: "Level", suffix: "dB" }, done)); break;
      case "fx": out.push(chanPick(a, done, false)); break;
      case "voice":
        out.push(chanPick(a, done, true), row("Voice", dropdown(ui.voices().filter((v) => v.id !== "off").map((v) => ({ value: v.id, text: v.name })), a.voice, (v) => { a.voice = v; done(); }, { label: "Voice", cls: "wide" })),
          row("Works", seg(a.hold ? "hold" : "toggle", [["toggle", "On / off"], ["hold", "While held"]], (v) => { a.hold = v === "hold"; done(); redraw(); })));
        break;
      case "preset": out.push(row("Preset", dropdown(ui.presets().map((p) => ({ value: p.id, text: p.name })), a.id, (v) => { a.id = v; done(); }, { label: "Preset", cls: "wide", placeholder: "No presets yet" }))); break;
      case "page": {
        if (turn) break;
        const p = profile();
        const list = [{ value: "next", text: "Next page" }, { value: "prev", text: "Previous page" }, ...rootPages(p).map((x) => ({ value: x.id, text: x.name }))];
        out.push(row("Go to", dropdown(list, a.to, (v) => { a.to = v; done(); }, { label: "Go to", cls: "wide" })));
        break;
      }
      case "folder": {
        const p = profile(), f = pageOf(p, a.page);
        if (a.page && f && f.id === a.page) {
          out.push(row("Name", textInput({ value: f.name, label: "Folder name", maxlength: 40, onenter: (v) => v.trim() && jm("deck.page.rename", { profile: p.id, page: f.id, name: v.trim() }) })),
            h("div", { class: "row-flex" }, button("Open folder", () => { trail.push(pageId); pageId = f.id; sel = null; draw(); }, { ic: "folder" })));
        }
        break;
      }
      case "layout": {
        const list = profiles().filter((x) => x.id !== prof).map((x) => ({ value: x.id, text: x.name }));
        out.push(row("Layout", dropdown(list, a.id, (v) => { a.id = v; done(); }, { label: "Layout", cls: "wide", placeholder: "Make another layout first" })));
        break;
      }
      case "hotkey": out.push(hotkeyField(a, done), row("Works", seg(a.hold ? "hold" : "tap", [["tap", "Tap"], ["hold", "While held"]], (v) => { a.hold = v === "hold"; done(); redraw(); }))); break;
      case "macro":
        out.push(macroField(a, done),
          row("New line", fswitch(a.enter !== false, (v) => { a.enter = v; done(); }, "A new line presses Enter")),
          num(a, "delay", { min: 0, max: 500, step: 10, label: "Key gap", suffix: "ms" }, done));
        break;
      case "text": out.push(textField(a, "text", "Text", 500, done, { multiline: true }), row("Then Enter", fswitch(!!a.enter, (v) => { a.enter = v; done(); }, "Press Enter after"))); break;
      case "open": {
        const target = h("input", { type: "text", class: "de-text", placeholder: "https://, spotify:, notepad or pick a file", maxlength: "1000", "aria-label": "What it opens" });
        target.value = a.target || "";
        target.onchange = () => { a.target = target.value.trim(); done(); };
        out.push(row("Opens", h("div", { class: "de-open" }, target, iconButton("file", "Pick a file or app", () => { pickTarget = (path) => { a.target = path; target.value = path; done(); }; call({ cmd: "deck.pick" }); }))));
        break;
      }
      case "close": out.push(textField(a, "exe", "App", 64, done, { placeholder: "discord.exe", fix: (v) => { v = v.trim().toLowerCase(); return v && !/\.exe$/.test(v) ? v + ".exe" : v; } })); break;
      case "media": out.push(row("Key", dropdown(MEDIA.map(([v, t]) => ({ value: v, text: t })), a.key, (v) => { a.key = v; done(); }, { label: "Media key", cls: "wide" }))); break;
      case "http": {
        out.push(row("Method", seg(a.method || "GET", [["GET", "GET"], ["POST", "POST"], ["PUT", "PUT"]], (v) => { a.method = v; done(); redraw(); })),
          textField(a, "url", "Address", 2000, done, { placeholder: "https://...", fix: (v) => { v = v.trim(); if (v && !/^https?:\/\//i.test(v)) toast("Web requests need an http:// or https:// address.", true); return v; } }));
        if (a.method && a.method !== "GET")
          out.push(row("Sends", dropdown([{ value: "json", text: "JSON" }, { value: "form", text: "Form" }, { value: "text", text: "Text" }], a.type || "json", (v) => { a.type = v; done(); }, { label: "Body type", cls: "wide" })),
            textField(a, "body", "Body", 4000, done, { multiline: true }));
        break;
      }
      case "power": out.push(row("Does", seg(a.what || "lock", [["lock", "Lock PC"], ["screens", "Screens off"]], (v) => { a.what = v; done(); }))); break;
      case "light": out.push(...lightFields(a, done, redraw, turn)); break;
      case "obs": out.push(...obsFields(a, done, redraw)); break;
      case "cam": out.push(...camFields(a, done, redraw, turn)); break;
      case "outdev": {
        const outs = (ui.outputs ? ui.outputs() : []).map((d) => ({ value: d.id, text: d.name }));
        if (a.id && !outs.some((o) => o.value === a.id)) outs.push({ value: a.id, text: a.name || "Unplugged device" });
        out.push(row("Device", dropdown(outs, a.id, (v) => { a.id = v; a.name = (outs.find((o) => o.value === v) || {}).text || ""; done(); }, { label: "Output device", cls: "wide", placeholder: "No devices" })));
        break;
      }
      case "sound": {
        const shown = h("span", { class: "de-sname", text: a.file ? (a.name || "Sound") : "None yet" });
        out.push(row("Sound", h("div", { class: "de-open" }, shown, button(a.file ? "Change" : "Pick", () => {
          soundTarget = (d) => { a.file = d.file; a.name = d.name; done(); redraw(); };
          call({ cmd: "deck.sound" });
        }, { ic: "music" }))),
        row("Plays on", dropdown(soundMixes(), a.mix || "both", (v) => { a.mix = v; done(); }, { label: "Plays on", cls: "wide" })),
        num(a, "db", { min: -40, max: 12, step: 1, label: "Volume", suffix: "dB" }, done),
        row("Press", dropdown([{ value: "play", text: "Plays it" }, { value: "toggle", text: "Plays / stops it" }, { value: "hold", text: "Plays while held" }, { value: "loop", text: "Loops until pressed again" }],
          a.mode || "play", (v) => { a.mode = v; done(); redraw(); }, { label: "Press", cls: "wide" })));
        break;
      }
      case "clock": out.push(row("Clock", seg(a.fmt || "24", [["24", "24 hour"], ["12", "12 hour"]], (v) => { a.fmt = v; done(); })), row("Date", fswitch(!!a.date, (v) => { a.date = v; done(); }, "Show the date"))); break;
      case "stat": out.push(row("Shows", seg(a.what || "cpu", [["cpu", "CPU"], ["ram", "RAM"]], (v) => { a.what = v; done(); }))); break;
      case "counter": out.push(num(a, "step", { min: -100, max: 100, step: 1, label: "Count by" }, done), note("Hold the key to reset it.")); break;
      case "stopwatch": out.push(note("Press to start and stop. Hold to reset.")); break;
      case "timer": {
        const tm = { min: Math.floor(a.sec / 60), s: a.sec % 60 };
        const set = () => { a.sec = Math.max(1, tm.min * 60 + tm.s); done(); };
        out.push(num(tm, "min", { min: 0, max: 1440, step: 1, label: "Minutes" }, set), num(tm, "s", { min: 0, max: 59, step: 1, label: "Seconds" }, set));
        break;
      }
      case "bright": out.push(row("Direction", seg(a.step >= 0 ? "up" : "down", [["up", "Brighter"], ["down", "Dimmer"]], (v) => { a.step = (v === "up" ? 1 : -1) * Math.abs(a.step || 10); done(); }))); break;
      case "switch2":
        out.push(h("div", { class: "de-sub" }, h("h4", { text: "First press" }), actionPicker(a.a1, SUB_TYPES, (x) => { if (x) a.a1 = x; else delete a.a1; done(); redraw(); }, { none: "Nothing", label: "First press" })),
          h("div", { class: "de-sub" }, h("h4", { text: "Second press" }), actionPicker(a.a2, SUB_TYPES, (x) => { if (x) a.a2 = x; else delete a.a2; done(); redraw(); }, { none: "Nothing", label: "Second press" })));
        break;
      case "multi": out.push(stepsEditor(a, done, redraw, true)); break;
      case "random": out.push(stepsEditor(a, done, redraw, false)); break;
    }
    return out;
  }
  function lightFields(a, done, redraw, turn) {
    const lt = ui.lights();
    const list = [{ value: "all", text: "All lights" }, ...((lt && lt.lights) || []).filter((l) => l.ticked).map((l) => ({ value: l.id, text: l.name }))];
    const out = [];
    if (!lt || !lt.enabled) out.push(note("Switch on light control in Settings > Lights first."));
    out.push(row("Light", dropdown(list, a.id || "all", (v) => { a.id = v; done(); }, { label: "Light", cls: "wide" })));
    if (turn) {
      const temp = a.do === "temp";
      out.push(row("Turning", seg(temp ? "temp" : "bri", [["bri", "Brightness"], ["temp", "Warmth"]], (v) => { a.do = v; done(); redraw(); })),
        temp ? num(a, "kstep", { min: 50, max: 1000, step: 50, label: "Per click", suffix: "K" }, done) : num(a, "step", { min: 1, max: 50, step: 1, label: "Per click", suffix: "%" }, done));
      return out;
    }
    out.push(row("Does", dropdown(LIGHT_DO.map(([v, t]) => ({ value: v, text: t })), LIGHT_DO.some(([v]) => v === a.do) ? a.do : "toggle", (v) => { a.do = v; done(); redraw(); }, { label: "Does", cls: "wide" })));
    if (a.do === "up" || a.do === "down") out.push(num(a, "step", { min: 1, max: 50, step: 1, label: "By", suffix: "%" }, done));
    if (a.do === "warmer" || a.do === "cooler") out.push(num(a, "kstep", { min: 50, max: 1000, step: 50, label: "By", suffix: "K" }, done));
    if (a.do === "set") out.push(num(a, "bri", { min: 1, max: 100, step: 1, label: "Brightness", suffix: "%" }, done), num(a, "kelvin", { min: 2900, max: 7000, step: 50, label: "Warmth", suffix: "K" }, done));
    return out;
  }
  function camFields(a, done, redraw, turn) {
    const cm = ui.cams();
    const cams = ((cm && cm.cams) || []).filter((c) => c.ticked);
    const out = [];
    if (!cm || !cm.enabled || !cams.length) out.push(note("Switch on camera control and tick a camera in Settings > Cameras first."));
    const opts = cams.map((c) => ({ value: c.id, text: c.name }));
    if (a.id && !cams.some((c) => c.id === a.id)) opts.push({ value: a.id, text: "A camera that isn't set up now" });
    out.push(row("Camera", dropdown(opts, a.id || "", (v) => { a.id = v; done(); redraw(); }, { label: "Camera", cls: "wide", placeholder: "No cameras" })));
    const c = cams.find((x) => x.id === a.id) || { looks: [], positions: [], ctrls: [] };
    if (turn) {
      if (a.do !== "dial") { a.do = "dial"; done(); }
      const keys = c.ctrls.length ? c.ctrls.map((x) => x.key) : ["zoom", "pan", "tilt", "focus", "exposure", "brightness"];
      out.push(row("Turning", dropdown(keys.map((k) => ({ value: k, text: camLabel(k) })), a.key || "zoom", (v) => { a.key = v; done(); }, { label: "Setting", cls: "wide" })),
        num(a, "step", { min: 1, max: 20, step: 1, label: "Per click", suffix: "x" }, done));
      return out;
    }
    // OBSBOT extras (through OBSBOT Center) for OBSBOT cameras.
    const fam = obsbotFamily(c.name);
    const extra = fam === "tiny" ? [["track", "AI tracking on / off"], ["aimode", "AI tracking mode"], ["style", "Tracking style"], ["sleep", "Sleep / wake"]]
      : fam === "meet" ? [["framing", "Auto framing"], ["sleep", "Sleep / wake"]] : [];
    const all = CAM_DO.concat(extra);
    out.push(row("Does", dropdown(all.map(([v, t]) => ({ value: v, text: t })), all.some(([v]) => v === a.do) ? a.do : "look", (v) => { a.do = v; if (v === "aimode" && !(a.value > 0)) a.value = 1; if ((v === "style" || v === "framing") && a.value < 0) a.value = 1; done(); redraw(); }, { label: "Does", cls: "wide" })));
    if (extra.some(([v]) => v === a.do) && !((ui.cams() || {}).obsbot || {}).enabled) out.push(note("Switch on Use OBSBOT Center in Settings > Cameras for this."));
    const pickVal = (label, names) => row(label, dropdown(names.map((t, i) => ({ value: String(i), text: t })), String(Math.max(0, a.value)), (v) => { a.value = Number(v); done(); }, { label, cls: "wide" }));
    if (a.do === "aimode") out.push(pickVal("Mode", AI_MODES));
    if (a.do === "style") out.push(pickVal("Style", TRACK_STYLES));
    if (a.do === "framing") out.push(pickVal("Framing", FRAMING));
    if (a.do === "look") out.push(row("Look", dropdown(c.looks.map((l) => ({ value: l.id, text: l.name })), a.look || "", (v) => { a.look = v; done(); }, { label: "Look", cls: "wide", placeholder: "Save a look in Settings > Cameras" })));
    if (a.do === "pos") out.push(row("Position", dropdown(c.positions.map((p) => ({ value: p.id, text: p.name })), a.pos || "", (v) => { a.pos = v; done(); }, { label: "Position", cls: "wide", placeholder: "Save a position in Settings > Cameras" })));
    if (["zoomin", "zoomout", "left", "right", "up", "down"].includes(a.do)) out.push(num(a, "step", { min: 1, max: 20, step: 1, label: "Each press", suffix: "x" }, done));
    return out;
  }
  function obsFields(a, done, redraw) {
    const o = ui.obs();
    const out = [];
    if (!o || !o.connected) out.push(note("Connect OBS in Settings > OBS to pick your scenes and sources."));
    out.push(row("Does", dropdown(OBS_DO.map(([v, t]) => ({ value: v, text: t })), a.do || "scene", (v) => { a.do = v; done(); redraw(); }, { label: "OBS action", cls: "wide" })));
    // A name from OBS when it's connected, otherwise typed in (OBS checks it when the key is pressed).
    const pick = (label, list, key) => {
      if (o && o.connected) {
        const opts = list.map((n) => ({ value: n, text: n }));
        if (a[key] && !list.includes(a[key])) opts.push({ value: a[key], text: `${a[key]} (not in OBS now)` });
        return row(label, dropdown(opts, a[key] || "", (v) => { a[key] = v; done(); redraw(); }, { label, cls: "wide", placeholder: "Nothing in OBS yet" }));
      }
      return textField(a, key, label, 256, done);
    };
    if (a.do === "scene") out.push(pick("Scene", (o && o.scenes) || [], "scene"));
    if (a.do === "mute") out.push(pick("Source", ((o && o.inputs) || []).filter((i) => i.audio).map((i) => i.name), "input"));
    if (a.do === "source") {
      out.push(pick("Scene", (o && o.scenes) || [], "scene"));
      out.push(pick("Source", (((o && o.sources) || {})[a.scene] || []).map((x) => x.name), "source"));
    }
    if (["record", "stream", "vcam", "replay", "mute", "source"].includes(a.do)) {
      const labels = a.do === "source" ? [["toggle", "Show / hide"], ["on", "Show"], ["off", "Hide"]] : a.do === "mute" ? [["toggle", "Mute / unmute"], ["on", "Mute"], ["off", "Unmute"]] : [["toggle", "Start / stop"], ["on", "Start"], ["off", "Stop"]];
      out.push(row("Press", seg(a.mode || "toggle", labels, (v) => { a.mode = v; done(); })));
    }
    return out;
  }
  function onPicked(d) { if (pickTarget && d && d.path) { const f = pickTarget; pickTarget = null; f(d.path); } }
  function onSound(d) {
    if (!d) return;
    if (d.error) { soundTarget = null; return toast(d.error, true); }
    if (soundTarget && d.file) { const f = soundTarget; soundTarget = null; f(d); }
  }
  function stepsEditor(a, done, redraw, waits) {
    const list = h("ol", { class: "de-steps" });
    (a.steps || []).forEach((st, i) => {
      const info = ACTION[st.a.t] || {};
      list.append(h("li", { class: "de-step" },
        h("div", { class: "de-stephead" }, icon(info.ic || "app"), h("b", { text: info.name || st.a.t }), h("span", { class: "grow" }),
          i > 0 ? iconButton("up", "Move up", () => { a.steps.splice(i - 1, 0, a.steps.splice(i, 1)[0]); done(); redraw(); }) : null,
          iconButton("x", "Remove step", () => { a.steps.splice(i, 1); done(); redraw(); })),
        ...fields(st.a, done, redraw),
        waits ? num(st, "wait", { min: 0, max: 10000, step: 50, label: "Wait first", suffix: "ms" }, done) : null));
    });
    const add = dropdown(STEP_TYPES.map((t) => ({ value: t, text: ACTION[t].name })), "", (v) => {
      if (!v) return;
      a.steps = a.steps || [];
      if (a.steps.length >= 30) return toast("That's the most steps a key can do.", true);
      a.steps.push(waits ? { a: defaults(v), wait: a.steps.length ? 100 : 0 } : { a: defaults(v) });
      done();
      redraw();
    }, { label: waits ? "Add step" : "Add a choice", placeholder: waits ? "Add step" : "Add a choice", cls: "wide" });
    return h("div", { class: "de-multi" }, waits ? null : note("Each press does one of these, picked at random."), list, add);
  }
  /** Title, icon, colour and picture. sfx "2" is a two-state key's second look. */
  function looks(dial, sfx) {
    const K = (n) => n + sfx;
    const out = [];
    const title = h("input", { type: "text", class: "de-text", maxlength: "40", placeholder: sfx ? "Same as first" : describe(draft, dial).title || "Title", "aria-label": sfx ? "Second title" : "Title" });
    title.value = draft[K("title")] || "";
    const mine = draft; // the title belongs to this key, even if another key is picked before the save
    const later = typingSave(() => commit(), 500);
    const setTitle = () => { const v = title.value.trim(); if (v) mine[K("title")] = v; else delete mine[K("title")]; };
    title.oninput = () => { setTitle(); later.soon(); };
    title.onchange = () => { setTitle(); later.now(); };
    out.push(row("Title", title));
    const cur = draft[K("icon")] || (sfx ? "" : describe(draft, dial).ic);
    const icText = draft[K("icon")] ? (isPackIcon(draft[K("icon")]) ? draft[K("icon")].replace(/^tf?:/, "") : "Custom") : cur ? "" : "Pick";
    out.push(row("Icon", h("button", { class: "de-iconbtn", "aria-label": [sfx ? "Second icon" : "Icon", icText].filter(Boolean).join(": "), onclick: (e) => iconMenu(e, K("icon")) },
      cur ? anyIcon(cur) : h("span", { text: "Pick" }), draft[K("icon")] ? h("small", { text: icText }) : null)));
    out.push(row("Color", swatches(COLORS, draft[K("color")] || "", (c) => { if (c) draft[K("color")] = c; else delete draft[K("color")]; commit(); drawEditor(); }, "Color")));
    if (!dial) {
      const file = h("input", { type: "file", accept: "image/png,image/jpeg,image/gif,image/webp,image/bmp", class: "hidden", "aria-label": "Picture" });
      file.onchange = () => {
        const f = file.files && file.files[0];
        if (!f) return;
        if (f.size > 2.5 * 1024 * 1024) return toast("Pick a picture under 2.5 MB.", true);
        const rd = new FileReader();
        rd.onload = async () => { const r = await jm("deck.image", { data: String(rd.result) }); if (r.ok) { draft[K("img")] = r.id; commit(); drawEditor(); } };
        rd.readAsDataURL(f);
      };
      out.push(row("Picture", h("div", { class: "row-flex" }, file, button(draft[K("img")] ? "Change" : "Add", () => file.click(), { ic: "photo" }),
        draft[K("img")] ? button("Remove", () => { delete draft[K("img")]; commit(); drawEditor(); }, { appearance: "subtle" }) : null)));
    }
    if (!dial && !sfx) {
      out.push(row("Hide title", fswitch(!!draft.hide, (v) => { if (v) draft.hide = true; else delete draft.hide; commit(); drawEditor(); }, "Hide title")));
      if (!draft.hide) {
        const setOr = (k, v, def) => { if (v === def) delete draft[k]; else draft[k] = v; commit(); };
        out.push(row("Title at", seg(draft.tpos || "bottom", [["top", "Top"], ["middle", "Middle"], ["bottom", "Bottom"]], (v) => setOr("tpos", v, "bottom"))),
          row("Title size", seg(draft.tsize || "m", [["s", "Small"], ["m", "Normal"], ["l", "Large"]], (v) => setOr("tsize", v, "m"))),
          row("Title color", swatches(TITLE_COLORS, draft.tcolor || "", (c) => { if (c) draft.tcolor = c; else delete draft.tcolor; commit(); drawEditor(); }, "Title color")));
      }
    }
    return out;
  }
  function swatches(list, cur, pick, label) {
    return h("div", { class: "de-swatches", role: "radiogroup", "aria-label": label }, ...list.map((c) => h("button", { class: "de-sw" + (cur === c ? " on" : "") + (c ? "" : " auto"), role: "radio",
      "aria-checked": String(cur === c), "aria-label": c || "Automatic", title: c || "Automatic", style: c ? { "--c": c } : {}, onclick: () => pick(c) })));
  }

  // ---------------------------------------------------------------------------------------- icon picker
  // Jimmy Mixer's own icons, or any of the 6,000+ Tabler icons (outline or filled), searchable by name and tags.
  function iconMenu(e, field) {
    e.stopPropagation();
    let set = pref.get("deckIconSet", "jm"), q = "", cat = "", shown = 240, timer = 0;
    const grid = h("div", { class: "de-icongrid", role: "group", "aria-label": "Icons" });
    const more = button("Show more", () => { shown += 240; fill(); });
    const count = h("small", { class: "de-icount" });
    const catSlot = h("span", { class: "de-icat" });
    const search = textInput({ placeholder: "Search icons", label: "Search icons", oninput: (v) => { q = String(v || "").trim().toLowerCase(); shown = 240; clearTimeout(timer); timer = setTimeout(fill, 120); } });
    const choose = (v) => { if (v) draft[field] = v; else delete draft[field]; closeModal(); commit(); drawEditor(); };
    const names = () => {
      const words = q.split(/\s+/).filter(Boolean);
      if (set === "jm") return DECK_ICONS.filter((n) => words.every((w) => n.includes(w)));
      let list = Object.keys(PACK[set]);
      if (cat) list = list.filter((n) => PACK.c[n] === cat);
      if (!words.length) return list;
      // Icons whose name matches come first, then ones that only match by tag.
      const byName = [], byTag = [];
      for (const n of list) {
        if (words.every((w) => n.includes(w))) byName.push(n);
        else if (words.every((w) => (n + " " + (PACK.t[n] || "")).includes(w))) byTag.push(n);
      }
      return byName.concat(byTag);
    };
    function cats() {
      if (set === "jm" || !PACK) return catSlot.replaceChildren();
      const all = [...new Set(Object.values(PACK.c))].filter(Boolean).sort();
      catSlot.replaceChildren(dropdown([{ value: "", text: "All kinds" }, ...all.map((c) => ({ value: c, text: c }))], cat, (v) => { cat = v; shown = 240; fill(); }, { label: "Kind", cls: "de-icatdd" }));
    }
    function fill() {
      if (set !== "jm" && !PACK) {
        grid.replaceChildren(h("div", { class: "de-iload", text: "Loading icons..." }));
        loadPack().then((p) => { if (p) { cats(); fill(); } else grid.replaceChildren(h("div", { class: "de-iload", text: "The icon pack didn't load." })); });
        return;
      }
      const list = names();
      const prefix = set === "jm" ? "" : set === "o" ? "t:" : "tf:";
      grid.replaceChildren(h("button", { class: "auto" + (draft[field] ? "" : " on"), onclick: () => choose("") }, h("span", { text: "Auto" })),
        ...list.slice(0, shown).map((n) => { const full = prefix + n; return h("button", { title: n, "aria-label": n, class: draft[field] === full ? "on" : "", onclick: () => choose(full) }, anyIcon(full)); }));
      if (!list.length) grid.append(h("div", { class: "de-iload", text: "No icons match" }));
      more.hidden = list.length <= shown;
      count.textContent = `${list.length.toLocaleString()} icon${list.length === 1 ? "" : "s"}`;
    }
    const sets = seg(set, [["jm", "Jimmy"], ["o", "Outline"], ["f", "Filled"]], (v) => { set = v; pref.set("deckIconSet", v); cat = ""; shown = 240; cats(); fill(); });
    modal(h("h2", { text: field === "icon2" ? "Second icon" : "Icon" }), h("div", { class: "de-ihead" }, search, sets, catSlot), grid, h("div", { class: "row-flex spread" }, count, more));
    cats();
    fill();
    setTimeout(() => search.focus(), 50);
  }

  return { render, setView, onKeys, onPicked, onSound, onImported, refresh: () => { if (box && box.isConnected && D && ui.active()) draw(); } };
}


// ---------------------------------------------------------------------------------------------- preview mode
/** A stand-in for the engine's deck commands so the page works in a plain browser (layout tests, design). */
export function mockDeck(run, getState, emit) {
  const MODELS = [
    ["mk2", "Stream Deck MK.2", 5, 3, 0, 0, false, -1, 1], ["xl", "Stream Deck XL", 8, 4, 0, 0, false, -1, 1], ["plus", "Stream Deck +", 4, 2, 0, 4, true, -1, 1],
    ["plusxl", "Stream Deck + XL", 9, 4, 0, 6, true, -1, 1], ["mini", "Stream Deck Mini", 3, 2, 0, 0, false, -1, 1], ["neo", "Stream Deck Neo", 4, 2, 2, 0, false, -1, 1],
    ["studio", "Stream Deck Studio", 16, 2, 0, 2, false, -1, 0.78], ["pedal", "Stream Deck Pedal", 0, 0, 3, 0, false, -1, 1],
    ["d200", "Ulanzi D200", 5, 3, 2, 3, false, 13, 1], ["akp153", "Ajazz AKP153", 6, 3, 0, 0, false, -1, 1], ["akp03", "Ajazz AKP03", 3, 2, 3, 3, false, -1, 1],
    ["n1", "Mirabox N1", 3, 5, 2, 1, false, -1, 0.96],
  ].map(([id, name, cols, rows, buttons, dials, strip, wide, aspect]) => {
    const screenKeys = cols * rows - (wide >= 0 ? 1 : 0);
    return { id, name, cols, rows, buttons, dials, strip, wide, aspect, screenKeys, keys: screenKeys + buttons };
  });
  let n = 0;
  const id = (p) => p + (++n).toString(16) + Math.random().toString(16).slice(2, 6);
  const starter = (m) => {
    const keys = {}, dials = {};
    const chans = getState().model.channels;
    chans.slice(0, Math.max(0, m.screenKeys - 1)).forEach((c, i) => { keys[String(i)] = { a: { t: "mute", ch: c.id, mix: "all" } }; });
    if (m.screenKeys) keys[String(m.screenKeys - 1)] = { a: { t: "switch" } };
    chans.slice(0, m.dials).forEach((c, i) => { dials[String(i)] = { a: { t: "vol", ch: c.id, mix: "monitor", step: 1 }, p: { t: "mute", ch: c.id, mix: "all" } }; });
    return { id: id("pg"), name: "Main", parent: "", keys, dials };
  };
  const cfg = { enabled: false, elgatoRunning: false, devices: [
    { key: "plus:DEMO", model: "plus", name: "Stream Deck +", present: true, connected: false, on: false, profile: "", brightness: 70, sleep: 0 },
    { key: "mk2:DEMO", model: "mk2", name: "Stream Deck MK.2", present: true, connected: false, on: false, profile: "", brightness: 70, sleep: 0 }], profiles: [] };
  const view = () => {
    const v = { ok: true, ...JSON.parse(JSON.stringify(cfg)), models: MODELS };
    for (const d of v.devices) { const p = cfg.profiles.find((x) => x.id === d.profile); d.page = p ? p.pages[0].id : ""; }
    return v;
  };
  // Like the engine: every change sends the deck view again.
  const changed = (res) => { if (emit) setTimeout(() => emit("deck.view", view()), 0); return res; };
  const importDemo = (name) => {
    const p = addProfile("mk2");
    p.name = name;
    p.pages[0].keys = { 0: { a: { t: "hotkey", keys: "Win+Shift+S", hold: false }, title: "Snip" }, 1: { a: { t: "open", target: "https://twitch.tv" } }, 2: { a: { t: "media", key: "volup" } } };
    return { ok: true, id: p.id, name: p.name, keys: 3, skipped: ["Weather (com.someone.weather)", "Key 16: doesn't fit on this deck"] };
  };
  const prof = (pid) => cfg.profiles.find((p) => p.id === pid);
  const addProfile = (model) => {
    const m = MODELS.find((x) => x.id === model);
    const p = { id: id("pr"), name: m.name, model, pages: [starter(m)] };
    cfg.profiles.push(p);
    return p;
  };
  if (/[?&]deck\b/.test(location.search)) { addProfile("plus"); addProfile("mk2"); }
  // Like the engine: while deck control is on, the deck list is sent again after every scan.
  setInterval(() => { if (cfg.enabled && emit) emit("deck.view", view()); }, 2000);
  return function call(r) {
    const p = prof(r.profile);
    const pg = p && p.pages.find((x) => x.id === r.page);
    switch (r.cmd) {
      case "deck.view": return view();
      case "deck.enable": cfg.enabled = !!r.on; if (!r.on) cfg.devices.forEach((d) => (d.connected = false)); return changed({ ok: true });
      case "deck.device": {
        const d = cfg.devices.find((x) => x.key === r.key);
        if (!d) return { ok: false, error: "Unknown deck" };
        if ("on" in r) { d.on = !!r.on; d.connected = d.on && cfg.enabled; if (d.on && !d.profile) d.profile = (cfg.profiles.find((x) => x.model === d.model) || addProfile(d.model)).id; }
        if ("profile" in r) d.profile = r.profile;
        if ("brightness" in r) d.brightness = r.brightness;
        if ("sleep" in r) d.sleep = r.sleep;
        return changed({ ok: true });
      }
      case "deck.profile.add": return changed({ ok: true, id: addProfile(r.model).id });
      case "deck.profile.rename": p.name = r.name; return changed({ ok: true });
      case "deck.profile.remove": cfg.profiles = cfg.profiles.filter((x) => x !== p); return changed({ ok: true });
      case "deck.page.add": { const x = { id: id("pg"), name: r.parent ? "Folder" : "Page " + (p.pages.length + 1), parent: r.parent || "", keys: {}, dials: {} }; p.pages.push(x); return changed({ ok: true, id: x.id }); }
      case "deck.page.rename": pg.name = r.name; return changed({ ok: true });
      case "deck.page.remove": p.pages = p.pages.filter((x) => x !== pg && x.parent !== pg.id); return changed({ ok: true });
      case "deck.page.move": { const i = p.pages.indexOf(pg); p.pages.splice(i, 1); p.pages.splice(r.index, 0, pg); return changed({ ok: true }); }
      case "deck.page.app": {
        const app = String(r.app || "").toLowerCase();
        if (app && !/^[a-z0-9_.-]+\.exe$/.test(app)) return { ok: false, error: "Type the app's .exe name, like obs64.exe" };
        pg.app = app;
        return changed({ ok: true });
      }
      case "deck.import.list": return { ok: true, profiles: [{ id: "ProfilesV3/0F1E2D3C-DEMO.sdProfile", name: "Streaming", pages: 2 }] };
      case "deck.import":
        if (r.from === "installed") return changed(importDemo("Streaming"));
        setTimeout(() => emit && emit("deck.imported", changed(importDemo("From a file"))), 50);
        return { ok: true };
      case "deck.sound": setTimeout(() => emit && emit("deck.sound", { file: "0123456789abcdef.wav", name: "Airhorn", error: "" }), 50); return { ok: true };
      case "deck.set": {
        const bag = r.kind === "dial" ? (pg.dials = pg.dials || {}) : (pg.keys = pg.keys || {});
        const v = r.value ? JSON.parse(JSON.stringify(r.value)) : null;
        if (v && v.a && v.a.t === "folder" && !p.pages.some((x) => x.id === v.a.page)) { const f = { id: id("pg"), name: v.title || "Folder", parent: pg.id, keys: {}, dials: {} }; p.pages.push(f); v.a.page = f.id; }
        if (v) bag[String(r.index)] = v; else delete bag[String(r.index)];
        return changed({ ok: true });
      }
      case "deck.swap": { const bag = pg.keys; const a = bag[r.a], b = bag[r.b]; delete bag[r.a]; delete bag[r.b]; if (b) bag[r.a] = b; if (a) bag[r.b] = a; return changed({ ok: true }); }
      case "deck.press": {
        if (pg.parent && r.kind === "key" && r.index === 0) return { ok: true, page: r.down ? pg.parent : pg.id };
        const k = ((r.kind === "dial" ? pg.dials : pg.keys) || {})[String(r.index)];
        const a = k && (r.kind === "dial" && !("turn" in r) ? k.p : k.a);
        if (!a || (!r.down && !("turn" in r))) return { ok: true, page: pg.id };
        if (a.t === "mute") run({ cmd: a.ch === "__master" ? "master.mute" : "channel.mute", id: a.ch, mix: a.mix });
        if (a.t === "folder") return { ok: true, page: a.page };
        if (a.t === "page") { const roots = p.pages.filter((x) => !x.parent); const i = roots.indexOf(pg); const to = a.to === "next" ? roots[(i + 1) % roots.length] : a.to === "prev" ? roots[(i - 1 + roots.length) % roots.length] : p.pages.find((x) => x.id === a.to); return { ok: true, page: (to || pg).id }; }
        return { ok: true, page: pg.id };
      }
      case "deck.image": return { ok: false, error: "Pictures work in the app." };
      default: return { ok: true };
    }
  };
}
