// Property inspector: pick the channel, mix and preset for a Jimmy Mixer key or dial.
// Uses the Stream Deck property inspector protocol directly (no external libraries).
let ws = null, uuid = "", action = "", settings = {};
const $ = (id) => document.getElementById(id);
const kind = () => action.split(".").pop(); // volume | mute | preset | effects
function show() {
  const k = kind();
  $("rowChannel").classList.toggle("hidden", !["volume", "mute", "effects"].includes(k));
  $("rowMix").classList.toggle("hidden", !["volume", "mute"].includes(k));
  $("rowStep").classList.toggle("hidden", k !== "volume");
  $("rowPreset").classList.toggle("hidden", k !== "preset");
}
function fill(sel, items, value, extra) {
  sel.replaceChildren();
  for (const it of [...(extra || []), ...items]) {
    const o = document.createElement("option");
    o.value = it.value;
    o.textContent = it.label; // text only, never HTML
    sel.append(o);
  }
  if (value && [...sel.options].some((o) => o.value === value)) sel.value = value;
}
function save() {
  settings = { ...settings, channel: $("channel").value, mix: $("mix").value, step: $("step").value, preset: $("preset").value };
  ws && ws.send(JSON.stringify({ event: "setSettings", context: uuid, payload: settings }));
}
for (const id of ["channel", "mix", "step", "preset"]) $(id).addEventListener("change", save);
// Called by Stream Deck when the inspector opens.
window.connectElgatoStreamDeckSocket = (port, piUuid, registerEvent, info, actionInfo) => {
  uuid = piUuid;
  const ai = JSON.parse(actionInfo);
  action = ai.action;
  settings = (ai.payload && ai.payload.settings) || {};
  show();
  ws = new WebSocket("ws://127.0.0.1:" + Number(port));
  ws.onopen = () => {
    ws.send(JSON.stringify({ event: registerEvent, uuid: piUuid }));
    ws.send(JSON.stringify({ event: "sendToPlugin", action, context: piUuid, payload: { event: "lists" } }));
  };
  ws.onmessage = (m) => {
    let msg;
    try { msg = JSON.parse(m.data); } catch { return; }
    if (msg.event !== "sendToPropertyInspector" || !msg.payload || msg.payload.event !== "lists") return;
    const p = msg.payload;
    const k = kind();
    fill($("channel"), p.channels || [], settings.channel, k === "volume" ? [{ value: "__master", label: "Mix output (master)" }] : []);
    fill($("mix"), p.mixes || [], settings.mix || (k === "mute" ? "all" : "monitor"), k === "mute" ? [{ value: "all", label: "Everywhere" }] : []);
    fill($("preset"), p.presets || [], settings.preset);
    if (settings.step) $("step").value = settings.step;
    $("hint").textContent = (p.channels || []).length ? "" : "Start Jimmy Mixer to see your channels.";
    if (!settings.channel || !settings.mix || (k === "preset" && !settings.preset)) save(); // store the defaults shown
  };
};
