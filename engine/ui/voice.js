// Voice assistant dialog: set up -> record -> results (before / after, apply).
// The engine does the work (engine/src/fx/Voice.cpp); this only shows it. Recordings stay in the engine's
// memory and are dropped when this closes.

const VIBES = [
  { id: "podcast", name: "Podcast", ic: "mic", text: "Clear and even. Easy to listen to for an hour." },
  { id: "stream", name: "Streaming and chat", ic: "game", text: "Cuts through game audio and keyboard noise." },
  { id: "warm", name: "Warm radio", ic: "radio", text: "Close, full and smooth, like late-night radio." },
  { id: "bright", name: "Bright and clear", ic: "sparkles", text: "Crisp and airy, like a YouTube voiceover." },
  { id: "music", name: "Music vocal", ic: "music", text: "Natural singing, with room left for the mix." },
];
const MICS = [
  { value: "unknown", text: "Not sure" },
  { value: "dynamic", text: "Dynamic (SM7B, PodMic, SM58)" },
  { value: "condenser", text: "Condenser (studio or USB condenser)" },
  { value: "headset", text: "Headset or gaming mic" },
];
const QUIET_SECONDS = 3;
const TOTAL = 30;
const MIN_SECONDS = 10;

export function voiceAssistant(ui) {
  const { h, button, icon, call, jm, toast } = ui;
  let st = null; // { channel, step, vibe, mic, status, result, timer }

  const dbOf = (lin) => (lin > 0 ? 20 * Math.log10(lin) : -90);
  const signed = (v, dp = 1) => (v > 0 ? "+" : v < 0 ? "−" : "") + Math.abs(v).toFixed(dp);
  const hz = (f) => (f >= 1000 ? (f / 1000).toFixed(f >= 10000 ? 0 : 1) + " kHz" : Math.round(f) + " Hz");

  function stopTimer() { if (st && st.timer) { clearInterval(st.timer); st.timer = 0; } }
  function poll(ms, fn) { stopTimer(); st.timer = setInterval(fn, ms); }
  function cleanup() {
    if (!st) return;
    stopTimer();
    call({ cmd: "voice.discard" });
    st = null;
  }

  function open(channel) {
    cleanup();
    st = { channel, step: "setup", vibe: ui.pref.get("voiceVibe", "podcast"), mic: ui.pref.get("voiceMic", "unknown"), status: null, result: null, timer: 0 };
    draw();
  }

  function show(...content) {
    ui.modal(...content);
    ui.setModalClass("voice-win");
    ui.onModalClose(cleanup);
  }

  function draw() {
    if (!st) return;
    if (st.step === "setup") return drawSetup();
    if (st.step === "record") return drawRecord();
    if (st.step === "working") return drawWorking();
    if (st.step === "failed") return drawFailed();
    return drawResults();
  }

  // ---------------------------------------------------------------------------------------- set up
  function vibePicker(onpick) {
    const list = h("div", { class: "va-vibes", role: "radiogroup", "aria-label": "Sound" });
    for (const v of VIBES) {
      const on = st.vibe === v.id;
      list.append(h("button", { class: "va-vibe" + (on ? " on" : ""), role: "radio", "aria-checked": String(on), "data-vibe": v.id,
        onclick: () => { st.vibe = v.id; ui.pref.set("voiceVibe", v.id); onpick(v.id); } },
        h("span", { class: "va-vibeic" }, icon(v.ic)), h("span", { class: "va-vibetx" }, h("b", { text: v.name }), h("small", { text: v.text }))));
    }
    return list;
  }
  function micPicker(onpick) {
    return ui.dropdown(MICS, st.mic, (v) => { st.mic = v; ui.pref.set("voiceMic", v); onpick(v); }, { label: "Mic type", cls: "va-mic" });
  }

  function drawSetup() {
    const c = ui.channel(st.channel);
    show(h("h2", { text: "Voice assistant" }),
      h("p", { class: "lead", text: `Record about 30 seconds of yourself talking. Jimmy Mixer will set your level and build an effects chain for ${c ? c.name : "this mic"}. The recording stays on this PC and is deleted when you close this window.` }),
      h("div", { class: "va-step" }, h("span", { class: "va-num", text: "1" }), h("b", { text: "Pick the sound you want" })),
      vibePicker(() => drawSetup()),
      h("div", { class: "va-step" }, h("span", { class: "va-num", text: "2" }), h("b", { text: "What kind of mic is it?" })),
      h("div", { class: "va-row" }, micPicker(() => {}), h("span", { class: "va-hint", text: "It fine-tunes the tone a little. Not sure is fine." })),
      h("div", { class: "va-step" }, h("span", { class: "va-num", text: "3" }), h("b", { text: "Get ready" })),
      h("ul", { class: "va-tips" },
        h("li", { text: "Sit where and how you normally do, the same distance from the mic." }),
        h("li", { text: `When it starts, stay quiet for ${QUIET_SECONDS} seconds so it can hear your room.` }),
        h("li", { text: "Then read the lines on screen at your normal volume. Include one loud line." })),
      ui.actions(button("Cancel", ui.closeModal, { appearance: "secondary" }), button("Start recording", startRecording, { appearance: "primary", ic: "record" })));
  }

  async function startRecording() {
    const r = await jm("voice.record", { channel: st.channel, seconds: TOTAL, vibe: st.vibe, mic: st.mic });
    if (!r.ok) return;
    st.step = "record";
    st.status = { state: "recording", seconds: 0, total: TOTAL, level: 0 };
    drawRecord();
    poll(100, async () => {
      if (!st) return;
      const s = await call({ cmd: "voice.status" });
      if (!st || !s || !s.ok) return;
      st.status = s;
      if (s.state === "recording") return updateRecord();
      waitForResult();
    });
  }

  // ---------------------------------------------------------------------------------------- record
  let rec = null; // live elements of the record screen
  function drawRecord() {
    const meterFill = h("div", { class: "va-mfill" });
    const meterPeak = h("div", { class: "va-mpeak" });
    const meterNote = h("span", { class: "va-mnote" });
    const timeEl = h("span", { class: "va-time" });
    const progress = h("div", { class: "va-prog" }, h("div", { class: "va-progfill" }));
    const cue = h("div", { class: "va-cue" });
    const stopBtn = button("Stop and use this", () => call({ cmd: "voice.stop" }), { appearance: "primary", ic: "stop" });
    rec = { meterFill, meterPeak, meterNote, timeEl, progress, cue, stopBtn, peak: -90, peakAt: 0, shown: -90 };
    show(h("h2", { text: "Voice assistant" }),
      h("div", { class: "va-record" },
        h("div", { class: "va-rechead" }, h("span", { class: "va-dot" }), h("b", { text: "Recording" }), h("span", { class: "grow" }), timeEl),
        progress, cue,
        h("div", { class: "va-meter", role: "meter", "aria-label": "Mic level", "aria-valuemin": "-60", "aria-valuemax": "0" },
          h("div", { class: "va-mzones" }, h("i", { class: "z1" }), h("i", { class: "z2" }), h("i", { class: "z3" })), meterFill, meterPeak),
        h("div", { class: "va-mlegend" }, h("span", { text: "Too quiet" }), h("span", { text: "Good" }), h("span", { text: "Too loud" })), meterNote),
      ui.actions(button("Cancel", ui.closeModal, { appearance: "secondary" }), stopBtn));
    updateRecord();
  }
  const SCRIPT = [
    "Hey everyone, welcome back. It's so good to see you all here again.",
    "She sells sea shells by the seashore, and six slippery snails slid slowly south.",
    "Today we're testing my mic setup, so let me know how this sounds.",
  ];
  function updateRecord() {
    if (!rec || !st.status) return;
    const s = st.status, secs = s.seconds || 0, total = s.total || TOTAL;
    rec.timeEl.textContent = `${Math.floor(secs)} of ${total} seconds`;
    rec.progress.firstChild.style.width = Math.min(100, (secs / total) * 100) + "%";
    rec.stopBtn.disabled = secs < MIN_SECONDS;
    rec.stopBtn.title = secs < MIN_SECONDS ? `Keep going for at least ${MIN_SECONDS} seconds` : "";
    const phase = secs < QUIET_SECONDS ? "quiet" : secs < QUIET_SECONDS + 14 ? "read" : "talk";
    if (rec.cue.dataset.phase !== phase) {
      rec.cue.dataset.phase = phase;
      if (phase === "quiet") rec.cue.replaceChildren(h("div", { class: "va-big", text: "Stay quiet for a moment" }), h("p", { text: "Measuring the sound of your room." }));
      else if (phase === "read") rec.cue.replaceChildren(h("div", { class: "va-big", text: "Now read this out loud" }),
        h("div", { class: "va-script" }, ...SCRIPT.map((t) => h("p", { text: t })), h("p", { class: "loud", text: "Then say this one loudly: Let's go, that was amazing!" })));
      else rec.cue.replaceChildren(h("div", { class: "va-big", text: "Keep talking naturally" }), h("p", { text: "Tell it about your day, or what you're streaming next. Talk like you do on stream until the bar fills up." }));
    }
    // meter: fast rise, slow fall, 1.5 s peak hold
    const db = dbOf(s.level || 0);
    rec.shown = db > rec.shown ? db : Math.max(db, rec.shown - 1.5);
    if (db >= rec.peak || performance.now() - rec.peakAt > 1500) { rec.peak = db; rec.peakAt = performance.now(); }
    const pos = (d) => Math.max(0, Math.min(100, ((d + 60) / 60) * 100));
    rec.meterFill.style.width = pos(rec.shown) + "%";
    rec.meterPeak.style.left = pos(rec.peak) + "%";
    if (secs >= QUIET_SECONDS + 1)
      rec.meterNote.textContent = rec.peak > -1 ? "That hit the top. Turn the mic gain on your Duo down a little." : rec.peak < -40 ? "Very quiet. Lean in, or turn the mic gain on your Duo up." : "";
  }

  // ---------------------------------------------------------------------------------------- working
  function drawWorking() {
    show(h("h2", { text: "Voice assistant" }),
      h("div", { class: "va-working" }, h("div", { class: "va-spin", "aria-hidden": "true" }), h("b", { text: "Listening to your voice" }),
        h("p", { text: "Measuring your level, room, pitch and tone, then trying each effect on your recording." })),
      ui.actions(button("Cancel", ui.closeModal, { appearance: "secondary" })));
  }
  function waitForResult() {
    rec = null;
    if (st.step !== "results") { st.step = "working"; drawWorking(); }
    poll(150, async () => {
      if (!st) return;
      const s = await call({ cmd: "voice.status" });
      if (!st || !s || !s.ok) return;
      st.status = s;
      if (s.state === "analyzing") return;
      if (s.state === "failed") { stopTimer(); st.step = "failed"; st.error = s.error || "Something went wrong. Record again."; return drawFailed(); }
      if (s.state === "ready") {
        const r = await call({ cmd: "voice.result" });
        if (!st || !r || !r.ok) return;
        st.result = r;
        st.busy = false;
        st.step = "results";
        drawResults();
        poll(200, playPoll);
      }
    });
  }
  function drawFailed() {
    show(h("h2", { text: "Voice assistant" }),
      h("fluent-message-bar", { intent: "warning", layout: "multiline", shape: "square" }, st.error),
      h("p", { class: "lead va-after", text: "Nothing was changed on your channel." }),
      ui.actions(button("Close", ui.closeModal, { appearance: "secondary" }), button("Record again", () => { st.step = "setup"; drawSetup(); }, { appearance: "primary", ic: "record" })));
  }

  // ---------------------------------------------------------------------------------------- results
  let res = null; // live elements of the results screen
  function reanalyze() {
    st.busy = true;
    if (res) { res.busy.classList.add("on"); res.applyBtn.disabled = true; }
    jm("voice.analyze", { vibe: st.vibe, mic: st.mic }).then((r) => { if (st && r.ok) waitForResult(); else if (st) { st.busy = false; drawResults(); } });
  }
  function drawResults() {
    const r = st.result, m = r.measure;
    const c = ui.channel(st.channel);
    const existing = c ? c.plugins.length : 0;
    const advice = (r.advice || []).filter((a) => a.code !== "short" || r.advice.length === 1);
    const pitchWord = !m.f0Hz ? "" : m.f0Hz < 165 ? "a lower voice" : "a higher voice";
    const roomWord = m.noiseDb < -65 ? "very quiet room" : m.noiseDb < -55 ? "quiet room" : m.noiseDb < -45 ? "some room noise" : "noisy room";
    const facts = h("dl", { class: "va-facts" },
      h("dt", { text: "Your level" }), h("dd", {}, h("b", { text: `${signed(m.speechDb)} dB` }), ` talking. Trim will be set to `, h("b", { text: `${signed(r.trimDb)} dB` }), "."),
      h("dt", { text: "Room" }), h("dd", {}, h("b", { text: `${signed(m.noiseDb, 0)} dB` }), ` between words, a ${roomWord}.`),
      m.f0Hz ? h("dt", { text: "Pitch" }) : null, m.f0Hz ? h("dd", {}, h("b", { text: `about ${Math.round(m.f0Hz / 5) * 5} Hz` }), `, ${pitchWord}.`) : null,
      h("dt", { text: "Loudness out" }), h("dd", {}, h("b", { text: `${r.outLufs.toFixed(1)} LUFS` }), ` (target ${r.targetLufs}).`));
    const graph = toneGraph(r);
    const chain = h("ol", { class: "va-chain" }, ...r.chain.map((f, i) => h("li", {},
      h("span", { class: "va-cn", text: String(i + 1) }), h("div", {}, h("b", { text: f.name }), h("p", { text: f.why })))));
    const busy = h("div", { class: "va-busy" }, h("div", { class: "va-spin" }), "Updating");
    const playBefore = button("Before", () => play("before"), { appearance: "secondary", ic: "play" });
    const playAfter = button("After", () => play("after"), { appearance: "secondary", ic: "play" });
    const stopBtn = ui.iconButton("stop", "Stop", () => play("stop"));
    const bar = h("div", { class: "va-pbar" }, h("div", { class: "va-pfill" }));
    bar.addEventListener("click", (e) => {
      const rr = bar.getBoundingClientRect();
      const at = ((e.clientX - rr.left) / rr.width) * (st.result.seconds || 30);
      play(st.status && st.status.playing ? st.status.playing : "after", at);
    });
    const ptime = h("span", { class: "va-ptime" });
    const applyBtn = button("Use this chain", apply, { appearance: "primary", ic: "check", disabled: !!st.busy });
    if (st.busy) busy.classList.add("on");
    res = { playBefore, playAfter, stopBtn, bar, ptime, busy, applyBtn };
    show(h("h2", { text: "Voice assistant" }),
      h("div", { class: "va-top" }, vibePicker(() => { drawResults(); reanalyze(); }), h("div", { class: "va-topmic" }, h("span", { class: "k", text: "Mic" }), micPicker(() => reanalyze()))),
      ...advice.map((a) => h("fluent-message-bar", { class: "va-advice", intent: a.code === "clipping" ? "error" : "warning", layout: "multiline", shape: "square" }, a.text)),
      h("div", { class: "va-res" },
        h("section", { class: "va-col" }, h("h4", { text: "What it heard" }), facts, graph),
        h("section", { class: "va-col" }, h("h4", { text: `Suggested for ${VIBES.find((v) => v.id === st.vibe).name}` }), chain, busy)),
      h("div", { class: "va-play" },
        h("div", { class: "va-pbtns" }, playBefore, playAfter, stopBtn), bar, ptime,
        h("p", { class: "va-hint", text: "Plays on your Me output only, never on stream. Before is matched in loudness, so you hear the difference in sound, not volume." })),
      ui.actions(
        button("Record again", () => { call({ cmd: "voice.play", which: "stop" }); st.step = "setup"; drawSetup(); }, { appearance: "subtle", ic: "record" }),
        h("span", { class: "grow" }),
        existing ? h("span", { class: "va-replace", text: `Replaces the ${existing} effect${existing === 1 ? "" : "s"} on ${c.name}. You can undo.` }) : null,
        button("Close", ui.closeModal, { appearance: "secondary" }), applyBtn));
    updatePlay();
  }

  function toneGraph(r) {
    const cv = h("canvas", { class: "va-graph", role: "img", "aria-label": "Your voice's tone compared with the target" });
    const legend = h("div", { class: "va-legend" }, h("span", { class: "you" }, "Your voice"), h("span", { class: "tgt" }, "Target"), h("span", { class: "aft" }, "With the chain"));
    const paint = () => {
      const w = cv.clientWidth, ht = cv.clientHeight;
      if (!w || !ht) return;
      const dpr = window.devicePixelRatio || 1;
      cv.width = Math.round(w * dpr);
      cv.height = Math.round(ht * dpr);
      const g = cv.getContext("2d");
      g.setTransform(dpr, 0, 0, dpr, 0, 0);
      const css = getComputedStyle(document.documentElement);
      const col = (n, d) => (css.getPropertyValue(n) || d).trim() || d;
      const lo = 60, hi = 16000, top = 12, bot = -24;
      const X = (f) => (Math.log(f / lo) / Math.log(hi / lo)) * w;
      const Y = (d) => ((top - d) / (top - bot)) * ht;
      g.clearRect(0, 0, w, ht);
      g.font = "10px Inter, system-ui, sans-serif";
      g.fillStyle = "rgba(255,255,255,.35)";
      g.strokeStyle = "rgba(255,255,255,.06)";
      for (const f of [100, 250, 500, 1000, 2500, 5000, 10000]) {
        g.beginPath(); g.moveTo(X(f) + 0.5, 0); g.lineTo(X(f) + 0.5, ht); g.stroke();
        g.fillText(hz(f).replace(" ", ""), X(f) + 3, ht - 4);
      }
      for (const d of [0, -12]) { g.beginPath(); g.moveTo(0, Y(d) + 0.5); g.lineTo(w, Y(d) + 0.5); g.stroke(); }
      const line = (vals, color, width, dash) => {
        g.beginPath();
        let started = false;
        r.bands.forEach((f, i) => {
          if (f < lo || f > hi) return;
          const x = X(f), y = Y(Math.max(bot, Math.min(top, vals[i])));
          started ? g.lineTo(x, y) : g.moveTo(x, y);
          started = true;
        });
        g.setLineDash(dash || []);
        g.strokeStyle = color;
        g.lineWidth = width;
        g.stroke();
        g.setLineDash([]);
      };
      line(r.target, col("--violet", "#8b5cf6"), 1.5, [4, 4]);
      line(r.tone, "rgba(255,255,255,.55)", 1.5);
      line(r.after, col("--teal", "#22d3c5"), 2.2);
    };
    requestAnimationFrame(paint);
    return h("div", { class: "va-graphbox" }, cv, legend);
  }

  // ---------------------------------------------------------------------------------------- playback
  async function play(which, at) {
    const r = await jm("voice.play", at === undefined ? { which } : { which, at });
    if (r.ok) playPoll();
  }
  async function playPoll() {
    if (!st || st.step !== "results") return;
    const s = await call({ cmd: "voice.status" });
    if (!st || !s || !s.ok) return;
    st.status = s;
    updatePlay();
  }
  function updatePlay() {
    if (!res || !st || !st.result) return;
    const p = st.status ? st.status.playing : "";
    const total = st.result.seconds || 30;
    res.playBefore.classList.toggle("pressed", p === "before");
    res.playAfter.classList.toggle("pressed", p === "after");
    res.playBefore.setAttribute("aria-pressed", String(p === "before"));
    res.playAfter.setAttribute("aria-pressed", String(p === "after"));
    res.stopBtn.disabled = !p;
    const pos = p && st.status ? st.status.pos : 0;
    res.bar.firstChild.style.width = Math.min(100, (pos / total) * 100) + "%";
    res.ptime.textContent = p ? `${p === "before" ? "Before" : "After"}  ${Math.floor(pos)} / ${Math.round(total)} s` : "";
  }

  async function apply() {
    const c = ui.channel(st.channel);
    const name = c ? c.name : "your mic";
    const r = await jm("voice.apply");
    if (!r.ok) return;
    const channel = st.channel;
    ui.closeModal();
    toast(`Applied to ${name}`, false, { label: "Undo", run: () => jm("voice.undo").then((u) => u.ok && toast(`Put back the old effects on ${name}`)) });
    ui.openFx(channel);
  }

  return { open, isOpen: () => !!st };
}
