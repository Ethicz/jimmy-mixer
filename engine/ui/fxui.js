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
    if (/^(a|b)?pan$/.test(p.id)) return Math.abs(v) < 0.5 ? "Centre" : (v < 0 ? "L " : "R ") + Math.round(Math.abs(v));
    if (p.id === "schpf" && v <= 20.5) return "Off";
    if (p.unit === "Hz") return v >= 1000 ? (v / 1000).toFixed(v >= 10000 ? 1 : 2) + " kHz" : Math.round(v) + " Hz";
    if (p.unit === "ms") return (v < 10 ? v.toFixed(1) : Math.round(v)) + " ms";
    if (p.unit === ":1") return v.toFixed(v < 10 ? 1 : 0) + ":1";
    if (p.unit === "%") return Math.round(v) + " %";
    if (p.unit === "dB") return (v > 0 ? "+" : "") + v.toFixed(1) + " dB";
    if (p.unit === "dB/s") return v.toFixed(v < 10 ? 1 : 0) + " dB/s";
    if (p.unit === "st") return (v > 0 ? "+" : "") + Math.round(v) + " st";
    if (p.unit === "cents") return (v > 0 ? "+" : "") + Math.round(v) + " cents";
    if (p.step === 1) return String(Math.round(v));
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
      if (kind === "vad") { // RNNoise's voice-activity estimate, 0..1
        fill.style.height = (Math.max(0, Math.min(1, M.gate)) * 100).toFixed(1) + "%";
        val.textContent = Math.round(Math.max(0, Math.min(1, M.gate)) * 100) + "%";
      } else if (kind === "gr") {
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

  // ---- shared drawing helpers --------------------------------------------------------------------
  const css = () => getComputedStyle(document.body);
  const ACC = () => css().getPropertyValue("--accent").trim() || "#3b8fe0";
  const WELL = "#141518"; // graph background, matches --well
  function well(g, w, ht) { // recessed background: darker at the top, like the CSS wells
    const gr = g.createLinearGradient(0, 0, 0, ht);
    gr.addColorStop(0, "#111215"); gr.addColorStop(1, "#191a1d");
    g.fillStyle = gr;
    g.fillRect(0, 0, w, ht);
  }
  const SVGNS = "http://www.w3.org/2000/svg";
  function shapeIcon(d) {
    const s = document.createElementNS(SVGNS, "svg");
    s.setAttribute("viewBox", "0 0 24 16");
    s.setAttribute("aria-hidden", "true");
    s.classList.add("shape");
    const p = document.createElementNS(SVGNS, "path");
    p.setAttribute("d", d);
    s.append(p);
    return s;
  }
  /** Segmented control (radio group). items: [{ value, label, icon? }] */
  function segmented(label, items, get, pick) {
    const box = h("div", { class: "seg2", role: "radiogroup", "aria-label": label });
    const btns = items.map((it) => {
      const b = h("button", { class: "segb", role: "radio", title: it.label, "aria-label": it.label, onclick: () => pick(it.value) }, it.icon ? shapeIcon(it.icon) : it.label);
      box.append(b);
      return [it.value, b];
    });
    const sync = () => btns.forEach(([v, b]) => { const on = get() === v; b.classList.toggle("on", on); b.setAttribute("aria-checked", String(on)); });
    redrawers.push(sync);
    sync();
    return box;
  }
  /** Scrolling level history (LSP / ZL style): input area, output line, gain reduction from the top. */
  function historyScope(opts) {
    const N = 160, lo = -60, GUT = 28; // ~5 s of history; GUT = left gutter for the dB scale
    const silent = { in: -120, out: -120, gr: 0, open: true };
    const hist = Array.from({ length: N }, () => silent); // starts full, so new audio scrolls in from the right
    const box = canvasBox("scope", (g, w, ht) => {
      const Y = (db) => 4 + (ht - 8) * (1 - (Math.max(lo, Math.min(0, db)) - lo) / -lo);
      const pw = w - GUT, step = pw / (N - 1), X = (i) => GUT + i * step;
      well(g, w, ht);
      g.font = "10px " + css().fontFamily;
      g.textAlign = "right";
      for (const d of [0, -12, -24, -36, -48]) {
        const y = Math.round(Y(d)) + 0.5;
        g.strokeStyle = "rgba(255,255,255,.05)";
        g.beginPath(); g.moveTo(GUT, y); g.lineTo(w, y); g.stroke();
        g.fillStyle = "#5d616b";
        g.fillText(String(d), GUT - 6, y + 3.5);
      }
      g.textAlign = "left";
      g.save();
      g.beginPath(); g.rect(GUT, 0, pw, ht); g.clip();
      if (opts.gate) { // shade the moments the gate was closed
        g.fillStyle = "rgba(242, 85, 90, .08)";
        hist.forEach((pt, i) => { if (!pt.open) g.fillRect(X(i) - step / 2, 0, step + 0.5, ht); });
      }
      g.beginPath(); // input: soft filled area
      g.moveTo(GUT, ht);
      hist.forEach((pt, i) => g.lineTo(X(i), Y(pt.in)));
      g.lineTo(w, ht);
      g.closePath();
      g.fillStyle = "rgba(180, 186, 200, .18)";
      g.fill();
      g.beginPath(); // output: bright line
      let pen = false; // silence leaves a gap instead of a line along the floor
      hist.forEach((pt, i) => {
        if (pt.out <= lo) { pen = false; return; }
        pen ? g.lineTo(X(i), Y(pt.out)) : g.moveTo(X(i), Y(pt.out));
        pen = true;
      });
      g.strokeStyle = ACC();
      g.lineWidth = 1.6;
      g.lineJoin = "round";
      g.stroke();
      if (opts.gr) { // gain reduction hangs from the top edge: 0 dB at the top, 24 dB at 40 % of the height
        const gy = (gr) => Math.min(24, gr) / 24 * ht * 0.4;
        g.beginPath();
        g.moveTo(GUT, 0);
        hist.forEach((pt, i) => g.lineTo(X(i), gy(pt.gr)));
        g.lineTo(w, 0);
        g.closePath();
        g.fillStyle = "rgba(255, 138, 76, .14)";
        g.fill();
        g.beginPath();
        hist.forEach((pt, i) => (i ? g.lineTo(X(i), gy(pt.gr)) : g.moveTo(X(i), gy(pt.gr))));
        g.strokeStyle = "#ff8a4c";
        g.lineWidth = 1.4;
        g.stroke();
      }
      g.lineWidth = 1;
      g.restore();
      for (const line of opts.lines ? opts.lines() : []) { // threshold / ceiling, labelled at the right end
        const y = Math.round(Y(line.db)) + 0.5;
        g.setLineDash(line.dash || [5, 4]);
        g.strokeStyle = line.color;
        g.beginPath(); g.moveTo(GUT, y); g.lineTo(w, y); g.stroke();
        g.setLineDash([]);
        const tw = g.measureText(line.label).width;
        g.fillStyle = "rgba(11,11,14,.85)";
        const ty = y < 18 ? y + 4 : y - 15; // below the line when it sits near the top
        g.fillRect(w - tw - 12, ty, tw + 8, 13);
        g.fillStyle = line.color;
        g.fillText(line.label, w - tw - 8, ty + 10);
      }
    });
    const legend = h("div", { class: "legend" }, h("span", { class: "li l-in", text: "Input" }), h("span", { class: "li l-out", text: "Output" }), opts.gr ? h("span", { class: "li l-gr", text: "Gain reduction" }) : null);
    return {
      el: h("div", { class: "scopewrap" }, box.box, legend),
      push(m) {
        const db = (x) => (x > 0 ? 20 * Math.log10(x) : -120);
        hist.push({ in: db(m.in), out: db(m.out), gr: m.gr || 0, open: !(m.gate <= 0.5) });
        hist.shift();
        box.paint();
      },
      paint: box.paint,
    };
  }

  let el;
  let onMeters = () => {};
  // ============================================================================ EQ (ZL Equalizer / Pro-Q pattern)
  if (spec.id === "builtin:eq") {
    let sel = (eqBands(P).find((b) => b.on) || { i: 1 }).i;
    let drag = null, showAnalyzer = true;
    const fx = (f, w) => Math.log(f / F_MIN) / Math.log(F_MAX / F_MIN) * w;
    const fInv = (x, w) => F_MIN * Math.pow(F_MAX / F_MIN, Math.min(1, Math.max(0, x / w)));
    const PADB = 18; // room for the frequency labels
    const gy = (db, ht) => (ht - PADB) / 2 - db / EQ_RANGE * ((ht - PADB) / 2 - 12);
    const gInv = (y, ht) => ((ht - PADB) / 2 - y) / ((ht - PADB) / 2 - 12) * EQ_RANGE;
    const hasGain = (t) => t <= 2;
    const nodeY = (b, ht) => hasGain(b.type) ? gy(b.gain, ht) : gy(0, ht);
    const SHAPES = [
      { value: 3, label: "Low cut", icon: "M3 14 C5 6 8 5 11 5 H23" },
      { value: 1, label: "Low shelf", icon: "M1 4 H7 C10 4 12 12 15 12 H23" },
      { value: 0, label: "Bell", icon: "M1 12 C7 12 8 3 12 3 S17 12 23 12" },
      { value: 5, label: "Notch", icon: "M1 5 H9 C11 5 11 14 12 14 C13 14 13 5 15 5 H23" },
      { value: 2, label: "High shelf", icon: "M1 12 H9 C12 12 14 4 17 4 H23" },
      { value: 4, label: "High cut", icon: "M1 5 H13 C16 5 19 6 21 14" },
    ];

    const graph = canvasBox("eqgraph", (g, w, ht) => {
      const font = css().fontFamily, acc = ACC();
      well(g, w, ht);
      g.lineWidth = 1;
      g.font = "10px " + font;
      for (const f of [30, 50, 100, 200, 500, 1000, 2000, 5000, 10000]) {
        const x = Math.round(fx(f, w)) + 0.5;
        g.strokeStyle = "rgba(255,255,255,.045)";
        g.beginPath(); g.moveTo(x, 0); g.lineTo(x, ht - PADB); g.stroke();
        g.fillStyle = "#5d616b";
        g.fillText(f >= 1000 ? f / 1000 + "k" : String(f), x - 8, ht - 5);
      }
      for (const db of [-12, -6, 0, 6, 12]) {
        const y = Math.round(gy(db, ht)) + 0.5;
        g.strokeStyle = db === 0 ? "rgba(255,255,255,.13)" : "rgba(255,255,255,.045)";
        g.beginPath(); g.moveTo(0, y); g.lineTo(w - 26, y); g.stroke();
        g.fillStyle = db === 0 ? "#9aa0aa" : "#5d616b";
        g.fillText((db > 0 ? "+" : "") + db, w - 22, y + 3); // dB scale on the right, like ZL / Pro-Q
      }
      if (showAnalyzer && M.spec) {
        const n = M.spec.length, pts = [];
        for (let i = 0; i < n; i++) pts.push([fx(20 * Math.pow(1000, (i + 0.5) / n), w), (ht - PADB) - Math.max(0, Math.min(1, (M.spec[i] + 90) / 84)) * (ht - PADB)]);
        g.beginPath();
        g.moveTo(0, ht - PADB);
        pts.forEach(([x, y]) => g.lineTo(x, y));
        g.lineTo(w, pts[n - 1][1]);
        g.lineTo(w, ht - PADB);
        g.closePath();
        g.fillStyle = "rgba(150, 156, 170, .16)";
        g.fill();
      }
      const bands = eqBands(P);
      const sb = bands[sel - 1];
      if (sb && sb.on) {
        const y0 = gy(0, ht);
        g.beginPath();
        g.moveTo(0, y0);
        for (let x = 0; x <= w; x += 2) g.lineTo(x, Math.max(-50, Math.min(ht + 50, gy(bandDb(sb, fInv(x, w)), ht))));
        g.lineTo(w, y0);
        g.closePath();
        g.fillStyle = BAND_COLORS[sel - 1] + "2a";
        g.fill();
      }
      // total curve with a light fill
      const pts = [];
      for (let x = 0; x <= w; x += 1.5) pts.push([x, gy(totalDb(bands, fInv(x, w), P.output || 0), ht)]);
      const y0 = gy(0, ht);
      g.beginPath();
      g.moveTo(0, y0);
      pts.forEach(([x, y]) => g.lineTo(x, y));
      g.lineTo(w, y0);
      g.closePath();
      g.fillStyle = acc + "14";
      g.fill();
      g.beginPath();
      pts.forEach(([x, y], i) => (i ? g.lineTo(x, y) : g.moveTo(x, y)));
      g.strokeStyle = acc;
      g.lineWidth = 2;
      g.stroke();
      for (const b of bands) {
        if (!b.on && b.i !== sel) continue;
        const x = fx(b.freq, w), y = nodeY(b, ht), isSel = b.i === sel, col = BAND_COLORS[b.i - 1];
        if (isSel) { g.beginPath(); g.arc(x, y, 13, 0, Math.PI * 2); g.fillStyle = col + "33"; g.fill(); }
        g.beginPath();
        g.arc(x, y, 7.5, 0, Math.PI * 2);
        g.fillStyle = b.on ? col : WELL;
        g.fill();
        g.lineWidth = isSel ? 2 : 1.5;
        g.strokeStyle = b.on ? (isSel ? "#fff" : "rgba(0,0,0,.6)") : col;
        g.stroke();
        g.fillStyle = b.on ? WELL : col;
        g.font = "700 10px " + font;
        g.textAlign = "center";
        g.textBaseline = "middle";
        g.fillText(String(b.i), x, y + 0.5);
        g.textAlign = "start";
        g.textBaseline = "alphabetic";
      }
      placeToolbar(w, ht);
    });
    // floating toolbar beside the selected node (ZL Equalizer's quick panel)
    const tb = h("div", { class: "nodebar" });
    const tbPower = h("button", { class: "nb", title: "Band on / off", "aria-label": "Band on or off", onclick: () => set({ [`b${sel}on`]: P[`b${sel}on`] > 0.5 ? 0 : 1 }) }, ui.icon ? ui.icon("power") : "On");
    const tbDel = h("button", { class: "nb", title: "Remove band", "aria-label": "Remove band", onclick: () => set({ [`b${sel}on`]: 0 }) }, ui.icon ? ui.icon("x") : "x");
    const tbName = h("span", { class: "nbt" });
    tb.append(tbPower, tbName, tbDel);
    graph.box.append(tb);
    function placeToolbar(w, ht) {
      const b = eqBands(P)[sel - 1];
      tb.classList.toggle("hidden", !b);
      if (!b) return;
      tbName.textContent = `${TYPE_TEXT[b.type]}  ${b.freq >= 1000 ? (b.freq / 1000).toFixed(2) + " kHz" : Math.round(b.freq) + " Hz"}`;
      tbPower.classList.toggle("on", b.on);
      const x = fx(b.freq, w), y = nodeY(b, ht);
      const bw = tb.offsetWidth || 150;
      tb.style.left = Math.max(6, Math.min(w - bw - 6, x - bw / 2)) + "px";
      tb.style.top = (y > 60 ? y - 46 : y + 18) + "px";
    }
    const anaBtn = h("button", { class: "anabtn on", title: "Show or hide the analyzer", onclick: () => { showAnalyzer = !showAnalyzer; anaBtn.classList.toggle("on", showAnalyzer); graph.paint(); } }, "Analyzer");
    graph.box.append(anaBtn);

    graph.cv.tabIndex = 0;
    graph.cv.setAttribute("aria-label", "EQ curve. Drag a numbered point to change frequency and gain, scroll to change its width, double-click to add or remove a band.");
    const hit = (x, y) => {
      const [w, ht] = graph.size();
      let best = null, bd = 15;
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
      const ch = { [`b${drag.i}freq`]: Math.round(fInv(fx(drag.f0, w) + (x - drag.x0) * fine, w) * 10) / 10 };
      if (hasGain(Math.round(P[`b${drag.i}type`]))) ch[`b${drag.i}gain`] = Math.round(Math.max(-24, Math.min(24, drag.g0 + (gInv(y, ht) - gInv(drag.y0, ht)) * fine)) * 10) / 10;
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
      set({ [`b${b.i}q`]: Math.round(Math.max(0.1, Math.min(18, b.q * Math.exp(-e.deltaY * 0.0015))) * 100) / 100 });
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

    // bottom panel for the selected band (ZL: left panel = the band)
    const pick = (d) => { sel = ((sel - 1 + d + 8) % 8) + 1; syncControls(); redraw(); };
    const dots = h("div", { class: "banddots" });
    redrawers.push(() => dots.replaceChildren(...eqBands(P).map((b) => h("button", { class: "bdot" + (b.on ? " on" : "") + (b.i === sel ? " sel" : ""), style: { "--c": BAND_COLORS[b.i - 1] }, title: `Band ${b.i}`, "aria-label": `Band ${b.i}`, onclick: () => { sel = b.i; syncControls(); redraw(); } }))));
    const bandName = h("b", { class: "bandname" });
    redrawers.push(() => { bandName.textContent = `Band ${sel}`; bandName.style.color = BAND_COLORS[sel - 1]; });
    const switcher = h("div", { class: "bandsw" },
      h("button", { class: "nb", "aria-label": "Previous band", onclick: () => pick(-1) }, ui.icon ? ui.icon("chevl") : "<"), bandName,
      h("button", { class: "nb", "aria-label": "Next band", onclick: () => pick(1) }, ui.icon ? ui.icon("chevr") : ">"), dots);
    const shapeSeg = segmented("Filter shape", SHAPES, () => Math.round(P[`b${sel}type`]), (v) => set({ [`b${sel}type`]: v, [`b${sel}on`]: 1 }));
    const slopeSeg = segmented("Slope", [{ value: 0, label: "12" }, { value: 1, label: "24" }, { value: 2, label: "48" }], () => Math.round(P[`b${sel}slope`]), (v) => set({ [`b${sel}slope`]: v }));
    const slopeWrap = h("div", { class: "slopewrap" }, h("span", { class: "k", text: "dB/oct" }), slopeSeg);
    const bandId = (k) => () => `b${sel}${k}`;
    const bandColor = () => BAND_COLORS[sel - 1];
    const qRow = control(bandId("q"), "Q", bandColor);
    const gainRow = control(bandId("gain"), "Gain", bandColor);
    redrawers.push(() => {
      const t = Math.round(P[`b${sel}type`]);
      slopeWrap.classList.toggle("off", !(t === 3 || t === 4));
      gainRow.classList.toggle("off", !hasGain(t));
      qRow.classList.toggle("off", (t === 3 || t === 4) && Math.round(P[`b${sel}slope`]) !== 0);
    });
    const bandPanel = h("div", { class: "bandpanel" },
      h("div", { class: "bandtop" }, switcher, h("span", { class: "grow" }), shapeSeg, slopeWrap),
      groups(group("Band", control(bandId("freq"), "Frequency", bandColor), gainRow, qRow), group("Output", control("output", "Level"))));
    el = h("div", { class: "fxed eq" }, header(), graph.box, bandPanel,
      h("p", { class: "fxhint", text: "Drag a point for frequency and gain, scroll for width. Double-click to add or remove a band. Shift for fine moves." }));
    let shown = null;
    onMeters = (m) => {
      if (m.spec) {
        shown = shown ? m.spec.map((v, i) => decay(shown[i], v, 1.2)) : m.spec.slice();
        M.spec = shown;
        graph.paint();
      }
    };
  }

  // ============================================================================ Compressor / Gate (LSP / ZL pattern)
  else if (spec.id === "builtin:comp" || spec.id === "builtin:gate") {
    const comp = spec.id === "builtin:comp";
    const lo = -60;
    const scope = historyScope({
      gr: true, gate: !comp,
      lines: () => comp
        ? [{ db: P.thresh, label: "Threshold", color: "rgba(255, 196, 80, .75)" }]
        : [{ db: P.thresh, label: "Opens", color: "rgba(255, 196, 80, .75)", dash: [] }, { db: P.thresh - P.hyst, label: "Closes", color: "rgba(255, 196, 80, .45)", dash: [2, 4] }],
    });
    const curve = canvasBox("dyngraph", (g, w, ht) => {
      const X = (db) => (db - lo) / -lo * w, Y = (db) => ht - (db - lo) / -lo * ht;
      well(g, w, ht);
      g.strokeStyle = "rgba(255,255,255,.05)";
      for (let d = -50; d < 0; d += 10) {
        g.beginPath(); g.moveTo(X(d) + 0.5, 0); g.lineTo(X(d) + 0.5, ht); g.stroke();
        g.beginPath(); g.moveTo(0, Y(d) + 0.5); g.lineTo(w, Y(d) + 0.5); g.stroke();
      }
      g.setLineDash([3, 3]);
      g.strokeStyle = "rgba(255,255,255,.12)";
      g.beginPath(); g.moveTo(0, ht); g.lineTo(w, 0); g.stroke();
      g.setLineDash([]);
      const T = P.thresh;
      const outOf = comp
        ? (x) => compCurve(x, T, P.ratio, P.knee) + (P.auto > 0.5 ? compAutoMakeup(T, P.ratio, P.knee) : P.makeup)
        : (x) => gateCurve(x, T, P.range);
      g.strokeStyle = "rgba(255, 196, 80, .55)";
      g.beginPath(); g.moveTo(X(T) + 0.5, 0); g.lineTo(X(T) + 0.5, ht); g.stroke();
      g.beginPath();
      for (let px = 0; px <= w; px++) { const x = lo + (px / w) * -lo; const y = Y(Math.max(lo - 20, outOf(x))); px ? g.lineTo(px, y) : g.moveTo(px, y); }
      g.strokeStyle = ACC();
      g.lineWidth = 2;
      g.stroke();
      g.lineWidth = 1;
      if (M.level > lo) {
        const x = Math.min(0, M.level);
        g.beginPath();
        g.arc(X(x), Y(Math.max(lo, outOf(x))), 4.5, 0, Math.PI * 2);
        g.fillStyle = "#fff";
        g.fill();
      }
    });
    const grBar = meterBar("GR", "gr");
    const ids = comp ? ["thresh", "ratio", "knee", "attack", "release", "auto", "makeup", "mix", "schpf"] : ["thresh", "hyst", "range", "attack", "hold", "release", "schpf"];
    const cells = Object.fromEntries(ids.map((id) => [id, control(id)]));
    const knobs = comp
      ? groups(group("Detection", cells.schpf, cells.thresh, cells.ratio, cells.knee), group("Timing", cells.attack, cells.release), group("Output", cells.makeup, cells.mix))
      : groups(group("Detection", cells.schpf, cells.thresh, cells.hyst), group("Timing", cells.attack, cells.hold, cells.release), group("Closed level", cells.range));
    if (comp) redrawers.push(() => cells.makeup.classList.toggle("off", P.auto > 0.5));
    redrawers.push(scope.paint);
    const state = !comp ? h("span", { class: "gatestate" }) : null;
    if (state) meterBars.push(() => { state.textContent = M.gate > 0.5 ? "Open" : "Closed"; state.classList.toggle("open", M.gate > 0.5); });
    el = h("div", { class: "fxed dyn" }, header(state),
      comp ? h("div", { class: "fxopts" }, cells.auto) : null,
      h("div", { class: "dynrow" }, scope.el, h("div", { class: "curvecol" }, curve.box), h("div", { class: "fxmeters" }, grBar)),
      knobs,
      h("p", { class: "fxhint", text: comp ? "The history shows input, output and how much is being turned down. The dot rides the curve at your current level." : "Shaded spans are where the gate was closed. It opens above the solid line and closes below the dotted one." }));
    onMeters = (m) => { scope.push(m); curve.paint(); };
  }

  // ============================================================================ Noise removal (RNNoise)
  else if (spec.id === "builtin:denoise") {
    const scope = historyScope({ gr: true, gate: true, lines: () => [] });
    const meters = h("div", { class: "fxmeters" }, meterBar("In", "in"), meterBar("Voice", "vad"), meterBar("Out", "out"));
    redrawers.push(scope.paint);
    el = h("div", { class: "fxed lim dn" }, header(h("span", { class: "fxnote", text: "30 ms delay" })),
      h("div", { class: "dynrow" }, scope.el, meters),
      groups(group("Cleanup", control("amount")), group("Between words", control("vad")), group("Output", control("output"))),
      h("p", { class: "fxhint", text: "Shaded spans are where no voice was heard. Strength blends cleaned and original sound. Voice gate turns everything else down 20 dB more; leave it at 0 unless the room is loud. Put this first in the chain." }));
    onMeters = (m) => scope.push(m);
  }

  // ============================================================================ De-esser
  else if (spec.id === "builtin:deess") {
    const scope = historyScope({ gr: true, lines: () => [{ db: P.thresh, label: "Threshold", color: "rgba(255, 196, 80, .75)" }] });
    const meters = h("div", { class: "fxmeters" }, meterBar("In", "in"), meterBar("Cut", "gr"), meterBar("Out", "out"));
    redrawers.push(scope.paint);
    el = h("div", { class: "fxed lim de" }, header(),
      h("div", { class: "fxopts" }, control("mode"), control("listen")),
      h("div", { class: "dynrow" }, scope.el, meters),
      groups(group("S sounds", control("freq"), control("thresh")), group("Amount", control("range"))),
      h("p", { class: "fxhint", text: "Turn on Listen to S sounds and move Frequency until you hear mostly the hiss of your S. Then lower Threshold until the Cut meter moves only on S and T sounds. Put this after EQ and before the Compressor." }));
    onMeters = (m) => scope.push(m);
  }

  // ============================================================================ Limiter
  else if (spec.id === "builtin:limiter") {
    const scope = historyScope({ gr: true, lines: () => [{ db: P.ceiling, label: "Ceiling", color: "rgba(242, 85, 90, .8)", dash: [] }] });
    const meters = h("div", { class: "fxmeters" }, meterBar("In", "in"), meterBar("GR", "gr"), meterBar("Out", "out"));
    redrawers.push(scope.paint);
    el = h("div", { class: "fxed lim" }, header(h("span", { class: "fxnote", text: "2 ms look-ahead" })),
      h("div", { class: "dynrow" }, scope.el, meters),
      groups(group("Level", control("drive"), control("ceiling")), group("Timing", control("release"))),
      h("p", { class: "fxhint", text: "Nothing gets past the ceiling. -1 dB leaves room for streaming encoders." }));
    onMeters = (m) => scope.push(m);
  }


  // ============================================================================ the vocal effects library
  // One editor for all of them: presets, a live level history, In / (Cut) / Out meters, the effect's
  // knobs in its own sections, and its tip.
  else {
    const scope = historyScope({ gr: !!spec.reduction, lines: () => [] });
    const meters = h("div", { class: "fxmeters" }, meterBar("In", "in"), spec.reduction ? meterBar("Cut", "gr") : null, meterBar("Out", "out"));
    redrawers.push(scope.paint);
    const order = [], cells = {};
    for (const p of spec.params) {
      const g = p.group || spec.name;
      if (!cells[g]) { cells[g] = []; order.push(g); }
      cells[g].push(control(p.id));
    }
    el = h("div", { class: "fxed gen" }, header(),
      h("div", { class: "dynrow" }, scope.el, meters),
      groups(...order.map((g) => group(g, ...cells[g]))),
      spec.hint ? h("p", { class: "fxhint", text: spec.hint }) : null);
    onMeters = (m) => scope.push(m);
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
