// Lights and OBS: the Settings pages, the quick Lights window, and stand-ins for previews and layout tests.
// Rule for this file: text from the engine (light names, OBS scene names) is only ever set with textContent.

const KMIN = 2900, KMAX = 7000;

export function studio(ui) {
  const { h, icon, button, iconButton, dropdown, fswitch, textInput, toast, modal, closeModal, actions, call, jm, srow, sgroup, askName, confirmBox } = ui;
  let LT = null; // lights view from the engine
  let OB = null; // OBS view from the engine
  let lightsWin = null; // the quick Lights window, while open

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
    const [l, o] = await Promise.all([call({ cmd: "lights.view" }), call({ cmd: "obs.view" })]);
    if (l && l.ok) setLights(l);
    if (o && o.ok) setObs(o);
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

  return { load, setLights, setObs, lightsPage, obsPage, openLights, lightsButton, lights: () => LT, obs: () => OB };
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
