// Hardware-style controls shared by the mixer and the effect editors.
//
// Knob conventions follow pro audio plugins (e.g. FabFilter): drag up/down (or right/left), Shift for fine,
// mouse wheel, double-click or Ctrl+click to reset, arrow / Page / Home / End keys. Exposed as an ARIA slider.

const NS = "http://www.w3.org/2000/svg";
const SWEEP = 75; // 270 degrees of a 100-unit circle

/**
 * opts: { label, min, max, value, def, log, step, bipolar, color, size, format(v), onChange(v, final) }
 * Returns { el, set(v), get value() }.
 */
/** A number someone typed: "-6", "\u22126 dB", "4.5k", "4.5 kHz", "3:1", "40 %". null if it isn't one. */
export function parseTyped(t) {
  const s = String(t).trim().toLowerCase().replace(/\u2212/g, "-").replace(/,/g, ".");
  const m = /^([+-]?\d*\.?\d+)\s*(k(hz)?)?/.exec(s);
  if (!m) return null;
  const v = Number(m[1]) * (m[2] ? 1000 : 1);
  return Number.isFinite(v) ? v : null;
}

export function knob(opts) {
  const { label, min, max, log = false, step = 0, size = 46 } = opts;
  const def = opts.def ?? min;
  const bipolar = opts.bipolar ?? (min < 0 && max > 0);
  const format = opts.format || ((v) => v.toFixed(1));
  let value = opts.value ?? def;

  const toT = (v) => (log ? Math.log(v / min) / Math.log(max / min) : (v - min) / (max - min));
  const fromT = (t) => {
    t = Math.min(1, Math.max(0, t));
    let v = log ? min * Math.pow(max / min, t) : min + t * (max - min);
    if (step) v = min + Math.round((v - min) / step) * step;
    return Math.min(max, Math.max(min, v));
  };

  const svg = document.createElementNS(NS, "svg");
  svg.setAttribute("viewBox", "0 0 40 40");
  svg.setAttribute("aria-hidden", "true");
  svg.classList.add("kring");
  const mk = (cls) => {
    const c = document.createElementNS(NS, "circle");
    c.setAttribute("cx", "20"); c.setAttribute("cy", "20"); c.setAttribute("r", "17");
    c.setAttribute("pathLength", "100");
    c.setAttribute("transform", "rotate(135 20 20)");
    c.classList.add(cls);
    svg.append(c);
    return c;
  };
  const track = mk("ktrack");
  track.setAttribute("stroke-dasharray", `${SWEEP} 100`);
  const arc = mk("karc");

  const cap = document.createElement("div");
  cap.className = "kcap";
  cap.append(document.createElement("i"));
  const face = document.createElement("div");
  face.className = "kface";
  face.style.width = face.style.height = size + "px";
  face.append(svg, cap);

  const el = document.createElement("div");
  el.className = "knob";
  if (opts.color) el.style.setProperty("--kc", opts.color);
  el.tabIndex = 0;
  el.setAttribute("role", "slider");
  el.setAttribute("aria-label", label);
  el.setAttribute("aria-valuemin", String(min));
  el.setAttribute("aria-valuemax", String(max));
  el.title = `${label}. Drag or scroll. Shift: fine. Double-click: reset.`;
  const name = document.createElement("span");
  name.className = "kl";
  name.textContent = label;
  const out = document.createElement("b");
  out.className = "kv";
  el.append(face, out, name);

  // Click the value to type an exact one: "-6", "4.5 kHz", "120". Enter sets it, Esc puts it back.
  out.title = "Click to type a value";
  out.addEventListener("pointerdown", (e) => e.stopPropagation());
  out.addEventListener("click", (e) => {
    e.stopPropagation();
    if (out.querySelector("input")) return;
    const inp = document.createElement("input");
    inp.value = format(value).replace(/\u2212/g, "-");
    inp.setAttribute("aria-label", `${label}: type a value`);
    inp.spellcheck = false;
    let done = false;
    const finish = (keep) => {
      if (done) return;
      done = true;
      const v = keep ? parseTyped(inp.value) : null;
      out.textContent = format(value);
      if (v !== null) change(Math.min(max, Math.max(min, step ? min + Math.round((v - min) / step) * step : v)), true);
      el.focus();
    };
    inp.addEventListener("keydown", (ev) => { ev.stopPropagation(); if (ev.key === "Enter") finish(true); else if (ev.key === "Escape") finish(false); });
    inp.addEventListener("blur", () => finish(true));
    out.replaceChildren(inp);
    inp.focus();
    inp.select();
  });
  function show() {
    const t = toT(value);
    // Lit arc: from the minimum, or from the centre for gain-style (bipolar) knobs. Hidden when empty, since a
    // zero-length dash with round caps would still draw a dot.
    let from = 0, len = t * SWEEP;
    if (bipolar) {
      const mid = toT(Math.min(max, Math.max(min, 0)));
      from = Math.min(t, mid) * SWEEP;
      len = Math.abs(t - mid) * SWEEP;
    }
    arc.style.visibility = len < 0.4 ? "hidden" : "visible";
    arc.setAttribute("stroke-dasharray", `${Math.max(0.001, len).toFixed(2)} 200`);
    arc.setAttribute("stroke-dashoffset", (-from).toFixed(2));
    cap.style.transform = `rotate(${(-135 + 270 * t).toFixed(1)}deg)`;
    const text = format(value);
    out.textContent = text;
    el.setAttribute("aria-valuenow", String(value));
    el.setAttribute("aria-valuetext", text);
  }
  function change(v, final) {
    if (v === value && !final) return;
    value = v;
    show();
    opts.onChange && opts.onChange(v, final);
  }

  let drag = null;
  el.addEventListener("pointerdown", (e) => {
    if (e.button !== 0) return;
    if (e.ctrlKey || e.metaKey) { change(def, true); return; }
    el.setPointerCapture(e.pointerId);
    drag = { x: e.clientX, y: e.clientY, t: toT(value), shift: e.shiftKey };
    el.classList.add("drag");
    el.focus();
    e.preventDefault();
  });
  el.addEventListener("pointermove", (e) => {
    if (!drag) return;
    const fine = e.shiftKey ? 0.15 : 1;
    const d = ((drag.y - e.clientY) + (e.clientX - drag.x) * 0.5) / 220 * fine;
    if (e.shiftKey !== drag.shift) { drag = { x: e.clientX, y: e.clientY, t: toT(value), shift: e.shiftKey }; return; } // re-anchor when Shift changes
    change(fromT(drag.t + d), false);
  });
  const end = () => {
    if (!drag) return;
    drag = null;
    el.classList.remove("drag");
    change(value, true);
  };
  el.addEventListener("pointerup", end);
  el.addEventListener("lostpointercapture", end);
  el.addEventListener("dblclick", () => change(def, true));
  el.addEventListener("wheel", (e) => {
    e.preventDefault();
    const dir = (e.deltaY || -e.deltaX) < 0 ? 1 : -1;
    const inc = step && !log ? Math.max(step, (max - min) / 200) / (max - min) : 0.01;
    change(fromT(toT(value) + dir * inc * (e.shiftKey ? 0.25 : 1) * 2), true);
  }, { passive: false });
  el.addEventListener("keydown", (e) => {
    const small = step && !log ? step / (max - min) : 0.01;
    const d = { ArrowUp: small, ArrowRight: small, ArrowDown: -small, ArrowLeft: -small, PageUp: 0.1, PageDown: -0.1 }[e.key];
    if (d !== undefined) change(fromT(toT(value) + d * (e.shiftKey ? 0.25 : 1)), true);
    else if (e.key === "Home") change(min, true);
    else if (e.key === "End") change(max, true);
    else if (e.key === "Delete" || e.key === "Backspace") change(def, true);
    else if (e.key === "Enter") out.click();
    else return;
    e.preventDefault();
  });

  show();
  return {
    el,
    get value() { return value; },
    set(v) { if (!drag && v !== value) { value = v; show(); } },
  };
}
