// Deck page: Jimmy Mixer's own deck software. Set up keys and dials, use the on-screen deck as a dashboard,
// and pick which decks Jimmy Mixer runs. The engine draws every key; this page shows those pictures.
// Rule for this file: text from the engine is only ever set with textContent, never parsed as HTML.
import { ICON_PATHS } from "./icons.js";

// ---------------------------------------------------------------------------------------------- catalog
const ACTIONS = [
  { group: "Mixer", items: [["mute", "Mute", "muted"], ["vol", "Volume", "speaker"], ["setvol", "Set volume", "sliders"], ["fx", "Effects on/off", "fx"],
    ["voice", "Voice FX", "masks"], ["preset", "Preset", "save"], ["switch", "Headphones / speakers", "headphones"]] },
  { group: "Pages", items: [["page", "Change page", "next"], ["folder", "Folder", "folder"]] },
  { group: "Computer", items: [["hotkey", "Hotkey", "keyboard"], ["text", "Type text", "text"], ["open", "Open", "rocket"], ["media", "Media", "playpause"]] },
  { group: "More", items: [["multi", "Multi-action", "multi"], ["timer", "Timer", "stopwatch"], ["bright", "Deck brightness", "sun"]] },
];
const ACTION = Object.fromEntries(ACTIONS.flatMap((g) => g.items.map(([id, name, ic]) => [id, { name, ic }])));
const DIAL_TURN = ["vol", "bright", "page"];
const STEP_TYPES = ["mute", "vol", "setvol", "fx", "voice", "preset", "switch", "hotkey", "text", "open", "media", "bright"];
const MEDIA = [["playpause", "Play / pause"], ["next", "Next track"], ["previous", "Previous track"], ["stop", "Stop"], ["volup", "Volume up"], ["voldown", "Volume down"], ["mute", "Mute"]];
const MEDIA_ICON = { playpause: "playpause", next: "skipf", previous: "skipb", stop: "stop", volup: "speaker", voldown: "vol2", mute: "muted" };
const COLORS = ["", "#2dd4bf", "#8b5cf6", "#3b82f6", "#ef4444", "#f59e0b", "#22c55e", "#ec4899", "#94a3b8"];
const DECK_ICONS = Object.keys(ICON_PATHS).filter((n) => !["x", "dots", "grip", "chev", "chevl", "chevr", "up", "down", "plus", "check", "trash", "edit", "copy", "paste", "search", "move", "pin", "link"].includes(n));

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

export function deckPage(ui) {
  const { h, icon, button, iconButton, dropdown, fswitch, textInput, toast, menu, modal, closeModal, actions, call, jm, pref, askName, confirmBox } = ui;
  let D = null;                       // the engine's deck view
  let prof = pref.get("deckProfile", "");
  let pageId = "";
  let trail = [];                     // folders opened on screen (for the breadcrumb)
  let sel = null;                     // { kind: "key" | "dial", index }
  let mode = pref.get("deckMode", "edit"); // edit | use
  let imgs = {};                      // "k3" / "d0" -> data URI for the page on screen
  let box = null, faceBox = null, editBox = null, watchSig = "";
  let choosing = false;               // the action picker is open in the editor
  let draft = null;                   // the key being edited (saved on every change)
  let held = new Set();               // on-screen keys held down (use mode)

  const profiles = () => (D && D.profiles) || [];
  const profile = () => profiles().find((p) => p.id === prof) || profiles()[0] || null;
  const modelOf = (p) => (D && p ? D.models.find((m) => m.id === p.model) : null);
  const pageOf = (p, id) => (p ? p.pages.find((x) => x.id === id) || p.pages[0] : null);
  const rootPages = (p) => (p ? p.pages.filter((x) => !x.parent) : []);
  const channels = () => ui.channels();
  const chName = (id) => (id === "__master" ? "Master" : (channels().find((c) => c.id === id) || {}).name || "");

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
    if (dial && a.t === "vol") ic = ((channels().find((c) => c.id === a.ch) || {}).icon) || "speaker";
    return { title: k.title || title, ic: k.icon || ic, empty: !a.t && !k.title && !k.icon && !k.img };
  }
  function fallback(k, dial) {
    const d = describe(k, dial);
    return d.empty ? [] : [d.ic ? icon(d.ic) : null, d.title ? h("span", { class: "dkt", text: d.title }) : null];
  }

  // ---------------------------------------------------------------------------------------- page
  function render(target) {
    box = target;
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
    faceBox = h("div", { class: "deck-stage" + (mode === "use" ? " use" : "") }, face(p, m, page));
    if (!editBox || !editBox.isConnected || !sel) editBox = h("aside", { class: "deck-edit", "aria-label": "Key settings" });
    const layout = h("div", { class: "deck-main" }, faceBox, mode === "edit" ? editBox : null);
    box.replaceChildren(h("div", { class: "deck" }, toolbar(p, m, page), layout));
    if (mode === "edit") drawEditor();
  }
  function drawEmpty() {
    const models = (D.models || []).filter((m) => m.keys > 0);
    box.replaceChildren(h("div", { class: "deck" },
      h("div", { class: "deck-bar" }, h("b", { class: "deck-h", text: "Deck" }), h("span", { class: "grow" }), devicesButton()),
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
    const tabs = h("div", { class: "deck-tabs", role: "tablist", "aria-label": "Pages" });
    const roots = rootPages(p);
    const curRoot = page.parent ? (trail[0] || roots[0].id) : page.id;
    for (const pg of roots) {
      const t = h("button", { class: "deck-tab" + (pg.id === curRoot ? " on" : ""), role: "tab", "aria-selected": String(pg.id === curRoot), text: pg.name,
        onclick: () => { pageId = pg.id; trail = []; sel = null; draw(); },
        ondblclick: () => askName("Rename page", "", pg.name, (name) => jm("deck.page.rename", { profile: p.id, page: pg.id, name })),
        oncontextmenu: (e) => { e.preventDefault(); pageMenu(e, p, pg); } });
      tabs.append(t);
    }
    tabs.append(iconButton("plus", "Add page", async () => { const r = await jm("deck.page.add", { profile: p.id }); if (r.ok) { pageId = r.id; trail = []; sel = null; await load(); } }));
    const crumbs = page.parent ? h("div", { class: "deck-crumbs" },
      iconButton("back", "Back", () => { pageId = trail.pop() || curRoot; sel = null; draw(); }),
      h("span", { text: (pageOf(p, curRoot) || {}).name || "" }), icon("chevr"), h("b", { text: page.name })) : null;
    const seg = h("div", { class: "deck-seg", role: "group", "aria-label": "Mode" },
      ...[["edit", "Edit", "edit"], ["use", "Use", "pointer"]].map(([id, label, ic]) => h("button", { class: mode === id ? "on" : "", "aria-pressed": String(mode === id),
        onclick: () => { mode = id; pref.set("deckMode", id); sel = mode === "use" ? null : sel; draw(); } }, icon(ic), label)));
    return h("div", { class: "deck-bar" },
      layoutDd, iconButton("dots", "Layout options", (e) => profileMenu(e, p)), h("span", { class: "deck-sep" }),
      crumbs || tabs, h("span", { class: "grow" }), seg, devicesButton());
  }
  function pageMenu(e, p, pg) {
    const roots = rootPages(p);
    const i = roots.findIndex((x) => x.id === pg.id);
    menu(e, [
      ["edit", "Rename", () => askName("Rename page", "", pg.name, (name) => jm("deck.page.rename", { profile: p.id, page: pg.id, name }))],
      i > 0 ? ["chevl", "Move left", () => jm("deck.page.move", { profile: p.id, page: pg.id, index: p.pages.indexOf(roots[i - 1]) })] : null,
      i < roots.length - 1 ? ["chevr", "Move right", () => jm("deck.page.move", { profile: p.id, page: pg.id, index: p.pages.indexOf(roots[i + 1]) })] : null,
      null,
      roots.length > 1 ? ["trash", "Delete page", () => confirmBox(`Delete ${pg.name}?`, "", "Delete", () => jm("deck.page.remove", { profile: p.id, page: pg.id })), "danger"] : null,
    ]);
  }
  function profileMenu(e, p) {
    const models = (D.models || []).filter((m) => m.keys > 0);
    menu(e, [
      ["edit", "Rename layout", () => askName("Rename layout", "", p.name, (name) => jm("deck.profile.rename", { profile: p.id, name }))],
      ["plus", "New layout", () => modal(h("h2", { text: "New layout" }),
        h("div", { class: "deck-models" }, ...models.map((m) => h("button", { class: "deck-model", onclick: () => { closeModal(); newProfile(m.id); } }, miniFace(m), h("span", { text: m.name })))),
        actions(button("Cancel", closeModal)))],
      null,
      profiles().length > 1 ? ["trash", "Delete layout", () => confirmBox(`Delete ${p.name}?`, "", "Delete", async () => { await jm("deck.profile.remove", { profile: p.id }); prof = ""; await load(); }), "danger"] : null,
    ]);
  }
  function devicesButton() {
    const on = D && D.enabled;
    const live = D ? D.devices.filter((d) => d.connected).length : 0;
    return h("fluent-button", { appearance: "secondary", size: "small", class: "deck-devbtn", onclick: openDevices, title: "Decks" },
      h("i", { class: "ddot" + (on && live ? " live" : on ? " on" : ""), slot: "start" }), on ? (live ? `${live} connected` : "Decks") : "Decks off");
  }

  // ---------------------------------------------------------------------------------------- devices
  function openDevices() {
    const draw = () => {
      const devs = D.devices || [];
      const sameModel = (d) => profiles().filter((p) => p.model === d.model).map((p) => ({ value: p.id, text: p.name }));
      const rows = devs.map((d) => h("div", { class: "ddev" + (d.on ? " on" : "") },
        h("fluent-checkbox", { "aria-label": `Run ${d.name} with Jimmy Mixer`, checked: d.on ? "" : null, disabled: !D.enabled ? "" : null,
          onchange: (e) => jm("deck.device", { key: d.key, on: e.target.checked }).then(load).then(draw) }),
        h("div", { class: "ddn" }, h("b", { text: d.name }), h("small", { class: d.connected ? "ok" : d.error ? "bad" : "", text: d.connected ? "Connected" : d.error && d.on ? d.error : d.present ? (d.on ? "Connecting" : "Plugged in") : "Not plugged in" })),
        d.on && sameModel(d).length ? dropdown(sameModel(d), d.profile, (v) => jm("deck.device", { key: d.key, profile: v }), { label: "Layout", cls: "ddl" }) : h("span"),
        d.connected ? h("input", { type: "range", min: "0", max: "100", step: "5", value: String(d.brightness), class: "dbright", "aria-label": `${d.name} brightness`, title: "Brightness",
          onchange: (e) => jm("deck.device", { key: d.key, brightness: Number(e.target.value) }) }) : h("span"),
        d.connected ? iconButton("hash", "Show key numbers", () => jm("deck.identify", { key: d.key })) : !d.present ? iconButton("trash", "Forget", () => jm("deck.forget", { key: d.key }).then(load).then(draw)) : h("span")));
      modal(h("h2", { text: "Decks" }),
        h("div", { class: "row-flex spread ddmaster" }, h("b", { text: "Run my decks with Jimmy Mixer" }),
          fswitch(D.enabled, async (v) => { await jm("deck.enable", { on: v }); await load(); draw(); }, "Run my decks with Jimmy Mixer")),
        D.enabled && D.elgatoRunning ? h("fluent-message-bar", { intent: "warning", layout: "multiline", shape: "square" }, "Elgato's Stream Deck app is open. Quit it so the two don't fight over your decks.") : null,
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
        el.ondragover = (e) => { if (e.dataTransfer.types.includes("text/x-jm-key")) { e.preventDefault(); el.classList.add("drop"); } };
        el.ondragleave = () => el.classList.remove("drop");
        el.ondrop = (e) => {
          e.preventDefault();
          el.classList.remove("drop");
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
      d.ic ? icon(d.ic) : null);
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
  function select(kind, i) {
    const p = profile(), page = pageOf(p, pageId);
    sel = { kind, index: i };
    const src = (kind === "dial" ? page.dials : page.keys) || {};
    draft = JSON.parse(JSON.stringify(src[String(i)] || {}));
    choosing = !draft.a;
    for (const el of faceBox.querySelectorAll(".dk.sel, .dknob.sel")) el.classList.remove("sel");
    const el = kind === "dial" ? faceBox.querySelectorAll(".dknob")[i] : faceBox.querySelectorAll(".dk")[i];
    if (el) el.classList.add("sel");
    drawEditor();
  }

  // ---------------------------------------------------------------------------------------- editor
  function commit() { return save(draft && Object.keys(draft).length ? draft : null); }
  function drawEditor() {
    if (!editBox) return;
    if (!sel) {
      editBox.replaceChildren(h("div", { class: "de-none" }, icon("pointer"), h("span", { text: "Pick a key" })));
      return;
    }
    const dial = sel.kind === "dial";
    const name = dial ? `Dial ${sel.index + 1}` : `Key ${sel.index + 1}`;
    const head = h("div", { class: "de-head" }, h("b", { text: name }), h("span", { class: "grow" }),
      draft.a ? iconButton("play", "Try it", () => dial ? call({ cmd: "deck.press", profile: prof, page: pageId, kind: "dial", index: sel.index, turn: 1 }) : press("key", sel.index)) : null,
      iconButton("trash", "Clear", () => { draft = {}; choosing = true; commit(); drawEditor(); }, { disabled: !Object.keys(draft).length }));
    const body = h("div", { class: "de-body" });
    if (dial) {
      body.append(section("Turn", actionPicker(draft.a, DIAL_TURN, (a) => { draft.a = a; commit(); drawEditor(); }, true)));
      body.append(section("Press", actionPicker(draft.p, STEP_TYPES.concat(["page", "timer"]), (a) => { if (a) draft.p = a; else delete draft.p; commit(); drawEditor(); }, false, true)));
    } else if (choosing || !draft.a) {
      body.append(catalog((t) => { draft.a = defaults(t); choosing = false; commit(); drawEditor(); }));
      if (draft.a) body.append(h("div", { class: "row-flex" }, button("Cancel", () => { choosing = false; drawEditor(); }, { appearance: "subtle" })));
    } else {
      const info = ACTION[draft.a.t] || {};
      body.append(h("div", { class: "de-action" }, h("span", { class: "de-aic" }, icon(info.ic || "app")), h("b", { text: info.name || draft.a.t }), h("span", { class: "grow" }),
        button("Change", () => { choosing = true; drawEditor(); }, { appearance: "subtle" })));
      body.append(...fields(draft.a, () => commit(), () => drawEditor()));
    }
    if (draft.a || dial) body.append(section("Look", ...looks(dial)));
    editBox.replaceChildren(head, body);
  }
  function section(title, ...kids) { return h("section", { class: "de-sec" }, h("h4", { text: title }), ...kids); }
  function catalog(pick) {
    return h("div", { class: "de-cat" }, ...ACTIONS.map((g) => h("div", { class: "de-group" }, h("h4", { text: g.group }),
      h("div", { class: "de-tiles" }, ...g.items.map(([id, label, ic]) => h("button", { class: "de-tile", "data-action": id, onclick: () => pick(id) }, icon(ic), h("span", { text: label })))))));
  }
  function actionPicker(a, types, onPick, turn, allowNone) {
    const opts = (allowNone ? [{ value: "", text: turn ? "Nothing" : "Default" }] : []).concat(types.map((t) => ({ value: t, text: turn ? { vol: "Volume", bright: "Deck brightness", page: "Scroll pages" }[t] : (ACTION[t] || {}).name })));
    const wrap = h("div", { class: "de-picker" });
    wrap.append(dropdown(opts, (a && a.t) || "", (v) => onPick(v ? defaults(v) : null), { label: turn ? "When turned" : "When pressed", cls: "wide" }));
    if (a && a.t) wrap.append(...fields(a, () => commit(), () => drawEditor(), turn));
    return wrap;
  }
  function defaults(t) {
    const mic = channels().find((c) => c.kind === "input") || channels()[0] || {};
    const first = channels()[0] || {};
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
      case "timer": return { t, sec: 300 };
      case "bright": return { t, step: 10 };
      default: return { t };
    }
  }
  function row(label, control) { return h("div", { class: "de-row" }, h("label", { text: label }), control); }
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
  function textField(a, k, label, max, done, multiline) {
    const el = multiline
      ? h("textarea", { class: "de-area", maxlength: String(max), rows: "3", "aria-label": label })
      : h("input", { type: "text", class: "de-text", maxlength: String(max), "aria-label": label });
    el.value = a[k] || "";
    let t = 0;
    el.oninput = () => { a[k] = el.value; clearTimeout(t); t = setTimeout(done, 600); };
    el.onchange = () => { clearTimeout(t); a[k] = el.value; done(); };
    return row(label, el);
  }
  function seg2(a, k, opts, done) {
    return h("div", { class: "deck-seg small", role: "group" }, ...opts.map(([v, label]) => h("button", { class: a[k] === v ? "on" : "", "aria-pressed": String(a[k] === v),
      onclick: (e) => { a[k] = v; for (const b of e.currentTarget.parentNode.children) b.classList.toggle("on", b === e.currentTarget); done(); } }, label)));
  }
  function hotkeyField(a, done) {
    const shown = h("span", { class: "de-combo", text: a.keys || "None" });
    const rec = h("button", { class: "de-rec", type: "button" }, icon("keyboard"), shown);
    let listening = false;
    const stop = () => { listening = false; rec.classList.remove("on"); window.removeEventListener("keydown", onKey, true); };
    const onKey = (e) => {
      e.preventDefault();
      e.stopPropagation();
      const mods = [e.ctrlKey && "Ctrl", e.shiftKey && "Shift", e.altKey && "Alt", e.metaKey && "Win"].filter(Boolean);
      const k = keyFromEvent(e);
      if (!k) { shown.textContent = mods.join("+") + (mods.length ? "+..." : "Press keys"); return; }
      a.keys = [...mods, k].join("+");
      shown.textContent = a.keys;
      stop();
      done();
    };
    rec.onclick = () => { if (listening) return stop(); listening = true; rec.classList.add("on"); shown.textContent = "Press keys"; window.addEventListener("keydown", onKey, true); };
    return row("Keys", rec);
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
          out.push(row("Direction", seg2({ dir: a.step >= 0 ? "up" : "down" }, "dir", [["up", "Up"], ["down", "Down"]], () => { a.step = -a.step; done(); })),
            num(by, "amt", { min: 0.5, max: 12, step: 0.5, label: "By", suffix: "dB" }, () => { a.step = (a.step < 0 ? -1 : 1) * by.amt; done(); }));
        }
        break;
      case "setvol": out.push(chanPick(a, done), mixPick(a, done, true), num(a, "db", { min: -60, max: 12, step: 0.5, label: "Level", suffix: "dB" }, done)); break;
      case "fx": out.push(chanPick(a, done, false)); break;
      case "voice":
        out.push(chanPick(a, done, true), row("Voice", dropdown(ui.voices().filter((v) => v.id !== "off").map((v) => ({ value: v.id, text: v.name })), a.voice, (v) => { a.voice = v; done(); }, { label: "Voice", cls: "wide" })),
          row("Works", seg2({ m: a.hold ? "hold" : "toggle" }, "m", [["toggle", "On / off"], ["hold", "While held"]], () => { a.hold = !a.hold; done(); })));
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
      case "hotkey": out.push(hotkeyField(a, done), row("Works", seg2({ m: a.hold ? "hold" : "tap" }, "m", [["tap", "Tap"], ["hold", "While held"]], () => { a.hold = !a.hold; done(); }))); break;
      case "text": out.push(textField(a, "text", "Text", 500, done, true), row("Then Enter", fswitch(!!a.enter, (v) => { a.enter = v; done(); }, "Press Enter after"))); break;
      case "open": {
        const target = h("input", { type: "text", class: "de-text", placeholder: "https://... or pick a file", maxlength: "1000", "aria-label": "Web address or file" });
        target.value = a.target || "";
        target.onchange = () => { a.target = target.value.trim(); done(); };
        out.push(row("Opens", h("div", { class: "de-open" }, target, iconButton("file", "Pick a file or app", () => { pickTarget = (path) => { a.target = path; target.value = path; done(); }; call({ cmd: "deck.pick" }); }))));
        break;
      }
      case "media": out.push(row("Key", dropdown(MEDIA.map(([v, t]) => ({ value: v, text: t })), a.key, (v) => { a.key = v; done(); }, { label: "Media key", cls: "wide" }))); break;
      case "timer": {
        const tm = { min: Math.floor(a.sec / 60), s: a.sec % 60 };
        const set = () => { a.sec = Math.max(1, tm.min * 60 + tm.s); done(); };
        out.push(num(tm, "min", { min: 0, max: 1440, step: 1, label: "Minutes" }, set), num(tm, "s", { min: 0, max: 59, step: 1, label: "Seconds" }, set));
        break;
      }
      case "bright": out.push(row("Direction", seg2({ d: a.step >= 0 ? "up" : "down" }, "d", [["up", "Brighter"], ["down", "Dimmer"]], () => { a.step = -a.step; done(); }))); break;
      case "multi": out.push(stepsEditor(a, done, redraw)); break;
    }
    return out;
  }
  let pickTarget = null;
  function onPicked(d) { if (pickTarget && d && d.path) { const f = pickTarget; pickTarget = null; f(d.path); } }
  function stepsEditor(a, done, redraw) {
    const list = h("ol", { class: "de-steps" });
    (a.steps || []).forEach((st, i) => {
      const info = ACTION[st.a.t] || {};
      list.append(h("li", { class: "de-step" },
        h("div", { class: "de-stephead" }, icon(info.ic || "app"), h("b", { text: info.name || st.a.t }), h("span", { class: "grow" }),
          i > 0 ? iconButton("up", "Move up", () => { a.steps.splice(i - 1, 0, a.steps.splice(i, 1)[0]); done(); redraw(); }) : null,
          iconButton("x", "Remove step", () => { a.steps.splice(i, 1); done(); redraw(); })),
        ...fields(st.a, done, redraw),
        num(st, "wait", { min: 0, max: 10000, step: 50, label: "Wait first", suffix: "ms" }, done)));
    });
    const add = dropdown(STEP_TYPES.map((t) => ({ value: t, text: ACTION[t].name })), "", (v) => { if (!v) return; a.steps = a.steps || []; if (a.steps.length >= 30) return toast("That's the most steps a key can do.", true); a.steps.push({ a: defaults(v), wait: a.steps.length ? 100 : 0 }); done(); redraw(); }, { label: "Add step", placeholder: "Add step", cls: "wide" });
    return h("div", { class: "de-multi" }, list, add);
  }
  function looks(dial) {
    const out = [];
    const title = h("input", { type: "text", class: "de-text", maxlength: "40", placeholder: describe(draft, dial).title || "Title", "aria-label": "Title" });
    title.value = draft.title || "";
    let t = 0;
    title.oninput = () => { clearTimeout(t); t = setTimeout(() => { draft.title = title.value.trim(); if (!draft.title) delete draft.title; commit(); }, 500); };
    out.push(row("Title", title));
    const cur = draft.icon || describe(draft, dial).ic;
    out.push(row("Icon", h("button", { class: "de-iconbtn", onclick: (e) => iconMenu(e) }, cur ? icon(cur) : h("span", { text: "Pick" }), draft.icon ? h("small", { text: "Custom" }) : null)));
    out.push(row("Colour", h("div", { class: "de-swatches", role: "radiogroup", "aria-label": "Colour" }, ...COLORS.map((c) => h("button", { class: "de-sw" + ((draft.color || "") === c ? " on" : "") + (c ? "" : " auto"), role: "radio", "aria-checked": String((draft.color || "") === c), "aria-label": c || "Automatic", title: c || "Automatic", style: c ? { "--c": c } : {},
      onclick: () => { if (c) draft.color = c; else delete draft.color; commit(); drawEditor(); } })))));
    if (!dial) {
      const file = h("input", { type: "file", accept: "image/png,image/jpeg,image/gif,image/webp,image/bmp", class: "hidden", "aria-label": "Picture" });
      file.onchange = () => {
        const f = file.files && file.files[0];
        if (!f) return;
        if (f.size > 2.5 * 1024 * 1024) return toast("Pick a picture under 2.5 MB.", true);
        const rd = new FileReader();
        rd.onload = async () => { const r = await jm("deck.image", { data: String(rd.result) }); if (r.ok) { draft.img = r.id; commit(); drawEditor(); } };
        rd.readAsDataURL(f);
      };
      out.push(row("Picture", h("div", { class: "row-flex" }, file, button(draft.img ? "Change" : "Add", () => file.click(), { ic: "photo" }),
        draft.img ? button("Remove", () => { delete draft.img; commit(); drawEditor(); }, { appearance: "subtle" }) : null)));
      out.push(row("Hide title", fswitch(!!draft.hide, (v) => { if (v) draft.hide = true; else delete draft.hide; commit(); }, "Hide title")));
    }
    return out;
  }
  function iconMenu(e) {
    e.stopPropagation();
    const grid = h("div", { class: "de-icongrid", role: "listbox", "aria-label": "Icons" },
      h("button", { class: "auto", onclick: () => { delete draft.icon; closeModal(); commit(); drawEditor(); } }, h("span", { text: "Auto" })),
      ...DECK_ICONS.map((n) => h("button", { title: n, "aria-label": n, class: draft.icon === n ? "on" : "", onclick: () => { draft.icon = n; closeModal(); commit(); drawEditor(); } }, icon(n))));
    modal(h("h2", { text: "Icon" }), grid);
  }

  return { render, setView, onKeys, onPicked, refresh: () => { if (box && box.isConnected && D && ui.active()) draw(); } };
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
    { key: "plus:DEMO", model: "plus", name: "Stream Deck +", present: true, connected: false, on: false, profile: "", brightness: 70 },
    { key: "mk2:DEMO", model: "mk2", name: "Stream Deck MK.2", present: true, connected: false, on: false, profile: "", brightness: 70 }], profiles: [] };
  const view = () => ({ ok: true, ...JSON.parse(JSON.stringify(cfg)), models: MODELS });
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
      case "deck.enable": cfg.enabled = !!r.on; if (!r.on) cfg.devices.forEach((d) => (d.connected = false)); return { ok: true };
      case "deck.device": {
        const d = cfg.devices.find((x) => x.key === r.key);
        if (!d) return { ok: false, error: "Unknown deck" };
        if ("on" in r) { d.on = !!r.on; d.connected = d.on && cfg.enabled; if (d.on && !d.profile) d.profile = (cfg.profiles.find((x) => x.model === d.model) || addProfile(d.model)).id; }
        if ("profile" in r) d.profile = r.profile;
        if ("brightness" in r) d.brightness = r.brightness;
        return { ok: true };
      }
      case "deck.profile.add": return { ok: true, id: addProfile(r.model).id };
      case "deck.profile.rename": p.name = r.name; return { ok: true };
      case "deck.profile.remove": cfg.profiles = cfg.profiles.filter((x) => x !== p); return { ok: true };
      case "deck.page.add": { const x = { id: id("pg"), name: r.parent ? "Folder" : "Page " + (p.pages.length + 1), parent: r.parent || "", keys: {}, dials: {} }; p.pages.push(x); return { ok: true, id: x.id }; }
      case "deck.page.rename": pg.name = r.name; return { ok: true };
      case "deck.page.remove": p.pages = p.pages.filter((x) => x !== pg && x.parent !== pg.id); return { ok: true };
      case "deck.page.move": { const i = p.pages.indexOf(pg); p.pages.splice(i, 1); p.pages.splice(r.index, 0, pg); return { ok: true }; }
      case "deck.set": {
        const bag = r.kind === "dial" ? (pg.dials = pg.dials || {}) : (pg.keys = pg.keys || {});
        const v = r.value ? JSON.parse(JSON.stringify(r.value)) : null;
        if (v && v.a && v.a.t === "folder" && !p.pages.some((x) => x.id === v.a.page)) { const f = { id: id("pg"), name: v.title || "Folder", parent: pg.id, keys: {}, dials: {} }; p.pages.push(f); v.a.page = f.id; }
        if (v) bag[String(r.index)] = v; else delete bag[String(r.index)];
        return { ok: true };
      }
      case "deck.swap": { const bag = pg.keys; const a = bag[r.a], b = bag[r.b]; delete bag[r.a]; delete bag[r.b]; if (b) bag[r.a] = b; if (a) bag[r.b] = a; return { ok: true }; }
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
