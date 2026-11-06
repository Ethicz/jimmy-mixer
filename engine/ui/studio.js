// Lights and OBS: the Settings pages, the quick Lights window, and stand-ins for previews and layout tests.
// Rule for this file: text from the engine (light names, OBS scene names) is only ever set with textContent.

const KMIN = 2900, KMAX = 7000;
const CAM_LABEL = { brightness: "Brightness", contrast: "Contrast", saturation: "Saturation", sharpness: "Sharpness", gamma: "Gamma", hue: "Hue",
  whitebalance: "White balance", exposure: "Exposure", gain: "Gain", backlight: "Backlight", focus: "Focus", iris: "Iris", zoom: "Zoom", pan: "Pan", tilt: "Tilt", roll: "Roll" };
const PTZ = ["zoom", "pan", "tilt", "roll"];
export const camLabel = (k) => CAM_LABEL[k] || k;
/** OBSBOT extras (through OBSBOT Center): which series a camera is, by name. */
export const obsbotFamily = (name) => { const n = String(name || "").toLowerCase(); return !n.includes("obsbot") ? "" : n.includes("tiny") ? "tiny" : n.includes("meet") ? "meet" : ""; };
export const AI_MODES = ["No tracking", "Tracking", "Upper body", "Close-up", "Headless", "Lower body", "Desk", "Whiteboard"];
export const TRACK_STYLES = ["Headroom", "Standard", "Motion"];
export const FRAMING = ["Off", "Just me", "Group"];

export function studio(ui) {
  const { h, icon, button, iconButton, dropdown, fswitch, textInput, toast, modal, closeModal, actions, call, jm, srow, sgroup, askName, confirmBox } = ui;
  let LT = null; // lights view from the engine
  let OB = null; // OBS view from the engine
  let lightsWin = null; // the quick Lights window, while open
  let CM = null; // cameras view from the engine
  let camSel = ui.pref.get("camSel", "");
  let camSig = ""; // the shape of the Cameras page (what's listed), so value changes update it in place
  let preview = null; // { video, stream, camId } while the preview is on

  const typing = () => { const a = document.activeElement; return !!a && !!a.closest && !!a.closest(".spage") && /INPUT|TEXTAREA|SELECT/.test(a.tagName); };
  function setLights(v) {
    if (!v || !v.lights) return;
    LT = v;
    if (ui.settingsShowing("lights") && !typing()) ui.rerender();
    updateLightsWin();
    ui.changed();
  }
  function setObs(v) {
    if (!v || v.status === undefined) return;
    OB = v;
    if (ui.settingsShowing("obs") && !typing()) ui.rerender();
    ui.changed();
  }
  async function load() {
    const [l, o, c] = await Promise.all([call({ cmd: "lights.view" }), call({ cmd: "obs.view" }), call({ cmd: "cams.view" })]);
    if (l && l.ok) setLights(l);
    if (o && o.ok) setObs(o);
    if (c && c.ok) setCams(c);
  }
  function setCams(v) {
    if (!v || !v.cams) return;
    CM = v;
    if (ui.settingsShowing("cams")) {
      if (camShape() !== camSig && !typing()) ui.rerender();
      else updateCamPage();
    }
    ui.changed();
  }
  const ticked = () => (LT && LT.enabled ? LT.lights.filter((l) => l.ticked) : []);

  // ---------------------------------------------------------------------------------------- Settings > Lights
  function lightsPage() {
    if (!LT) { load(); return [sgroup("", srow("Loading...", "", null))]; }
    const rows = [srow("Control my Key Lights", "", fswitch(LT.enabled, (v) => jm("lights.enable", { on: v }).then(setLights), "Control my Key Lights"))];
    if (!LT.enabled) return [sgroup("Key Lights", ...rows)];
    const found = LT.lights.map((l) => srow(l.name, [l.product || "Light", l.host, l.present ? "" : "not answering"].filter(Boolean).join(", "),
      h("div", { class: "row-flex lt-row" },
        fswitch(l.ticked, (v) => jm("lights.light", { id: l.id, on: v }).then(setLights), `Control ${l.name}`),
        iconButton("bulb", "Flash it", () => jm("lights.identify", { id: l.id })),
        iconButton("edit", "Rename", () => askName("Rename light", "", l.name, (name) => jm("lights.light", { id: l.id, name }).then(setLights))),
        !l.present ? iconButton("trash", "Forget", () => jm("lights.forget", { id: l.id }).then(setLights)) : null)));
    const addr = textInput({ placeholder: "192.168.1.20", label: "Light's address", maxlength: 15, onenter: () => add() });
    const add = async () => { const v = String(addr.value || "").trim(); if (v) { const r = await jm("lights.add", { host: v }); if (r.ok) setLights(r); } };
    return [
      sgroup("Key Lights", ...rows,
        ...(found.length ? found : [srow(LT.scanning ? "Looking for lights..." : "No lights found yet", "", null)]),
        srow("Look again", "", button(LT.scanning ? "Looking..." : "Look again", () => jm("lights.scan").then(setLights), { ic: "refresh", disabled: LT.scanning })),
        srow("Add by address", LT.addError || "", h("div", { class: "row-flex" }, addr, button("Add", add, { ic: "plus" })), { wide: true })),
      ticked().length ? sgroup("", srow("Lights", "", button("Open lights", openLights, { ic: "bulb", appearance: "primary" }))) : null,
    ].filter(Boolean);
  }

  // ---------------------------------------------------------------------------------------- the quick Lights window
  function slider(min, max, step, value, label, cls, send) {
    const el = h("input", { type: "range", min: String(min), max: String(max), step: String(step), value: String(value), class: "lt-slider " + cls, "aria-label": label });
    let t = 0;
    el.addEventListener("pointerdown", () => (el.dataset.drag = "1"));
    el.addEventListener("pointerup", () => delete el.dataset.drag);
    el.addEventListener("input", () => { clearTimeout(t); t = setTimeout(() => send(Number(el.value)), 40); });
    el.addEventListener("change", () => { delete el.dataset.drag; send(Number(el.value)); });
    return el;
  }
  function lightRow(l, all) {
    const id = all ? "all" : l.id;
    const set = (v) => call({ cmd: "lights.set", id, ...v });
    const name = all ? "All lights" : l.name;
    const row = h("div", { class: "lt-light" + (all ? " all" : "") + (l.power ? " on" : ""), "data-id": id },
      h("div", { class: "lt-head" }, icon("bulb"), h("b", { text: name }), !all && !l.present ? h("small", { class: "bad", text: "Not answering" }) : null, h("span", { class: "grow" }),
        fswitch(!!l.power, (v) => set({ power: v }), `${name} on or off`)),
      h("div", { class: "lt-ctl" }, icon("sun"), slider(1, 100, 1, l.bri, `${name} brightness`, "bri", (v) => set({ bri: v, power: true })), h("span", { class: "lt-val", text: `${l.bri}%` })),
      h("div", { class: "lt-ctl" }, icon("flame"), slider(KMIN, KMAX, 50, l.kelvin, `${name} warmth`, "temp", (v) => set({ kelvin: v })), h("span", { class: "lt-val", text: `${l.kelvin}K` })));
    return row;
  }
  function allLook(list) {
    const on = list.filter((l) => l.power);
    const avg = (k, d) => (on.length ? Math.round(on.reduce((t, l) => t + l[k], 0) / on.length) : d);
    return { power: on.length > 0, bri: avg("bri", 50), kelvin: Math.round(avg("kelvin", 4500) / 50) * 50, present: true };
  }
  function openLights() {
    const list = ticked();
    if (!list.length) { ui.openSettings("lights"); return; }
    ui.leaveSettings(); // this window replaces Settings, so Settings mustn't redraw over it
    lightsWin = h("div", { class: "lt-win" }, list.length > 1 ? lightRow(allLook(list), true) : null, ...list.map((l) => lightRow(l, false)));
    modal(h("h2", { text: "Lights" }), lightsWin, actions(button("Light settings", () => ui.openSettings("lights"), { appearance: "subtle" }), button("Done", closeModal, { appearance: "primary" })));
  }
  function updateLightsWin() {
    if (!lightsWin || !lightsWin.isConnected) { lightsWin = null; return; }
    const list = ticked();
    const look = (id) => (id === "all" ? allLook(list) : list.find((l) => l.id === id));
    for (const row of lightsWin.querySelectorAll(".lt-light")) {
      const l = look(row.dataset.id);
      if (!l) continue;
      row.classList.toggle("on", !!l.power);
      const sw = row.querySelector(".sw");
      if (sw && sw.checked !== !!l.power) sw.checked = !!l.power;
      for (const [cls, key, unit] of [["bri", "bri", "%"], ["temp", "kelvin", "K"]]) {
        const s = row.querySelector(".lt-slider." + cls);
        if (s && !s.dataset.drag && document.activeElement !== s) s.value = String(l[key]);
        const val = s && s.parentNode.querySelector(".lt-val");
        if (val) val.textContent = `${s.dataset.drag ? s.value : l[key]}${unit}`;
      }
    }
  }
  /** Top bar: a Lights button while lights are being controlled. */
  function lightsButton() {
    const list = ticked();
    if (!list.length) return null;
    const on = list.some((l) => l.power);
    return h("button", { type: "button", class: "ibtn ltbtn" + (on ? " on" : ""), "aria-pressed": String(on), "aria-label": "Lights", title: on ? "Lights are on. Click for brightness and warmth." : "Lights are off. Click to switch them on.", onclick: openLights }, icon("bulb"));
  }

  // ---------------------------------------------------------------------------------------- Settings > OBS
  function obsPage() {
    if (!OB) { load(); return [sgroup("", srow("Loading...", "", null))]; }
    const conn = [srow("Control OBS", "", fswitch(OB.enabled, (v) => jm("obs.settings", { enabled: v }).then(setObs), "Control OBS"))];
    if (OB.enabled) {
      const port = h("input", { type: "number", class: "s-num", min: "1024", max: "65535", value: String(OB.port), "aria-label": "Port" });
      const pw = h("input", { type: "password", class: "s-text", maxlength: "128", autocomplete: "off", placeholder: OB.hasPassword ? "Saved" : "OBS WebSocket password", "aria-label": "OBS WebSocket password" });
      const savePw = async () => { if (!pw.value) return; const r = await jm("obs.settings", { password: pw.value }); pw.value = ""; if (r.ok) { setObs(r); toast("Password saved"); } };
      pw.addEventListener("keydown", (e) => { if (e.key === "Enter") savePw(); });
      conn.push(
        srow("Status", "", h("span", { class: "obs-status" + (OB.connected ? " ok" : ""), text: OB.connected ? `Connected${OB.version ? ` to OBS ${OB.version}` : ""}` : OB.status })),
        srow("Password", "In OBS: Tools > WebSocket Server Settings > Show Connect Info.", h("div", { class: "row-flex" }, pw, button("Save", savePw),
          OB.hasPassword ? button("Forget", () => jm("obs.settings", { clearPassword: true }).then(setObs), { appearance: "subtle" }) : null), { wide: true }),
        srow("Port", "", h("div", { class: "row-flex" }, port, button("Save", () => jm("obs.settings", { port: Number(port.value) }).then((r) => r.ok && setObs(r))))));
    }
    const pl = OB.plugin;
    const plText = { installed: "Added to OBS", notInstalled: "Not added yet", update: "A newer version is ready", missing: "Not included in this install" }[pl] || "";
    const plugin = async (remove) => {
      let r = await call({ cmd: "obs.plugin", remove: !!remove });
      if (r && !r.ok && r.needAdmin) {
        confirmBox("Use administrator rights?", "Windows needs your OK to change OBS's plugin folder. Click Yes in the prompt that appears.", "Continue", async () => {
          r = await call({ cmd: "obs.plugin", remove: !!remove, admin: true });
          if (r && r.ok) setTimeout(() => call({ cmd: "obs.view" }).then(setObs), 4000);
          else if (r && r.error) toast(r.error, true);
        });
        return;
      }
      if (r && !r.ok) return toast(r.error || "That didn't work", true);
      setObs(await call({ cmd: "obs.view" }));
      toast(remove ? "Removed from OBS" : "Added. Restart OBS, then add a source: + > Jimmy Mixer mix.");
    };
    return [
      sgroup("Connection", ...conn),
      sgroup("Sound in OBS",
        srow("Send my mixes to OBS", "Each mix can be its own source in OBS. No virtual cable needed.", fswitch(!!OB.sendMixes, (v) => jm("obs.settings", { sendMixes: v }).then(setObs), "Send my mixes to OBS")),
        srow("Jimmy Mixer in OBS", plText, pl === "missing" ? null : h("div", { class: "row-flex" },
          pl !== "installed" ? button(pl === "update" ? "Update" : "Add to OBS", () => plugin(false), { ic: "plus", appearance: "primary" }) : null,
          pl !== "notInstalled" ? button("Remove", () => plugin(true), { appearance: "subtle" }) : null))),
    ];
  }

  // ---------------------------------------------------------------------------------------- Settings > Cameras
  const tickedCams = () => (CM && CM.enabled ? CM.cams.filter((c) => c.ticked) : []);
  function selectedCam() {
    const list = tickedCams().filter((c) => c.present);
    return list.find((c) => c.id === camSel) || list[0] || null;
  }
  function camShape() {
    if (!CM) return "";
    const c = selectedCam();
    const ob = CM.obsbot || {};
    return JSON.stringify([CM.enabled, CM.cams.map((x) => [x.id, x.name, x.ticked, x.present]), c && [c.id, c.keep, c.looks, c.positions, c.ctrls.map((x) => [x.key, x.min, x.max, x.canAuto])],
      [ob.enabled, ob.connected, ob.status, ob.sleeping, ob.modes]]);
  }
  function camPage() {
    if (!CM) { load(); return [sgroup("", srow("Loading...", "", null))]; }
    camSig = camShape();
    const rows = [srow("Control my cameras", "", fswitch(CM.enabled, (v) => jm("cams.enable", { on: v }).then(setCams), "Control my cameras"))];
    if (!CM.enabled) return [sgroup("Cameras", ...rows)];
    rows.push(...(CM.cams.length ? CM.cams.map((c) => srow(c.name, c.present ? "" : "not plugged in",
      fswitch(c.ticked, (v) => jm("cams.cam", { id: c.id, on: v }).then(setCams), `Control ${c.name}`))) : [srow("No cameras found", "", null)]));
    const out = [sgroup("Cameras", ...rows)];
    const c = selectedCam();
    if (!c) return out;
    keepReading(c.id);
    // Day to day (picture, aiming, looks, AI tracking) is on the Studio page; here: setup and tidying up.
    const looks = c.looks.map((l) => srow(l.name, c.keep === l.id ? "Put back whenever this camera is plugged in" : "",
      h("div", { class: "row-flex" },
        button(c.keep === l.id ? "Always used" : "Always use", () => jm("cams.keep", { id: c.id, look: c.keep === l.id ? "" : l.id }).then(() => load()), { appearance: c.keep === l.id ? "secondary" : "subtle" }),
        iconButton("trash", "Remove look", () => jm("cams.look.remove", { id: c.id, look: l.id }).then(() => load())))));
    const positions = c.positions.map((p) => srow(p.name, "", iconButton("trash", "Remove position", () => jm("cams.pos.remove", { id: c.id, pos: p.id }).then(() => load()))));
    out.push(sgroup(c.name, srow("Picture, aiming, looks and AI tracking", "On the Studio page, next to the preview.", button("Open Studio", () => ui.goStudio(), { appearance: "primary", ic: "camera" }))),
      looks.length ? sgroup("Saved looks", ...looks) : null,
      positions.length ? sgroup("Saved positions", ...positions) : null,
      obsbotGroup(c));
    return out.filter(Boolean);
  }
  /** OBSBOT extras: AI tracking (Tiny), auto framing (Meet), sleep. Only through OBSBOT Center, so it has to be open. */
  function obsbotGroup(c) {
    const fam = obsbotFamily(c.name);
    if (!fam) return null;
    const ob = CM.obsbot || {};
    const send = (what, value) => jm("cams.obsbot", { id: c.id, what, value });
    const rows = [srow("Use OBSBOT Center", "For AI tracking and other OBSBOT extras. OBSBOT Center has to be open, with OSC switched on in its settings.",
      fswitch(!!ob.enabled, (v) => jm("cams.obsbot.settings", { enabled: v }).then(() => load()), "Use OBSBOT Center"))];
    if (ob.enabled) {
      const port = h("input", { type: "number", class: "s-num", min: "1024", max: "65535", value: String(ob.port || 16284), "aria-label": "OBSBOT Center port" });
      rows.push(srow("Status", "", h("span", { class: "obs-status" + (ob.connected ? " ok" : ""), text: ob.status || "" })),
        srow("Port", "", h("div", { class: "row-flex" }, port, button("Save", () => jm("cams.obsbot.settings", { port: Number(port.value) }).then(() => load())))));
      rows.push(srow("Use them", "AI tracking, auto framing and sleep are on the Studio page.", button("Open Studio", () => ui.goStudio(), { appearance: "subtle" })));
    }
    return sgroup("OBSBOT extras", ...rows);
  }
  /** A name box and a button, right in the page (a pop-up would close Settings). */
  function nameRow(label, placeholder, verb, save) {
    const input = textInput({ placeholder, label: placeholder, maxlength: 40, onenter: () => go() });
    const go = async () => { const v = String(input.value || "").trim(); if (!v) return; const r = await save(v); if (r && r.ok) { input.value = ""; load(); } };
    return srow(label, "", h("div", { class: "row-flex" }, input, button(verb, go, { ic: "plus" })), { wide: true });
  }
  /** A camera value in words: 4700 K, 1/60 s, 2.0x, 12°, or a percentage of the camera's own range. */
  function camText(x, v) {
    if (x.key === "whitebalance") return `${v} K`;
    if (x.key === "exposure") return v < 0 ? `1/${Math.round(2 ** -v)} s` : `${2 ** v} s`;
    if (x.key === "zoom" && x.min > 0) return `${(v / x.min).toFixed(1)}x`;
    if (x.key === "pan" || x.key === "tilt" || x.key === "roll") return `${Math.round(Math.abs(x.max) > 1000 ? v / 3600 : v)}°`;
    return `${Math.round(((v - x.min) / Math.max(1, x.max - x.min)) * 100)}%`;
  }
  /** One camera setting: name, Auto, slider (always the camera's real value, read back while on screen), value, reset. */
  function camRow(c, x) {
    const el = h("input", { type: "range", min: String(x.min), max: String(x.max), step: String(x.step || 1), class: "cam-slider", "aria-label": camLabel(x.key), disabled: x.isAuto ? "" : null });
    el.value = String(x.value);
    if (x.key === "whitebalance") el.classList.add("wb");
    const val = h("span", { class: "cam-val", text: camText(x, x.value) });
    let t = 0;
    const send = () => call({ cmd: "cams.set", id: c.id, key: x.key, value: Number(el.value), auto: false });
    el.addEventListener("pointerdown", () => (el.dataset.drag = "1"));
    el.addEventListener("pointerup", () => delete el.dataset.drag);
    el.addEventListener("input", () => { val.textContent = camText(x, Number(el.value)); clearTimeout(t); t = setTimeout(send, 40); });
    el.addEventListener("change", () => { delete el.dataset.drag; send(); });
    el.addEventListener("dblclick", () => reset());
    const reset = () => call({ cmd: "cams.set", id: c.id, key: x.key, value: x.def, auto: !!x.canAuto });
    const auto = x.canAuto ? fswitch(!!x.isAuto, (on) => { el.disabled = on; call({ cmd: "cams.set", id: c.id, key: x.key, value: Number(el.value), auto: on }); }, `Automatic ${camLabel(x.key)}`) : null;
    if (auto) auto.classList.add("cam-auto");
    const rs = iconButton("back", `Put ${camLabel(x.key)} back to the camera's default`, reset);
    rs.classList.add("cam-reset");
    rs.classList.toggle("hide", x.value === x.def && (!x.canAuto || x.isAuto));
    // Two lines, like Windows Settings: name, Auto, value and reset on top; the slider full width below.
    return h("div", { class: "srow cam-row", "data-key": x.key },
      h("div", { class: "cam-line" }, h("span", { class: "cam-n", text: camLabel(x.key) }), h("span", { class: "grow" }), val, rs, auto ? h("span", { class: "cam-autol", text: "Auto" }) : null, auto),
      h("div", { class: "cam-ctl" }, el));
  }
  /** Values changed (from here, a deck key or the camera): move the sliders without rebuilding the page. */
  function updateCamPage() {
    const c = selectedCam();
    const page = document.querySelector('.spage[data-tab="cams"]');
    if (!c || !page) return;
    syncCamRows(page, c);
  }
  function syncCamRows(page, c) {
    for (const row of page.querySelectorAll(".cam-row")) {
      const x = c.ctrls.find((y) => y.key === row.dataset.key);
      const el = row.querySelector(".cam-slider"), val = row.querySelector(".cam-val"), au = row.querySelector(".sw.cam-auto");
      if (!x || !el) continue;
      if (!el.dataset.drag && document.activeElement !== el) { el.value = String(x.value); val.textContent = camText(x, x.value); }
      el.disabled = !!x.isAuto;
      if (au && au.checked !== !!x.isAuto) au.checked = !!x.isAuto;
      const rs = row.querySelector(".cam-reset");
      if (rs) rs.classList.toggle("hide", x.value === x.def && (!x.canAuto || x.isAuto));
    }
  }
  let starting = false;
  async function startPreview(c, box, inPad) {
    if (starting) return;
    starting = true;
    try { await startPreviewNow(c, box, inPad); } finally { starting = false; }
  }
  async function startPreviewNow(c, box, inPad) {
    stopPreview();
    if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) return toast("Preview isn't available here", true);
    try {
      // Ask once (Windows / WebView shows its own prompt), then find this camera by name.
      const first = await navigator.mediaDevices.getUserMedia({ video: true, audio: false });
      const devs = await navigator.mediaDevices.enumerateDevices();
      const want = c.name.toLowerCase();
      const dev = devs.find((d) => d.kind === "videoinput" && d.label && (d.label.toLowerCase().startsWith(want) || want.startsWith(d.label.toLowerCase().replace(/\s*\([0-9a-f]{4}:[0-9a-f]{4}\)$/, ""))));
      let stream = first;
      if (dev && first.getVideoTracks()[0].getSettings().deviceId !== dev.deviceId) {
        first.getTracks().forEach((t) => t.stop());
        stream = await navigator.mediaDevices.getUserMedia({ video: { deviceId: { exact: dev.deviceId }, width: { ideal: 1280 }, height: { ideal: 720 } }, audio: false });
      }
      const video = h("video", { class: "cam-video", autoplay: "", muted: "", playsinline: "" });
      video.srcObject = stream;
      preview = { video, stream, camId: c.id };
      if (inPad) ui.changed(); // the Studio page redraws its camera with the picture in it
      else box.replaceChildren(video, previewBar());
      // Stop the camera as soon as the preview isn't on screen.
      const watch = setInterval(() => { if (!video.isConnected) { clearInterval(watch); if (preview && preview.video === video) stopPreview(); } }, 1000);
    } catch (e) {
      if (inPad) ui.pref.set("camPreview", false); // don't keep retrying a camera another app holds
      toast(e && e.name === "NotAllowedError" ? "Jimmy Mixer wasn't allowed to use the camera" : "The camera didn't start (another app may have it)", true);
    }
  }
  function previewBar() { return h("div", { class: "cam-pvbar" }, iconButton("x", "Hide preview", () => { stopPreview(); if (ui.settingsShowing("cams")) ui.rerender(); ui.changed(); })); }
  function stopPreview() {
    if (preview && preview.stream) preview.stream.getTracks().forEach((t) => t.stop());
    preview = null;
  }

  // ---------------------------------------------------------------------------------------- Home, Studio page and top bar
  const obsDo = (what, extra = {}) => jm("obs.do", { what, ...extra });
  /** Stopping a recording or a stream asks first: one stray click shouldn't end a session. */
  function obsToggle(what, running, label) {
    if (!running) return obsDo(what, { mode: "on" });
    confirmBox(`Stop ${label}?`, "", `Stop ${label}`, () => obsDo(what, { mode: "off" }));
  }
  const setup = (text, tab, verb) => h("div", { class: "st-setup" }, h("span", { text }), button(verb || "Set up", () => ui.openSettings(tab), { appearance: "secondary", ic: "gear" }));
  /** Top bar: OBS's on-air state and its main buttons, while OBS control is on. */
  /** In the bar: "Stop recording?" with Stop and Keep going, in place of the buttons, for a few seconds. */
  function askInBar(box, what, label) {
    const keep = [...box.childNodes];
    let timer = 0;
    const back = () => { clearTimeout(timer); if (box.isConnected) box.replaceChildren(...keep); };
    const ask = h("span", { class: "air-ask", role: "alertdialog", "aria-label": `Stop ${label}?` }, h("span", { text: `Stop ${label}?` }),
      button("Stop", () => { back(); obsDo(what, { mode: "off" }); }, { appearance: "primary" }), button("Keep going", back, { appearance: "subtle" }));
    box.replaceChildren(ask);
    ask.querySelector("button").focus();
    ask.addEventListener("keydown", (e) => { if (e.key === "Escape") { e.stopPropagation(); back(); } });
    timer = setTimeout(back, 6000);
  }
  function onAir() {
    if (!OB || !OB.enabled) return null;
    if (!OB.connected) return h("button", { type: "button", class: "ibtn air-off", "aria-label": `OBS: ${OB.status || "not connected"}`, title: `OBS: ${OB.status || "not connected"}\nClick for OBS settings`, onclick: () => ui.openSettings("obs") }, icon("record"));
    let box = null;
    const toggle = (what, running, label) => (running ? askInBar(box, what, label) : obsDo(what, { mode: "on" }));
    // Icons only, like Wave Link's bar: a dot to record, the broadcast mark to go live, a camera for OBS's virtual camera.
    const rec = h("button", { type: "button", class: "ibtn air rec" + (OB.recording ? " on" : "") + (OB.recPaused ? " paused" : ""), "aria-pressed": String(!!OB.recording), "aria-label": "Record",
      title: OB.recording ? (OB.recPaused ? "Recording is paused. Click to stop." : "Recording. Click to stop.") : "Start recording", onclick: () => toggle("record", OB.recording, "recording") }, icon("record"));
    const parts = [rec];
    if (OB.recording) parts.push(iconButton(OB.recPaused ? "play" : "pause", OB.recPaused ? "Resume recording" : "Pause recording", () => obsDo("recpause")));
    parts.push(h("button", { type: "button", class: "ibtn air live" + (OB.streaming ? " on" : ""), "aria-pressed": String(!!OB.streaming), "aria-label": "Go live", title: OB.streaming ? "Live. Click to stop streaming." : "Start streaming", onclick: () => toggle("stream", OB.streaming, "streaming") }, icon("broadcast")));
    parts.push(h("button", { type: "button", class: "ibtn air cam" + (OB.vcam ? " on" : ""), "aria-pressed": String(!!OB.vcam), "aria-label": "Virtual camera", title: OB.vcam ? "Virtual camera is on" : "Start the virtual camera", onclick: () => obsDo("vcam") }, icon("camera")));
    box = h("div", { class: "air-box", role: "group", "aria-label": "OBS" }, ...parts);
    return box;
  }
  /** OBS: scenes and the main buttons. full adds the sources in the scene and the audio inputs. */
  function obsPanel(full) {
    if (!OB) { load(); return h("div", { class: "st-empty", text: "Loading..." }); }
    if (!OB.enabled) return setup("OBS control is off.", "obs");
    if (!OB.connected) return setup(`OBS: ${OB.status || "not connected"}. Open OBS, or check the password.`, "obs", "OBS settings");
    const scenes = h("div", { class: "st-chips", role: "group", "aria-label": "Scenes" }, ...(OB.scenes || []).map((x) => h("button", { class: "chipbtn" + (x === OB.scene ? " on" : ""), "aria-pressed": String(x === OB.scene), onclick: () => obsDo("scene", { scene: x }), text: x })));
    const ctl = h("div", { class: "st-chips" },
      h("button", { class: "chipbtn rec" + (OB.recording ? " on" : ""), onclick: () => obsToggle("record", OB.recording, "recording") }, h("i", { class: "rdot" }), OB.recording ? "Stop recording" : "Record"),
      OB.recording ? h("button", { class: "chipbtn" + (OB.recPaused ? " on" : ""), onclick: () => obsDo("recpause") }, OB.recPaused ? "Resume" : "Pause") : null,
      h("button", { class: "chipbtn live" + (OB.streaming ? " on" : ""), onclick: () => obsToggle("stream", OB.streaming, "streaming") }, OB.streaming ? "Stop stream" : "Go live"),
      h("button", { class: "chipbtn" + (OB.vcam ? " on" : ""), onclick: () => obsDo("vcam") }, "Virtual cam"),
      full ? h("button", { class: "chipbtn" + (OB.replay ? " on" : ""), onclick: () => obsDo("replay") }, "Replay buffer") : null,
      full && OB.replay ? h("button", { class: "chipbtn", onclick: () => obsDo("replaysave") }, "Save replay") : null);
    const out = [h("div", { class: "st-k", text: "Scenes" }), scenes, h("div", { class: "st-k", text: "Controls" }), ctl];
    if (full) {
      const items = (OB.sources || {})[OB.scene] || [];
      out.push(h("div", { class: "st-k", text: OB.scene ? `In ${OB.scene}` : "Sources" }),
        items.length ? h("div", { class: "st-list" }, ...items.map((it) => h("div", { class: "st-li" }, h("span", { text: it.name }),
          h("button", { class: "chipbtn sm" + (it.enabled ? " on" : ""), "aria-pressed": String(!!it.enabled), onclick: () => obsDo("source", { scene: OB.scene, source: it.name }) }, it.enabled ? "Shown" : "Hidden")))) : h("div", { class: "st-empty", text: "No sources in this scene" }));
      const aud = (OB.inputs || []).filter((x) => x.audio);
      if (aud.length) out.push(h("div", { class: "st-k", text: "Audio in OBS" }), h("div", { class: "st-list" }, ...aud.map((x) => h("div", { class: "st-li" }, h("span", { text: x.name }),
        h("button", { class: "chipbtn sm" + (x.muted ? " bad" : " on"), "aria-pressed": String(!x.muted), onclick: () => obsDo("mute", { input: x.name }) }, x.muted ? "Muted" : "On")))));
    }
    return h("div", { class: "st-obs" }, ...out);
  }
  /** Lights: every ticked light (and All lights) with on/off, brightness and warmth. Values update in place. */
  function lightsPanel() {
    if (!LT) { load(); return h("div", { class: "st-empty", text: "Loading..." }); }
    const list = ticked();
    if (!list.length) return setup(LT.enabled ? "Tick the lights to control in Settings." : "Key Light control is off.", "lights");
    return h("div", { class: "lt-win st-lights" }, list.length > 1 ? lightRow(allLook(list), true) : null, ...list.map((l) => lightRow(l, false)));
  }
  function updateLights(root) {
    const list = ticked();
    const look = (id) => (id === "all" ? allLook(list) : list.find((l) => l.id === id));
    for (const row of root.querySelectorAll(".lt-light")) {
      const l = look(row.dataset.id);
      if (!l) continue;
      row.classList.toggle("on", !!l.power);
      const sw = row.querySelector(".sw");
      if (sw && sw.checked !== !!l.power) sw.checked = !!l.power;
      for (const [cls, key, unit] of [["bri", "bri", "%"], ["temp", "kelvin", "K"]]) {
        const sl = row.querySelector(".lt-slider." + cls);
        if (sl && !sl.dataset.drag && document.activeElement !== sl) sl.value = String(l[key]);
        const val = sl && sl.parentNode.querySelector(".lt-val");
        if (val) val.textContent = `${sl.dataset.drag ? sl.value : l[key]}${unit}`;
      }
    }
  }
  // ---- camera panel (Studio page, Home) ----
  // Modelled on what the better camera apps do (OBSBOT Center, Insta360 Link Controller, Windows 11's camera page):
  // the picture first; aim it by dragging, zoom with the wheel, double-click to centre; saved looks and positions are
  // one click; settings are grouped by what they change, show the camera's real value, and can each be put back.
  const GROUPS = [["Light", "sun", ["exposure", "brightness", "backlight", "gain", "iris"]], ["Color", "palette", ["whitebalance", "saturation", "hue"]],
    ["Focus", "focus", ["focus"]], ["Detail", "aperture", ["contrast", "sharpness", "gamma"]]];
  let readTimer = 0;
  /** While a camera panel is on screen, ask the camera for its real values every 1.5 s (auto exposure and the
   *  camera's own buttons change them too). Stops by itself once the panel is gone. */
  function keepReading(id) {
    jm("cams.read", { id });
    clearInterval(readTimer);
    readTimer = setInterval(() => {
      const el = document.querySelector(`.st-cam[data-cam="${CSS.escape(id)}"], .spage[data-tab="cams"]`);
      if (!el || document.hidden) { if (!el) clearInterval(readTimer); return; }
      call({ cmd: "cams.read", id });
    }, 1500);
  }
  /** The aiming pad: the preview when it's on, a framing grid when it's off. Drag to pan and tilt, wheel to zoom. */
  function aimPad(c, inner) {
    const ctrl = (k) => c.ctrls.find((x) => x.key === k);
    const pan = ctrl("pan"), tilt = ctrl("tilt"), zoom = ctrl("zoom");
    const pad = h("div", { class: "cam-pad" + (pan || tilt ? " aim" : ""), tabindex: "0", role: "application",
      "aria-label": "Camera view. Drag or use the arrow keys to aim, scroll or plus and minus to zoom, Home or double-click to centre." }, inner);
    if (!pan && !tilt && !zoom) return pad;
    let start = null, lastSend = 0, wheelAt = 0;
    const send = (key, v, final) => {
      const x = ctrl(key);
      if (!x) return;
      x.value = Math.round(Math.max(x.min, Math.min(x.max, v)));
      const now = performance.now();
      if (final || now - lastSend > 60) { lastSend = now; call({ cmd: "cams.set", id: c.id, key, value: x.value, auto: false }); }
    };
    pad.addEventListener("pointerdown", (e) => {
      if (e.button !== 0 || e.target.closest("button, input, select")) return;
      pad.setPointerCapture(e.pointerId);
      start = { x: e.clientX, y: e.clientY, pan: pan && pan.value, tilt: tilt && tilt.value, w: pad.clientWidth, hh: pad.clientHeight };
      pad.classList.add("drag");
    });
    pad.addEventListener("pointermove", (e) => {
      if (!start) return;
      // A drag across the whole view turns the camera through about a third of its range: fine control, no overshoot.
      if (pan) send("pan", start.pan + ((e.clientX - start.x) / start.w) * (pan.max - pan.min) / 3);
      if (tilt) send("tilt", start.tilt - ((e.clientY - start.y) / start.hh) * (tilt.max - tilt.min) / 3);
    });
    const end = (e) => { if (!start) return; start = null; pad.classList.remove("drag"); if (pan) send("pan", pan.value, true); if (tilt) send("tilt", tilt.value, true); };
    pad.addEventListener("pointerup", end);
    pad.addEventListener("pointercancel", end);
    pad.addEventListener("dblclick", (e) => { if (!e.target.closest("button")) jm("cams.home", { id: c.id }); });
    pad.addEventListener("wheel", (e) => {
      if (!zoom) return;
      e.preventDefault();
      const now = performance.now();
      if (now - wheelAt < 45) return;
      wheelAt = now;
      call({ cmd: "cams.step", id: c.id, key: "zoom", delta: e.deltaY < 0 ? 1 : -1 });
    }, { passive: false });
    pad.addEventListener("keydown", (e) => {
      const k = { ArrowLeft: ["pan", -2], ArrowRight: ["pan", 2], ArrowUp: ["tilt", 2], ArrowDown: ["tilt", -2], "+": ["zoom", 2], "=": ["zoom", 2], "-": ["zoom", -2] }[e.key];
      if (k && ctrl(k[0])) { e.preventDefault(); call({ cmd: "cams.step", id: c.id, key: k[0], delta: k[1] }); }
      else if (e.key === "Home") { e.preventDefault(); jm("cams.home", { id: c.id }); }
    });
    return pad;
  }
  /** A settings section that folds open and closed (remembered per section). */
  function camGroup(name, ic, rows) {
    const key = "camOpen." + name;
    const d = h("details", { class: "cam-group" }, h("summary", {}, icon(ic), h("span", { text: name }), h("span", { class: "grow" }), icon("chev")), ...rows);
    d.open = ui.pref.get(key, name !== "More");
    d.addEventListener("toggle", () => ui.pref.set(key, d.open));
    return d;
  }
  /** Camera: looks, positions, AI tracking. full adds the picture (preview or aiming pad) and the grouped settings. */
  function camPanel(full) {
    if (!CM) { load(); return h("div", { class: "st-empty", text: "Loading..." }); }
    const c = selectedCam();
    if (!CM.enabled || !c) return setup(!CM.enabled ? "Camera control is off." : "Tick a camera to control in Settings.", "cams");
    keepReading(c.id);
    const pick = tickedCams().filter((x) => x.present);
    const has = (k) => c.ctrls.some((x) => x.key === k);
    const out = [];
    const top = h("div", { class: "cam-top" },
      pick.length > 1 ? dropdown(pick.map((x) => ({ value: x.id, text: x.name })), c.id, (v) => { camSel = v; ui.pref.set("camSel", v); ui.changed(); }, { label: "Camera", cls: "st-campick" }) : h("b", { class: "cam-name", text: c.name }),
      h("span", { class: "grow" }),
      full ? button("Reset all", () => confirmBox(`Put every setting on ${c.name} back to the camera's defaults?`, "Automatic wherever the camera can be.", "Reset", () => jm("cams.reset", { id: c.id })), { appearance: "subtle", ic: "back" }) : null);
    out.push(top);
    if (full) {
      // The picture: preview (remembered on) or the aiming pad, with positions and zoom on top of it.
      const want = ui.pref.get("camPreview", false);
      let inner;
      if (preview && preview.camId === c.id && preview.video) inner = [preview.video];
      else {
        inner = [h("div", { class: "cam-grid" }, h("i"), h("i"), h("i"), h("i"))];
        if (want) queueMicrotask(() => { const pv = document.querySelector(`.st-cam[data-cam="${CSS.escape(c.id)}"] .cam-pad`); if (pv && !preview) startPreview(c, pv, true); });
      }
      const pad = aimPad(c, inner);
      const zoom = c.ctrls.find((x) => x.key === "zoom");
      const over = h("div", { class: "cam-over" },
        h("div", { class: "cam-pos" }, ...c.positions.map((p) => h("button", { class: "chipbtn sm glass", title: `Go to ${p.name}`, onclick: () => jm("cams.pos.go", { id: c.id, pos: p.id }), text: p.name })),
          has("pan") || has("tilt") || has("zoom") ? h("button", { class: "chipbtn sm glass", title: "Save where the camera points now", onclick: () => askName("Save this position", "Position name", "", (name) => jm("cams.pos.save", { id: c.id, name }).then((r) => r.ok && load())) }, icon("plus"), "Position") : null),
        h("div", { class: "cam-tools" },
          has("pan") || has("tilt") || has("zoom") ? iconButton("home", "Centre and zoom out (double-click the picture)", () => jm("cams.home", { id: c.id }), { appearance: "subtle" }) : null,
          preview && preview.camId === c.id ? iconButton("eyeoff", "Hide preview", () => { ui.pref.set("camPreview", false); stopPreview(); ui.changed(); }, { appearance: "subtle" })
            : iconButton("eye", "Show the preview", () => { ui.pref.set("camPreview", true); startPreview(c, pad, true); }, { appearance: "subtle" })),
        zoom ? h("div", { class: "cam-zoom" }, iconButton("plus", "Zoom in", () => jm("cams.step", { id: c.id, key: "zoom", delta: 3 }), { appearance: "subtle" }),
          (() => { const z = h("input", { type: "range", class: "cam-slider zoomv", min: String(zoom.min), max: String(zoom.max), step: String(zoom.step || 1), "aria-label": "Zoom", "data-key": "zoom" }); z.value = String(zoom.value);
            let t = 0; z.addEventListener("input", () => { clearTimeout(t); t = setTimeout(() => call({ cmd: "cams.set", id: c.id, key: "zoom", value: Number(z.value), auto: false }), 40); });
            z.addEventListener("pointerdown", () => (z.dataset.drag = "1")); z.addEventListener("pointerup", () => delete z.dataset.drag); return z; })(),
          iconButton("zoomout", "Zoom out", () => jm("cams.step", { id: c.id, key: "zoom", delta: -3 }), { appearance: "subtle" })) : null,
        has("pan") || has("tilt") ? h("div", { class: "cam-hint", text: "Drag to aim, scroll to zoom" }) : null);
      pad.append(over);
      out.push(pad);
    }
    // Looks: one click; the starred one goes back on by itself when the camera is plugged in.
    out.push(h("div", { class: "st-k" }, "Looks", h("span", { class: "grow" })), h("div", { class: "st-chips" },
      ...c.looks.map((l) => h("span", { class: "lookchip" + (c.keep === l.id ? " keep" : "") },
        h("button", { class: "chipbtn", title: `Apply ${l.name}`, onclick: () => jm("cams.look.apply", { id: c.id, look: l.id }), text: l.name }),
        full ? h("button", { class: "chipbtn star", "aria-pressed": String(c.keep === l.id), title: c.keep === l.id ? `${l.name} goes back on whenever the camera is plugged in. Click to stop.` : `Always put ${l.name} back when the camera is plugged in`,
          onclick: () => jm("cams.keep", { id: c.id, look: c.keep === l.id ? "" : l.id }).then(() => load()) }, icon("star")) : null)),
      h("button", { class: "chipbtn ghost", title: "Save the current settings as a look", onclick: () => askName("Save this look", "Look name", "", (name) => jm("cams.look.save", { id: c.id, name }).then((r) => r.ok && load())) }, icon("plus"), "Save look")));
    if (!full && c.positions.length) out.push(h("div", { class: "st-k", text: "Positions" }), h("div", { class: "st-chips" },
      ...c.positions.map((p) => h("button", { class: "chipbtn", title: `Go to ${p.name}`, onclick: () => jm("cams.pos.go", { id: c.id, pos: p.id }), text: p.name })),
      h("button", { class: "chipbtn", title: "Centre and zoom out", onclick: () => jm("cams.home", { id: c.id }) }, icon("home"), "Home")));
    // OBSBOT extras
    const fam = obsbotFamily(c.name), ob = CM.obsbot || {};
    if (fam && ob.enabled) {
      const send = (what, value) => jm("cams.obsbot", { id: c.id, what, value });
      const now = ((ob.modes || {})[c.name + "#on"]) || 0;
      if (fam === "tiny") out.push(h("div", { class: "st-k", text: "AI tracking" }), h("div", { class: "seg", role: "radiogroup", "aria-label": "AI tracking" },
        ...AI_MODES.map((t, i) => h("button", { class: "segbtn" + (now === i ? " on" : ""), role: "radio", "aria-checked": String(now === i), onclick: () => send("aimode", i), text: t }))),
        full && now ? h("div", { class: "st-k", text: "Tracking style" }) : null,
        full && now ? h("div", { class: "seg", role: "group", "aria-label": "Tracking style" }, ...TRACK_STYLES.map((t, i) => h("button", { class: "segbtn", onclick: () => send("style", i), text: t }))) : null);
      if (fam === "meet") out.push(h("div", { class: "st-k", text: "Auto framing" }), h("div", { class: "seg", role: "radiogroup", "aria-label": "Auto framing" }, ...FRAMING.map((t, i) => h("button", { class: "segbtn", role: "radio", onclick: () => send("framing", i), text: t }))));
      if (full) out.push(h("div", { class: "st-chips" }, button("Sleep", () => send("sleep", 1), { ic: "moon", appearance: "subtle" }), button("Wake", () => send("sleep", 0), { ic: "sun", appearance: "subtle" })));
    } else if (fam && full) out.push(h("div", { class: "hint", text: "AI tracking: switch on Use OBSBOT Center in Settings > Cameras." }));
    if (!full) return h("div", { class: "st-cam", "data-cam": c.id }, ...out);
    // Settings, grouped by what they change
    const groups = GROUPS.map(([name, ic, keys]) => {
      const rows = keys.map((k) => c.ctrls.find((x) => x.key === k)).filter(Boolean).map((x) => camRow(c, x));
      return rows.length ? camGroup(name, ic, rows) : null;
    }).filter(Boolean);
    const extra = c.ctrls.filter((x) => !PTZ.includes(x.key) && !GROUPS.some(([, , ks]) => ks.includes(x.key)));
    if (extra.length) groups.push(camGroup("More", "adjust", extra.map((x) => camRow(c, x))));
    return h("div", { class: "st-cam full", "data-cam": c.id },
      h("div", { class: "cam-l" }, ...out),
      h("div", { class: "cam-r" }, groups.length ? groups : h("div", { class: "st-empty", text: "This camera has no picture settings." }),
        h("div", { class: "hint", text: "Double-click a slider to put it back. Values follow the camera, even when it changes them itself." })));
  }
  /** Picture sliders on the Studio page follow the camera without a rebuild. */
  function updateCams(root) { const c = selectedCam(); if (c) syncCamRows(root, c); }
  /** What the Home and Studio pages show, minus values that update in place (so sliders keep their drag). */
  function shape() {
    return JSON.stringify([LT && [LT.enabled, LT.lights.map((l) => [l.id, l.name, l.ticked, l.present])],
      OB && [OB.enabled, OB.connected, OB.status, OB.scenes, OB.scene, OB.recording, OB.recPaused, OB.streaming, OB.vcam, OB.replay, OB.sources, OB.inputs],
      CM && [CM.enabled, camSel, CM.cams.map((x) => [x.id, x.name, x.ticked, x.present, x.keep, x.looks, x.positions, x.ctrls.map((y) => y.key)]), CM.obsbot && [CM.obsbot.enabled, CM.obsbot.modes]], !!preview]);
  }

  return { load, setLights, setObs, setCams, lightsPage, obsPage, camPage, openLights, lightsButton, lights: () => LT, obs: () => OB, cams: () => CM,
    onAir, obsPanel, lightsPanel, updateLights, camPanel, updateCams, shape };
}

// ---------------------------------------------------------------------------------------------- preview mode
/** Stand-ins for the engine's lights.* and obs.* commands, so the pages work in a plain browser. */
export function mockStudio(emit) {
  const lt = { enabled: false, scanning: false, addError: "", lights: [
    { id: "CW12A1", name: "Key Light Air", product: "Elgato Key Light Air", host: "192.168.1.20", ticked: false, present: true, power: true, bri: 40, kelvin: 4700 },
    { id: "CW12B2", name: "Key Light Air 2", product: "Elgato Key Light Air", host: "192.168.1.21", ticked: false, present: true, power: false, bri: 25, kelvin: 3200 }] };
  const ob = { enabled: false, sendMixes: false, plugin: "notInstalled", port: 4455, hasPassword: false, connected: false, status: "Off", version: "",
    scenes: [], scene: "", recording: false, recPaused: false, streaming: false, vcam: false, replay: false, inputs: [], sources: {} };
  const connect = () => {
    Object.assign(ob, { connected: true, status: "Connected", version: "31.1.2", scenes: ["Game", "Just Chatting", "BRB"], scene: "Game",
      inputs: [{ name: "Mic/Aux", audio: true, muted: false }, { name: "Desktop Audio", audio: true, muted: false }, { name: "Webcam", audio: false, muted: false }],
      sources: { Game: [{ name: "Webcam", enabled: true }, { name: "Game Capture", enabled: true }], "Just Chatting": [{ name: "Webcam", enabled: true }], BRB: [] } });
  };
  const ctl = (key, min, max, def, canAuto) => ({ key, min, max, step: 1, def, value: def, canAuto, isAuto: canAuto });
  const cm = { enabled: false, cams: [
    { id: "\\\\?\\usb#vid_6e30&pid_fef3#tiny2lite", name: "OBSBOT Tiny 2 Lite StreamCamera", present: true, ticked: false, keep: "", looks: [], positions: [],
      ctrls: [ctl("brightness", 0, 100, 50, false), ctl("contrast", 0, 100, 50, false), ctl("saturation", 0, 100, 50, false), ctl("whitebalance", 2000, 10000, 5000, true),
        ctl("exposure", -11, -2, -6, true), ctl("focus", 0, 100, 40, true), ctl("zoom", 100, 400, 100, false), ctl("pan", -129, 129, 0, false), ctl("tilt", -59, 59, 0, false)] },
    { id: "\\\\?\\usb#vid_6e30&pid_fef8#meetflip", name: "OBSBOT Meet Flip", present: true, ticked: false, keep: "", looks: [], positions: [],
      ctrls: [ctl("brightness", 0, 255, 128, false), ctl("zoom", 0, 100, 0, false)] }] };
  let nid = 0;
  const obb = { enabled: false, port: 16284, connected: false, status: "Off", sleeping: false, slots: ["", "", "", ""], modes: {} };
  const cv = () => ({ ok: true, ...JSON.parse(JSON.stringify(cm)), obsbot: JSON.parse(JSON.stringify(obb)) });
  const lv = () => ({ ok: true, ...JSON.parse(JSON.stringify(lt)) });
  const ov = () => ({ ok: true, ...JSON.parse(JSON.stringify(ob)) });
  const later = (ev, f) => setTimeout(() => emit && emit(ev, f()), 0);
  return function call(r) {
    switch (r.cmd) {
      case "lights.view": return lv();
      case "lights.enable": lt.enabled = !!r.on; return lv();
      case "lights.scan": return lv();
      case "lights.add": lt.addError = `No light answered at ${r.host}`; return lv();
      case "lights.light": { const l = lt.lights.find((x) => x.id === r.id); if ("on" in r) l.ticked = !!r.on; if (r.name) l.name = r.name; return lv(); }
      case "lights.forget": lt.lights = lt.lights.filter((x) => x.id !== r.id); return lv();
      case "lights.identify": return { ok: true };
      case "lights.set": {
        const list = lt.lights.filter((l) => l.ticked && (r.id === "all" || l.id === r.id));
        const anyOn = list.some((l) => l.power);
        for (const l of list) {
          if (r.power === "toggle") l.power = !anyOn; else if (typeof r.power === "boolean") l.power = r.power;
          if ("bri" in r) l.bri = Math.max(1, Math.min(100, r.bri));
          if ("kelvin" in r) l.kelvin = Math.max(KMIN, Math.min(KMAX, r.kelvin));
        }
        later("lights.view", lv);
        return { ok: true };
      }
      case "cams.view": return cv();
      case "cams.enable": cm.enabled = !!r.on; return cv();
      case "cams.cam": { const c = cm.cams.find((x) => x.id === r.id); if (!c) return { ok: false, error: "Unknown camera" }; if ("on" in r) c.ticked = !!r.on; return cv(); }
      case "cams.read": return { ok: true };
      case "cams.obsbot.settings":
        if ("enabled" in r) Object.assign(obb, { enabled: !!r.enabled, connected: !!r.enabled, status: r.enabled ? "Connected to OBSBOT Center" : "Off", slots: ["OBSBOT Tiny 2 Lite", "OBSBOT Meet Flip", "", ""] });
        if ("port" in r) obb.port = r.port;
        later("cams.view", cv);
        return { ok: true, ...JSON.parse(JSON.stringify(obb)) };
      case "cams.obsbot": {
        const c = cm.cams.find((x) => x.id === r.id);
        if (!obb.enabled) return { ok: false, error: "OBSBOT extras are off" };
        if (r.what === "aimode") obb.modes[c.name + "#on"] = r.value;
        if (r.what === "sleep") obb.sleeping = r.value === 1;
        later("cams.view", cv);
        return { ok: true };
      }
      case "cams.set": case "cams.step": case "cams.home": case "cams.reset": case "cams.look.save": case "cams.look.apply": case "cams.look.remove":
      case "cams.keep": case "cams.pos.save": case "cams.pos.go": case "cams.pos.remove": {
        const c = cm.cams.find((x) => x.id === r.id);
        if (!c || !c.ticked) return { ok: false, error: "Tick this camera in Settings > Cameras first" };
        const x = c.ctrls.find((y) => y.key === r.key);
        if (r.cmd === "cams.set" && x) { x.value = Math.max(x.min, Math.min(x.max, r.value)); x.isAuto = !!r.auto && x.canAuto; }
        if (r.cmd === "cams.step" && x) x.value = Math.max(x.min, Math.min(x.max, x.value + r.delta * Math.max(1, Math.round((x.max - x.min) / 50))));
        if (r.cmd === "cams.reset") c.ctrls.forEach((y) => { y.value = y.def; y.isAuto = y.canAuto; });
        if (r.cmd === "cams.look.save") { const id = "lk" + ++nid; c.looks.push({ id, name: r.name }); later("cams.view", cv); return { ok: true, look: id }; }
        if (r.cmd === "cams.pos.save") { const id = "ps" + ++nid; c.positions.push({ id, name: r.name }); later("cams.view", cv); return { ok: true, pos: id }; }
        if (r.cmd === "cams.look.remove") c.looks = c.looks.filter((l) => l.id !== r.look);
        if (r.cmd === "cams.pos.remove") c.positions = c.positions.filter((p) => p.id !== r.pos);
        if (r.cmd === "cams.keep") c.keep = r.look || "";
        later("cams.view", cv);
        return { ok: true };
      }
      case "obs.view": return ov();
      case "obs.settings":
        if ("enabled" in r) { ob.enabled = !!r.enabled; if (ob.enabled) connect(); else Object.assign(ob, { connected: false, status: "Off" }); }
        if ("sendMixes" in r) ob.sendMixes = !!r.sendMixes;
        if (r.password) ob.hasPassword = true;
        if (r.clearPassword) ob.hasPassword = false;
        if ("port" in r) ob.port = r.port;
        return ov();
      case "obs.plugin": ob.plugin = r.remove ? "notInstalled" : "installed"; return { ok: true };
      case "obs.do": {
        if (!ob.connected) return { ok: false, error: "OBS isn't connected" };
        if (r.what === "scene") ob.scene = r.scene;
        if (r.what === "record") ob.recording = !ob.recording;
        if (r.what === "stream") ob.streaming = !ob.streaming;
        later("obs.view", ov);
        return { ok: true };
      }
      default: return { ok: false, error: "Unknown" };
    }
  };
}
