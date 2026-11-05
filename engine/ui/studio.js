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

  const typing = () => { const a = document.activeElement; return !!a && !!a.closest && !!a.closest(".spage") && /INPUT|TEXTAREA|FLUENT-TEXT-INPUT/.test(a.tagName); };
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
      const sw = row.querySelector("fluent-switch");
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
    return h("fluent-button", { appearance: "subtle", size: "small", class: "ltbtn" + (on ? " on" : ""), title: "Lights", onclick: openLights }, icon("bulb", "start"), "Lights");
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
    const pick = tickedCams().filter((x) => x.present);
    const head = pick.length > 1 ? srow("Camera", "", dropdown(pick.map((x) => ({ value: x.id, text: x.name })), c.id, (v) => { camSel = v; ui.pref.set("camSel", v); ui.rerender(); }, { label: "Camera" })) : null;
    // Preview (your camera, in this window only).
    const pv = h("div", { class: "cam-pv" });
    if (preview && preview.camId === c.id && preview.video) pv.append(preview.video, previewBar());
    else pv.append(h("div", { class: "cam-pvoff" }, icon("camera"), button("Show preview", () => startPreview(c, pv), { ic: "eye" })));
    const pic = c.ctrls.filter((x) => !PTZ.includes(x.key));
    const ptz = c.ctrls.filter((x) => PTZ.includes(x.key));
    const looks = c.looks.map((l) => srow(l.name, c.keep === l.id ? "Put back whenever this camera is plugged in" : "",
      h("div", { class: "row-flex" },
        button("Apply", () => jm("cams.look.apply", { id: c.id, look: l.id }), { appearance: "primary" }),
        button(c.keep === l.id ? "Always used" : "Always use", () => jm("cams.keep", { id: c.id, look: c.keep === l.id ? "" : l.id }).then(() => load()), { appearance: c.keep === l.id ? "secondary" : "subtle" }),
        iconButton("trash", "Remove look", () => jm("cams.look.remove", { id: c.id, look: l.id }).then(() => load())))));
    const positions = c.positions.map((p) => srow(p.name, "", h("div", { class: "row-flex" },
      button("Go", () => jm("cams.pos.go", { id: c.id, pos: p.id }), { appearance: "primary" }),
      iconButton("trash", "Remove position", () => jm("cams.pos.remove", { id: c.id, pos: p.id }).then(() => load())))));
    out.push(sgroup(c.name, head, h("div", { class: "cam-top" }, pv)),
      pic.length ? sgroup("Picture", ...pic.map((x) => camRow(c, x)),
        srow("Defaults", "", button("Reset to the camera's defaults", () => jm("cams.reset", { id: c.id }), { appearance: "subtle" }))) : null,
      ptz.length ? sgroup("Pan, tilt and zoom", ...ptz.map((x) => camRow(c, x)), ...positions,
        srow("Home", "", button("Home", () => jm("cams.home", { id: c.id }), { ic: "home" })),
        nameRow("Save this position", "Position name", "Save position", (name) => jm("cams.pos.save", { id: c.id, name }))) : null,
      sgroup("Looks", ...looks, nameRow(looks.length ? "Save another look" : "Save this look", "Look name", "Save look", (name) => jm("cams.look.save", { id: c.id, name }))),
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
      const now = ((ob.modes || {})[c.name + "#on"]) || 0;
      if (fam === "tiny")
        rows.push(srow("AI tracking", "", dropdown(AI_MODES.map((t, i) => ({ value: String(i), text: t })), String(now), (v) => send("aimode", Number(v)), { label: "AI tracking" })),
          srow("Tracking style", "", dropdown(TRACK_STYLES.map((t, i) => ({ value: String(i), text: t })), "1", (v) => send("style", Number(v)), { label: "Tracking style" })));
      if (fam === "meet") rows.push(srow("Auto framing", "", dropdown(FRAMING.map((t, i) => ({ value: String(i), text: t })), "0", (v) => send("framing", Number(v)), { label: "Auto framing" })));
      rows.push(srow("Sleep", "", h("div", { class: "row-flex" }, button("Sleep", () => send("sleep", 1), { ic: "moon" }), button("Wake", () => send("sleep", 0), { ic: "sun" }))));
    }
    return sgroup("OBSBOT extras", ...rows);
  }
  /** A name box and a button, right in the page (a pop-up would close Settings). */
  function nameRow(label, placeholder, verb, save) {
    const input = textInput({ placeholder, label: placeholder, maxlength: 40, onenter: () => go() });
    const go = async () => { const v = String(input.value || "").trim(); if (!v) return; const r = await save(v); if (r && r.ok) { input.value = ""; load(); } };
    return srow(label, "", h("div", { class: "row-flex" }, input, button(verb, go, { ic: "plus" })), { wide: true });
  }
  function camRow(c, x) {
    const el = h("input", { type: "range", min: String(x.min), max: String(x.max), step: String(x.step || 1), value: String(x.value), class: "cam-slider", "aria-label": camLabel(x.key), disabled: x.isAuto ? "" : null });
    const val = h("span", { class: "cam-val", text: String(x.value) });
    let t = 0;
    const send = () => call({ cmd: "cams.set", id: c.id, key: x.key, value: Number(el.value), auto: false });
    el.addEventListener("pointerdown", () => (el.dataset.drag = "1"));
    el.addEventListener("pointerup", () => delete el.dataset.drag);
    el.addEventListener("input", () => { val.textContent = el.value; clearTimeout(t); t = setTimeout(send, 40); });
    el.addEventListener("change", () => { delete el.dataset.drag; send(); });
    const auto = x.canAuto ? h("label", { class: "cam-auto" }, h("input", { type: "checkbox", checked: x.isAuto ? "" : null, "aria-label": `Automatic ${camLabel(x.key)}`,
      onchange: (e) => { el.disabled = e.target.checked; call({ cmd: "cams.set", id: c.id, key: x.key, value: Number(el.value), auto: e.target.checked }); } }), "Auto") : h("span");
    return h("div", { class: "srow cam-row", "data-key": x.key }, h("div", { class: "sname", text: camLabel(x.key) }), h("div", { class: "cam-ctl" }, el, val, auto));
  }
  /** Values changed (from here, a deck key or the camera): move the sliders without rebuilding the page. */
  function updateCamPage() {
    const c = selectedCam();
    const page = document.querySelector('.spage[data-tab="cams"]');
    if (!c || !page) return;
    for (const row of page.querySelectorAll(".cam-row")) {
      const x = c.ctrls.find((y) => y.key === row.dataset.key);
      const el = row.querySelector(".cam-slider"), val = row.querySelector(".cam-val"), au = row.querySelector(".cam-auto input");
      if (!x || !el) continue;
      if (!el.dataset.drag && document.activeElement !== el) { el.value = String(x.value); val.textContent = String(x.value); }
      el.disabled = !!x.isAuto;
      if (au) au.checked = !!x.isAuto;
    }
  }
  async function startPreview(c, box) {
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
      box.replaceChildren(video, previewBar());
      // Stop the camera as soon as the preview isn't on screen.
      const watch = setInterval(() => { if (!video.isConnected) { clearInterval(watch); if (preview && preview.video === video) stopPreview(); } }, 1000);
    } catch (e) {
      toast(e && e.name === "NotAllowedError" ? "Jimmy Mixer wasn't allowed to use the camera" : "The camera didn't start (another app may have it)", true);
    }
  }
  function previewBar() { return h("div", { class: "cam-pvbar" }, iconButton("x", "Hide preview", () => { stopPreview(); ui.rerender(); })); }
  function stopPreview() {
    if (preview && preview.stream) preview.stream.getTracks().forEach((t) => t.stop());
    preview = null;
  }

  return { load, setLights, setObs, setCams, lightsPage, obsPage, camPage, openLights, lightsButton, lights: () => LT, obs: () => OB, cams: () => CM };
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
