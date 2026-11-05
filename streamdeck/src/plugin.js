// Jimmy Mixer for Stream Deck. Keys and Stream Deck + dials for Jimmy Mixer's channels, mixes, presets,
// effects and output switch. Everything goes to the mixer over its private pipe (see mixer.js).
import streamDeck, { SingletonAction } from "@elgato/streamdeck";
import { send } from "./mixer.js";
import { keyImage, dialIcon, dbToPos, fmtDb } from "./draw.js";

const UUID = "com.pixelslasher.jimmymixer";
let state = null;          // latest deck.state from the mixer
let connected = false;
const settingsById = new Map(); // action id -> settings

// ---- helpers --------------------------------------------------------------------------------
const chan = (id) => state && state.channels.find((c) => c.id === id);
const mix = (id) => state && state.mixes.find((m) => m.id === id);
const defaultChannel = () => (state && state.channels[0] ? state.channels[0].id : "");
function levelOf(s) {
  if (!state) return null;
  if (s.channel === "__master") { const m = mix(s.mix || "monitor"); return m ? { db: m.db, mute: m.mute } : null; }
  const c = chan(s.channel || defaultChannel());
  return c && c.levels ? c.levels[s.mix || "monitor"] || null : null;
}
const mixName = (id) => (mix(id) || {}).name || (id === "stream" ? "Stream" : "Me");
function offline(action) {
  const img = keyImage({ icon: "alert", name: "Jimmy Mixer", line: "not running", state: "" });
  if (action.isDial()) return action.setFeedback({ title: "Jimmy Mixer", value: "Not running", indicator: { value: 0 }, icon: dialIcon("alert", "#e8a33d", false) });
  return action.setImage(img);
}
async function run(cmd, ev) {
  try {
    const r = await send(cmd);
    if (r && r.ok === false && ev && ev.action.isKey && ev.action.isKey()) ev.action.showAlert();
    poll(true);
    return r;
  } catch {
    connected = false;
    if (ev && ev.action.isKey && ev.action.isKey()) ev.action.showAlert();
    return null;
  }
}
function remember(ev) { settingsById.set(ev.action.id, ev.payload.settings || {}); }
function lists() {
  return {
    event: "lists",
    channels: (state ? state.channels : []).map((c) => ({ value: c.id, label: c.name })),
    mixes: (state ? state.mixes : [{ id: "monitor", name: "Me" }, { id: "stream", name: "Stream" }]).map((m) => ({ value: m.id, label: m.name })),
    presets: (state ? state.presets : []).map((p) => ({ value: p.id, label: p.name })),
    voices: (state && state.voices ? state.voices : []).filter((v) => v.id !== "off").map((v) => ({ value: v.id, label: v.name })),
    mics: (state ? state.channels.filter((c) => c.voice !== undefined) : []).map((c) => ({ value: c.id, label: c.name })),
  };
}

// ---- actions --------------------------------------------------------------------------------
class Base extends SingletonAction {
  onWillAppear(ev) { remember(ev); this.draw(ev.action); }
  onDidReceiveSettings(ev) { remember(ev); this.draw(ev.action); }
  onWillDisappear(ev) { settingsById.delete(ev.action.id); }
  onPropertyInspectorDidAppear() { streamDeck.ui.sendToPropertyInspector(lists()); }
  onSendToPlugin(ev) { if (ev.payload && ev.payload.event === "lists") streamDeck.ui.sendToPropertyInspector(lists()); }
  s(action) { return settingsById.get(action.id) || {}; }
  redrawAll() { for (const a of this.actions) this.draw(a); }
}

/** Volume: a dial (turn = level, press or tap = mute) or a key (press = mute). Any channel, any mix, or a mix's output. */
class Volume extends Base {
  manifestId = UUID + ".volume";
  async onDialRotate(ev) {
    const s = this.s(ev.action), ticks = ev.payload.ticks || 0;
    const step = (Number(s.step) || 1) * (Math.abs(ticks) > 1 ? 2 : 1) * Math.sign(ticks) * Math.min(4, Math.abs(ticks));
    const L = levelOf(s);
    if (L) { L.db = Math.max(-60, Math.min(12, Math.round((L.db + step) * 2) / 2)); this.draw(ev.action); } // instant feedback
    await run(s.channel === "__master" ? { cmd: "master.level", mix: s.mix || "monitor", delta: step } : { cmd: "channel.level", id: s.channel || defaultChannel(), mix: s.mix || "monitor", delta: step }, ev);
  }
  onDialDown(ev) { return this.toggle(ev); }
  onTouchTap(ev) { return this.toggle(ev); }
  onKeyDown(ev) { return this.toggle(ev); }
  toggle(ev) {
    const s = this.s(ev.action);
    return run(s.channel === "__master" ? { cmd: "master.mute", mix: s.mix || "monitor" } : { cmd: "channel.mute", id: s.channel || defaultChannel(), mix: s.mix || "monitor" }, ev);
  }
  draw(a) {
    if (!connected || !state) return offline(a);
    const s = this.s(a), L = levelOf(s);
    const master = s.channel === "__master";
    const c = master ? null : chan(s.channel || defaultChannel());
    const name = master ? mixName(s.mix || "monitor") + " out" : c ? c.name : "Pick a channel";
    const where = mixName(s.mix || "monitor");
    const value = !L ? "-" : L.mute ? "Muted" : fmtDb(L.db);
    const pos = L ? Math.round(dbToPos(L.db) * 100) : 0;
    if (a.isDial()) {
      return a.setFeedback({ title: `${name}  ${where}`, value, indicator: { value: pos, bar_fill_c: L && L.mute ? "#5a5d64" : (c && c.color) || "#3b8fe0" }, icon: dialIcon(master ? "headphones" : c ? c.icon : "app", c ? c.color : "#9aa3b5", L && L.mute) });
    }
    return a.setImage(keyImage({ icon: master ? "headphones" : c ? c.icon : "app", color: c ? c.color : "#9aa3b5", name, line: L && L.mute ? "Muted" : `${where} ${L ? fmtDb(L.db) : ""}`, state: L && L.mute ? "off" : "", level: L ? dbToPos(L.db) : null }));
  }
}

/** Mute: one channel in one mix, or everywhere. */
class Mute extends Base {
  manifestId = UUID + ".mute";
  onKeyDown(ev) {
    const s = this.s(ev.action);
    return run({ cmd: "channel.mute", id: s.channel || defaultChannel(), mix: s.mix || "all" }, ev);
  }
  draw(a) {
    if (!connected || !state) return offline(a);
    const s = this.s(a), c = chan(s.channel || defaultChannel());
    if (!c) return a.setImage(keyImage({ icon: "muted", name: "Mute", line: "Pick a channel" }));
    const m = s.mix || "all";
    const muted = m === "all" ? state.mixes.every((x) => c.levels[x.id] && c.levels[x.id].mute) : !!(c.levels[m] && c.levels[m].mute);
    const where = m === "all" ? "everywhere" : mixName(m);
    return a.setImage(keyImage({ icon: muted ? "muted" : c.icon, color: c.color, name: c.name, line: muted ? `Muted ${m === "all" ? "" : where}`.trim() : `Live ${where === "everywhere" ? "" : where}`.trim(), state: muted ? "off" : "" }));
  }
}

/** Output switch: Me flips between your two devices (headphones and speakers). */
class Switch extends Base {
  manifestId = UUID + ".switch";
  onKeyDown(ev) { return run({ cmd: "monitor.switch" }, ev); }
  draw(a) {
    if (!connected || !state) return offline(a);
    return a.setImage(keyImage({ icon: "headphones", name: (state.me || "Me").replace(/\s*\(.*\)\s*$/, ""), line: state.meAlt ? "tap to switch" : "set in mixer", state: "" }));
  }
}

/** Preset: apply one; lit while it's the active preset. */
class Preset extends Base {
  manifestId = UUID + ".preset";
  onKeyDown(ev) { const s = this.s(ev.action); return s.preset ? run({ cmd: "preset.apply", id: s.preset }, ev) : ev.action.showAlert(); }
  draw(a) {
    if (!connected || !state) return offline(a);
    const s = this.s(a), p = state.presets.find((x) => x.id === s.preset);
    return a.setImage(keyImage({ icon: "library", name: p ? p.name : "Preset", line: p ? (state.activePreset === p.id ? "active" : "apply") : "pick one", state: p && state.activePreset === p.id ? "on" : "" }));
  }
}

/** Effects: all of a channel's effects on or off. */
class Effects extends Base {
  manifestId = UUID + ".effects";
  onKeyDown(ev) { const s = this.s(ev.action); return run({ cmd: "chain.bypass", channel: s.channel || defaultChannel() }, ev); }
  draw(a) {
    if (!connected || !state) return offline(a);
    const s = this.s(a), c = chan(s.channel || defaultChannel());
    if (!c) return a.setImage(keyImage({ icon: "fx", name: "Effects", line: "Pick a channel" }));
    const on = c.fxOn > 0;
    return a.setImage(keyImage({ icon: "fx", color: c.color, name: c.name, line: !c.fx ? "no effects" : on ? `FX on (${c.fxOn})` : "FX off", state: on ? "on" : "" }));
  }
}

/** Voice FX: one voice per key. Tap toggles it; "While held" is push-to-talk style (on while pressed). */
const VOICE_ICONS = { robot: "robot", chipmunk: "kid", helium: "balloon", deep: "deep", monster: "skull", demon: "flame", alien: "alien", dalek: "ufo", telephone: "phone",
  radio: "radio", walkie: "antenna", megaphone: "megaphone", cave: "mountain", cathedral: "church", echo: "repeat", underwater: "ripple", drunk: "bottle", stadium: "stadium",
  autotune: "music", choir: "choir", ghost: "ghost" };
class VoiceFx extends Base {
  manifestId = UUID + ".voicefx";
  target(s) { return s.channel || ((state && state.channels.find((c) => c.voice !== undefined)) || {}).id || defaultChannel(); }
  onKeyDown(ev) {
    const s = this.s(ev.action);
    if (!s.voice) return ev.action.showAlert();
    return run({ cmd: "voicefx.set", channel: this.target(s), voice: s.voice, toggle: s.mode !== "hold" }, ev);
  }
  onKeyUp(ev) {
    const s = this.s(ev.action);
    if (s.mode === "hold" && s.voice) return run({ cmd: "voicefx.set", channel: this.target(s), voice: "off" }, ev);
  }
  draw(a) {
    if (!connected || !state) return offline(a);
    const s = this.s(a), c = chan(this.target(s));
    const v = state.voices ? state.voices.find((x) => x.id === s.voice) : null;
    if (!v) return a.setImage(keyImage({ icon: "masks", name: "Voice FX", line: "pick a voice" }));
    const on = c && c.voice === v.id;
    return a.setImage(keyImage({ icon: VOICE_ICONS[v.id] || "masks", color: "#c4b5fd", name: v.name, line: on ? "ON AIR" : s.mode === "hold" ? "hold to talk" : "tap", state: on ? "voice" : "" }));
  }
}

const actions = [new Volume(), new Mute(), new Switch(), new Preset(), new Effects(), new VoiceFx()];
for (const a of actions) streamDeck.actions.registerAction(a);

// ---- keep keys and dials in step with the mixer ------------------------------------------------
let lastSig = "", polling = false;
async function poll(force) {
  if (polling && !force) return;
  polling = true;
  try {
    const r = await send({ cmd: "deck.state" });
    if (r && r.ok !== false) {
      const sig = JSON.stringify(r);
      const was = connected;
      connected = true;
      state = r;
      if (sig !== lastSig || !was) { lastSig = sig; for (const a of actions) a.redrawAll(); }
    }
  } catch {
    if (connected || lastSig !== "offline") { connected = false; lastSig = "offline"; for (const a of actions) a.redrawAll(); }
  } finally {
    polling = false;
  }
}
setInterval(() => poll(false), 250);
poll(true);
streamDeck.connect();
