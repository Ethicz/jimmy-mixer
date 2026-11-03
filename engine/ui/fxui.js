// Editors for the built-in effects, shown inline in the effects panel.
//  EQ: draggable band nodes over a live analyzer (drag = frequency + gain, wheel = Q, double-click = add / remove)
//  Compressor / Gate: transfer curve with the live input level, gain reduction and in/out meters
//  Limiter: meters and controls
// Curve math lives in dsp.js, which is checked against the real audio in CI.
import { eqBands, totalDb, bandDb, compCurve, compAutoMakeup, gateCurve, TYPES } from "./dsp.js";

const BAND_COLORS = ["#ff7a6b", "#ffb347", "#f2d35b", "#7ad97a", "#4fd1c5", "#5aa9ff", "#9d8cff", "#e07ae0"];
const TYPE_TEXT = ["Bell", "Low shelf", "High shelf", "Low cut", "High cut", "Notch"];
const F_MIN = 20, F_MAX = 20000, EQ_RANGE = 18;

/**
 * spec: one entry of S.builtins; plugin: the slot (uid, params, ...); ui: helpers from app.js
 * Returns { el, update(plugin), meters(m) }.
 */
export function createEditor(spec, plugin, ui) {
  const { h } = ui;
  let P = { ...plugin.params };
  let lastEdit = 0, pending = null, timer = 0;
  const byId = Object.fromEntries(spec.params.map((p) => [p.id, p]));
  const redrawers = [];
  const redraw = () => redrawers.forEach((f) => f());

  /** Change settings locally right away and send them (throttled) to the engine. */
  function set(changes) {
    Object.assign(P, changes);
    lastEdit = performance.now();
    pending = { ...(pending || {}), ...changes };
    if (!timer) timer = setTimeout(flush, 40);
    syncControls();
    redraw();
  }
  function flush() {
    timer = 0;
    if (!pending) return;
    const p = pending;
    pending = null;
    ui.send(plugin.uid, p);
  }

  // ---- generic controls ---------------------------------------------------------------------
  const controls = []; // { id, sync() }
  function syncControls() { controls.forEach((c) => c.sync()); }
  const toPos = (p, v) => p.log ? Math.log(v / p.min) / Math.log(p.max / p.min) : (v - p.min) / (p.max - p.min);
  const fromPos = (p, t) => {
    let v = p.log ? p.min * Math.pow(p.max / p.min, t) : p.min + t * (p.max - p.min);
    if (p.step) v = p.min + Math.round((v - p.min) / p.step) * p.step;
    return Math.min(p.max, Math.max(p.min, v));
  };
  function fmt(p, v) {
    if (p.choices && p.choices.length) return p.choices[Math.round(v)] || "";
    if (p.id === "schpf" && v <= 20.5) return "Off";
    if (p.unit === "Hz") return v >= 1000 ? (v / 1000).toFixed(v >= 10000 ? 1 : 2) + " kHz" : Math.round(v) + " Hz";
    if (p.unit === "ms") return (v < 10 ? v.toFixed(1) : Math.round(v)) + " ms";
    if (p.unit === ":1") return v.toFixed(v < 10 ? 1 : 0) + ":1";
    if (p.unit === "%") return Math.round(v) + " %";
    if (p.unit === "dB") return (v > 0 ? "+" : "") + v.toFixed(1) + " dB";
    return v.toFixed(2);
  }
  /** Knob / switch / dropdown for one parameter. `id` may be computed (e.g. the selected EQ band). */
  function control(idOrFn, label, colorFn) {
    const getId = typeof idOrFn === "function" ? idOrFn : () => idOrFn;
    const cell = h("div", { class: "fxc" });
    let built = null;
    const build = () => {
      const id = getId(), p = byId[id];
      cell.replaceChildren();
      built = id;
      if (!p) return;
      if (p.choices && p.choices.length === 2 && p.choices[0] === "Off") {
        cell.className = "fxc fsw";
        const sw = ui.fswitch(P[id] > 0.5, (on) => set({ [id]: on ? 1 : 0 }), label || p.name);
        cell.append(h("span", { class: "k", text: label || p.name }), sw);
        cell._sync = () => { sw.checked = P[id] > 0.5; };
      } else if (p.choices && p.choices.length) {
        cell.className = "fxc fdd";
        const dd = ui.dropdown(p.choices.map((t, i) => ({ value: String(i), text: t })), String(Math.round(P[id])), (v) => set({ [id]: Number(v) }), { label: p.name, cls: "fxdd" });
        cell.append(h("span", { class: "k", text: label || p.name }), dd);
        cell._sync = () => { if (dd.value !== String(Math.round(P[id]))) dd.value = String(Math.round(P[id])); };
      } else {
        cell.className = "fxc fkn";
        const k = ui.knob({ label: label || p.name, min: p.min, max: p.max, log: p.log, step: p.step, def: p.def, value: P[id], size: 44,
          color: colorFn ? colorFn() : undefined, format: (v) => fmt(p, v), onChange: (v) => set({ [id]: v }) });
        cell.append(k.el);
        cell._sync = () => k.set(P[id]);
      }
      cell._sync();
    };
    controls.push({ sync: () => { if (getId() !== built) build(); else if (cell._sync) cell._sync(); } });
    build();
    return cell;
  }

  /** A labelled group of knobs in fixed slots (see the layout rules in app.css). */
  function group(title, ...cells) { return h("section", { class: "kgroup" }, h("h4", { text: title }), h("div", { class: "kslots" }, ...cells)); }
  const groups = (...gs) => h("div", { class: "kgroups" }, ...gs);

  // ---- header: presets ----------------------------------------------------------------------
  function header(extra) {
    const opts = [{ value: "", text: "Presets" }, ...spec.presets.map((p, i) => ({ value: String(i), text: p.name }))];
    const dd = ui.dropdown(opts, "", (v) => {
      if (v === "") return;
      set({ ...spec.presets[Number(v)].params });
      ui.toast(`${spec.name}: ${spec.presets[Number(v)].name}`);
      setTimeout(() => { dd.value = ""; }, 0);
    }, { label: `${spec.name} presets`, cls: "fxpreset" });
    const reset = ui.button("Reset", () => set(Object.fromEntries(spec.params.map((p) => [p.id, p.def]))), { appearance: "subtle", ic: "refresh" });
    return h("div", { class: "fxhead" }, dd, h("span", { class: "grow" }), extra || null, reset);
  }

  // ---- canvas helper --------------------------------------------------------------------------
  function canvasBox(cls, draw) {
    const cv = h("canvas", { class: "fxcv" });
    const box = h("div", { class: cls }, cv);
    let w = 0, ht = 0;
    const paint = () => {
      const r = box.getBoundingClientRect();
      if (!r.width) return;
      const dpr = window.devicePixelRatio || 1;
      if (Math.round(r.width * dpr) !== cv.width || Math.round(r.height * dpr) !== cv.height) {
        cv.width = Math.round(r.width * dpr);
        cv.height = Math.round(r.height * dpr);
      }
      w = r.width; ht = r.height;
      const g = cv.getContext("2d");
      g.setTransform(dpr, 0, 0, dpr, 0, 0);
      g.clearRect(0, 0, w, ht);
      draw(g, w, ht);
    };
    new ResizeObserver(paint).observe(box);
    redrawers.push(paint);
    return { box, cv, size: () => [w, ht], paint };
  }

  // ---- meters -------------------------------------------------------------------------------
  const M = { in: -90, out: -90, gr: 0, level: -120, gate: 1, spec: null };
  const meterBars = [];
  function meterBar(label, kind) {
    const fill = h("i");
    const val = h("small", { text: "" });
    const el = h("div", { class: "fxm " + kind }, h("div", { class: "bar" }, fill), h("span", { text: label }), val);
    meterBars.push(() => {
      if (kind === "gr") {
        const t = Math.min(1, M.gr / 24);
        fill.style.height = (t * 100).toFixed(1) + "%";
        val.textContent = M.gr >= 0.05 ? "-" + M.gr.toFixed(1) : "0.0";
      } else {
        const db = kind === "in" ? M.in : M.out;
        fill.style.height = (Math.max(0, Math.min(1, (db + 60) / 60)) * 100).toFixed(1) + "%";
        fill.classList.toggle("hot", db > -1);
        val.textContent = db > -60 ? db.toFixed(1) : "-inf";
      }
    });
    return el;
  }
  const decay = (prev, next, rate) => Math.max(next, prev - rate);

  let el;
  // ============================================================================ EQ
  if (spec.id === "builtin:eq") {
    let sel = (eqBands(P).find((b) => b.on) || { i: 1 }).i;
    let drag = null;
    const fx = (f, w) => Math.log(f / F_MIN) / Math.log(F_MAX / F_MIN) * w;
    const fInv = (x, w) => F_MIN * Math.pow(F_MAX / F_MIN, Math.min(1, Math.max(0, x / w)));
    const gy = (db, ht) => ht / 2 - db / EQ_RANGE * (ht / 2 - 10);
    const gInv = (y, ht) => (ht / 2 - y) / (ht / 2 - 10) * EQ_RANGE;
    const hasGain = (t) => t <= 2;
    const nodeY = (b, ht) => hasGain(b.type) ? gy(b.gain, ht) : gy(0, ht);

    const graph = canvasBox("eqgraph", (g, w, ht) => {
      const css = getComputedStyle(document.body);
      // grid
      g.fillStyle = "#151515";
      g.fillRect(0, 0, w, ht);
      g.strokeStyle = "#262626";
      g.lineWidth = 1;
      g.font = "10px " + css.fontFamily;
      g.fillStyle = "#6f6f6f";
      for (const f of [50, 100, 200, 500, 1000, 2000, 5000, 10000]) {
        const x = Math.round(fx(f, w)) + 0.5;
        g.beginPath(); g.moveTo(x, 0); g.lineTo(x, ht); g.stroke();
        g.fillText(f >= 1000 ? f / 1000 + "k" : String(f), x + 3, ht - 4);
      }
      for (const db of [-12, -6, 0, 6, 12]) {
        const y = Math.round(gy(db, ht)) + 0.5;
        g.strokeStyle = db === 0 ? "#383838" : "#232323";
        g.beginPath(); g.moveTo(0, y); g.lineTo(w, y); g.stroke();
        if (db) g.fillText((db > 0 ? "+" : "") + db, 4, y - 3);
      }
      // analyzer (input to the EQ)
      if (M.spec) {
        const n = M.spec.length, pts = [];
        for (let i = 0; i < n; i++) {
          const f = 20 * Math.pow(1000, (i + 0.5) / n);
          const y = ht - Math.max(0, Math.min(1, (M.spec[i] + 90) / 84)) * ht;
          pts.push([fx(f, w), y]);
        }
        g.beginPath();
        g.moveTo(0, ht);
        pts.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.lineTo(0, y));
        g.lineTo(w, pts[n - 1][1]);
        g.lineTo(w, ht);
        g.closePath();
        g.fillStyle = "rgba(160, 180, 210, 0.10)";
        g.fill();
        g.strokeStyle = "rgba(170, 190, 220, 0.28)";
        g.beginPath();
        pts.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.moveTo(x, y));
        g.stroke();
      }
      const bands = eqBands(P);
      // selected band's own curve
      const sb = bands[sel - 1];
      if (sb && sb.on) { // its own contribution, as a soft fill against 0 dB
        const y0 = gy(0, ht);
        g.beginPath();
        g.moveTo(0, y0);
        for (let x = 0; x <= w; x += 2) g.lineTo(x, Math.max(-50, Math.min(ht + 50, gy(bandDb(sb, fInv(x, w)), ht))));
        g.lineTo(w, y0);
        g.closePath();
        g.fillStyle = BAND_COLORS[sel - 1] + "26";
        g.fill();
      }
      // total curve
      g.beginPath();
      for (let x = 0; x <= w; x += 1.5) { const y = gy(totalDb(bands, fInv(x, w), P.output || 0), ht); x ? g.lineTo(x, y) : g.moveTo(x, y); }
      g.strokeStyle = css.getPropertyValue("--accent").trim() || "#479ef5";
      g.lineWidth = 2;
      g.stroke();
      // nodes
      for (const b of bands) {
        if (!b.on && b.i !== sel) continue;
        const x = fx(b.freq, w), y = nodeY(b, ht);
        g.beginPath();
        g.arc(x, y, b.i === sel ? 8 : 6.5, 0, Math.PI * 2);
        g.fillStyle = b.on ? BAND_COLORS[b.i - 1] : "#151515";
        g.fill();
        g.lineWidth = b.i === sel ? 2 : 1;
        g.strokeStyle = b.on ? (b.i === sel ? "#fff" : "#151515") : BAND_COLORS[b.i - 1];
        g.stroke();
        g.fillStyle = b.on ? "#111" : BAND_COLORS[b.i - 1];
        g.font = "600 10px " + css.fontFamily;
        g.textAlign = "center";
        g.textBaseline = "middle";
        g.fillText(String(b.i), x, y + 0.5);
        g.textAlign = "start";
        g.textBaseline = "alphabetic";
      }
    });
    graph.cv.tabIndex = 0;
    graph.cv.setAttribute("aria-label", "EQ curve. Drag a numbered point to change frequency and gain, scroll to change its width, double-click to add or remove a band.");
    const hit = (x, y) => {
      const [w, ht] = graph.size();
      let best = null, bd = 14;
      for (const b of eqBands(P)) {
        if (!b.on && b.i !== sel) continue;
        const d = Math.hypot(fx(b.freq, w) - x, nodeY(b, ht) - y);
        if (d < bd) { bd = d; best = b; }
      }
      return best;
    };
    const local = (e) => { const r = graph.cv.getBoundingClientRect(); return [e.clientX - r.left, e.clientY - r.top]; };
    graph.cv.addEventListener("pointerdown", (e) => {
      if (e.button !== 0) return;
      const [x, y] = local(e);
      const b = hit(x, y);
      if (!b) return;
      sel = b.i;
      drag = { i: b.i, x0: x, y0: y, f0: b.freq, g0: b.gain };
      graph.cv.setPointerCapture(e.pointerId);
      syncControls();
      redraw();
    });
    graph.cv.addEventListener("pointermove", (e) => {
      const [x, y] = local(e);
      if (!drag) { graph.cv.style.cursor = hit(x, y) ? "grab" : "crosshair"; return; }
      const [w, ht] = graph.size();
      const fine = e.shiftKey ? 0.2 : 1;
      const f = fInv(fx(drag.f0, w) + (x - drag.x0) * fine, w);
      const ch = { [`b${drag.i}freq`]: Math.round(f * 10) / 10 };
      const t = Math.round(P[`b${drag.i}type`]);
      if (hasGain(t)) ch[`b${drag.i}gain`] = Math.round(Math.max(-24, Math.min(24, drag.g0 + (gInv(y, ht) - gInv(drag.y0, ht)) * fine)) * 10) / 10;
      set(ch);
    });
    const end = () => { drag = null; };
    graph.cv.addEventListener("pointerup", end);
    graph.cv.addEventListener("lostpointercapture", end);
    graph.cv.addEventListener("wheel", (e) => {
      const [x, y] = local(e);
      const b = hit(x, y) || eqBands(P)[sel - 1];
      if (!b || !b.on) return;
      e.preventDefault();
      sel = b.i;
      const q = Math.max(0.1, Math.min(18, b.q * Math.exp(-e.deltaY * 0.0015)));
      set({ [`b${b.i}q`]: Math.round(q * 100) / 100 });
    }, { passive: false });
    graph.cv.addEventListener("dblclick", (e) => {
      const [x, y] = local(e);
      const b = hit(x, y);
      if (b && b.on) { set({ [`b${b.i}on`]: 0 }); return; }
      const free = eqBands(P).find((k) => !k.on);
      if (!free) return ui.toast("All 8 bands are in use. Double-click one to remove it.");
      const [w, ht] = graph.size();
      const f = fInv(x, w);
      const type = f < 45 ? 3 : f > 16000 ? 4 : 0;
      sel = free.i;
      set({ [`b${free.i}on`]: 1, [`b${free.i}type`]: type, [`b${free.i}freq`]: Math.round(f), [`b${free.i}gain`]: type ? 0 : Math.round(gInv(y, ht) * 10) / 10, [`b${free.i}q`]: type ? 0.707 : 1 });
    });
    graph.cv.addEventListener("keydown", (e) => {
      const i = sel, t = Math.round(P[`b${i}type`]);
      const step = e.shiftKey ? 0.1 : 1;
      if (e.key === "ArrowUp" && hasGain(t)) set({ [`b${i}gain`]: Math.min(24, P[`b${i}gain`] + step * 0.5) });
      else if (e.key === "ArrowDown" && hasGain(t)) set({ [`b${i}gain`]: Math.max(-24, P[`b${i}gain`] - step * 0.5) });
      else if (e.key === "ArrowRight") set({ [`b${i}freq`]: Math.min(20000, P[`b${i}freq`] * Math.pow(2, step / 12)) });
      else if (e.key === "ArrowLeft") set({ [`b${i}freq`]: Math.max(20, P[`b${i}freq`] / Math.pow(2, step / 12)) });
      else if (e.key === "Delete" || e.key === "Backspace") set({ [`b${i}on`]: 0 });
      else if (/^[1-8]$/.test(e.key)) { sel = Number(e.key); syncControls(); redraw(); }
      else return;
      e.preventDefault();
    });

    // band picker + selected band controls
    const chips = h("div", { class: "eqchips", role: "tablist", "aria-label": "EQ bands" });
    const drawChips = () => {
      const bands = eqBands(P);
      chips.replaceChildren(...bands.map((b) => h("button", {
        class: "chip" + (b.on ? " on" : "") + (b.i === sel ? " sel" : ""), role: "tab", "aria-selected": String(b.i === sel),
        style: { "--c": BAND_COLORS[b.i - 1] }, title: `Band ${b.i}: ${TYPE_TEXT[b.type]}${b.on ? "" : " (off)"}`,
        onclick: () => { sel = b.i; syncControls(); redraw(); },
      }, String(b.i))));
    };
    redrawers.push(drawChips);
    drawChips();
    const bandId = (k) => () => `b${sel}${k}`;
    const bandColor = () => BAND_COLORS[sel - 1];
    const slopeRow = control(bandId("slope"), "Slope");
    const qRow = control(bandId("q"), "Q", bandColor);
    const gainRow = control(bandId("gain"), "Gain", bandColor);
    redrawers.push(() => {
      const t = Math.round(P[`b${sel}type`]);
      slopeRow.classList.toggle("hidden", !(t === 3 || t === 4));
      gainRow.classList.toggle("off", !hasGain(t));
      qRow.classList.toggle("off", (t === 3 || t === 4) && Math.round(P[`b${sel}slope`]) !== 0);
    });
    const bandTitle = h("h4");
    redrawers.push(() => { bandTitle.textContent = `Band ${sel}: ${TYPE_TEXT[Math.round(P[`b${sel}type`])]}`; });
    const bandGroup = h("section", { class: "kgroup" }, bandTitle, h("div", { class: "kslots" }, control(bandId("freq"), "Frequency", bandColor), gainRow, qRow));
    const bandBox = h("div", { class: "fxband" },
      h("div", { class: "fxopts" }, control(bandId("on"), "On"), control(bandId("type"), "Type"), slopeRow),
      groups(bandGroup, group("Output", control("output", "Level"))));
    const hint = h("p", { class: "fxhint", text: "Drag a point: frequency and gain. Scroll: width (Q). Double-click: add or remove a band. Shift: fine." });
    el = h("div", { class: "fxed eq" }, header(), graph.box, chips, bandBox, hint);
    // analyzer smoothing
    let shown = null;
    var onMeters = (m) => {
      if (m.spec) {
        shown = shown ? m.spec.map((v, i) => decay(shown[i], v, 1.2)) : m.spec.slice();
        M.spec = shown;
        graph.paint();
      }
    };
  }

  // ============================================================================ Compressor / Gate
  else if (spec.id === "builtin:comp" || spec.id === "builtin:gate") {
    const comp = spec.id === "builtin:comp";
    const lo = -60;
    const curve = canvasBox("dyngraph", (g, w, ht) => {
      const css = getComputedStyle(document.body);
      const X = (db) => (db - lo) / -lo * w, Y = (db) => ht - (db - lo) / -lo * ht;
      g.fillStyle = "#151515";
      g.fillRect(0, 0, w, ht);
      g.strokeStyle = "#252525";
      for (let d = -50; d < 0; d += 10) {
        g.beginPath(); g.moveTo(X(d) + 0.5, 0); g.lineTo(X(d) + 0.5, ht); g.stroke();
        g.beginPath(); g.moveTo(0, Y(d) + 0.5); g.lineTo(w, Y(d) + 0.5); g.stroke();
      }
      g.setLineDash([3, 3]);
      g.strokeStyle = "#3a3a3a";
      g.beginPath(); g.moveTo(0, ht); g.lineTo(w, 0); g.stroke();
      g.setLineDash([]);
      const T = P.thresh;
      const outOf = comp
        ? (x) => compCurve(x, T, P.ratio, P.knee) + (P.auto > 0.5 ? compAutoMakeup(T, P.ratio, P.knee) : P.makeup)
        : (x) => gateCurve(x, T, P.range);
      // threshold (and close threshold for the gate)
      g.strokeStyle = "rgba(250, 160, 107, 0.55)";
      g.beginPath(); g.moveTo(X(T) + 0.5, 0); g.lineTo(X(T) + 0.5, ht); g.stroke();
      if (!comp && P.hyst > 0) {
        g.setLineDash([2, 3]);
        g.beginPath(); g.moveTo(X(T - P.hyst) + 0.5, 0); g.lineTo(X(T - P.hyst) + 0.5, ht); g.stroke();
        g.setLineDash([]);
      }
      g.beginPath();
      for (let px = 0; px <= w; px++) {
        const x = lo + (px / w) * -lo;
        const y = Y(Math.max(lo - 20, outOf(x)));
        px ? g.lineTo(px, y) : g.moveTo(px, y);
      }
      g.strokeStyle = css.getPropertyValue("--accent").trim() || "#479ef5";
      g.lineWidth = 2;
      g.stroke();
      g.lineWidth = 1;
      // live input level
      if (M.level > lo) {
        const x = Math.min(0, M.level);
        g.beginPath();
        g.arc(X(x), Y(Math.max(lo, outOf(x))), 4.5, 0, Math.PI * 2);
        g.fillStyle = "#fff";
        g.fill();
      }
      g.fillStyle = "#6f6f6f";
      g.font = "10px " + css.fontFamily;
      g.fillText("in", w - 14, ht - 4);
      g.fillText("out", 4, 11);
    });
    const meters = h("div", { class: "fxmeters" }, meterBar("In", "in"), meterBar("GR", "gr"), meterBar("Out", "out"));
    const ids = comp ? ["thresh", "ratio", "knee", "attack", "release", "auto", "makeup", "mix", "schpf"] : ["thresh", "hyst", "range", "attack", "hold", "release", "schpf"];
    const cells = Object.fromEntries(ids.map((id) => [id, control(id)]));
    // signal flow: what it listens to -> how it reacts -> what comes out
    const grid = comp
      ? groups(group("Detection", cells.schpf, cells.thresh, cells.ratio, cells.knee), group("Timing", cells.attack, cells.release), group("Output", cells.makeup, cells.mix))
      : groups(group("Detection", cells.schpf, cells.thresh, cells.hyst), group("Timing", cells.attack, cells.hold, cells.release), group("Closed level", cells.range));
    if (comp) redrawers.push(() => cells.makeup.classList.toggle("off", P.auto > 0.5));
    const state = !comp ? h("span", { class: "gatestate" }) : null;
    if (state) meterBars.push(() => { state.textContent = M.gate > 0.5 ? "Open" : "Closed"; state.classList.toggle("open", M.gate > 0.5); });
    el = h("div", { class: "fxed dyn" }, header(state), comp ? h("div", { class: "fxopts" }, cells.auto) : null, h("div", { class: "dynrow" }, curve.box, meters), grid,
      h("p", { class: "fxhint", text: comp ? "The dot shows your input level on the curve. Auto make-up keeps a -18 dB voice at -18 dB." : "Opens above the threshold, closes below the dotted line. Range is how quiet it gets when closed." }));
    var onMeters = () => curve.paint();
  }

  // ============================================================================ Limiter
  else {
    const meters = h("div", { class: "fxmeters" }, meterBar("In", "in"), meterBar("GR", "gr"), meterBar("Out", "out"));
    const grid = groups(group("Level", control("drive"), control("ceiling")), group("Timing", control("release")));
    el = h("div", { class: "fxed lim" }, header(h("span", { class: "fxnote", text: "2 ms look-ahead" })), h("div", { class: "dynrow" }, meters, grid),
      h("p", { class: "fxhint", text: "Nothing gets past the ceiling. -1 dB leaves room for streaming encoders." }));
    var onMeters = () => {};
  }

  syncControls();
  redraw(); // dims / hides controls that don't apply, draws the band chips
  return {
    el,
    update(pl) {
      plugin = pl;
      if (performance.now() - lastEdit < 800 || pending) return; // your own edit is newer than this echo
      P = { ...pl.params };
      syncControls();
      redraw();
    },
    meters(m) {
      M.in = decay(M.in, m.in > 0 ? 20 * Math.log10(m.in) : -90, 1.5);
      M.out = decay(M.out, m.out > 0 ? 20 * Math.log10(m.out) : -90, 1.5);
      M.gr = m.gr >= M.gr ? m.gr : M.gr * 0.85 + m.gr * 0.15;
      M.level = m.level;
      M.gate = m.gate;
      meterBars.forEach((f) => f());
      onMeters(m);
    },
  };
}
