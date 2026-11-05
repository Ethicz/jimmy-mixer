// Key and dial images, drawn as SVG in the same style as the mixer window.
import { ICON_PATHS } from "../../engine/ui/icons.js";

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
const svgUri = (svg) => "data:image/svg+xml;base64," + Buffer.from(svg, "utf8").toString("base64");
const safeColor = (c, d = "#9aa3b5") => (/^#[0-9a-fA-F]{6}$/.test(c || "") ? c : d);
const iconPaths = (name) => (ICON_PATHS[name] || ICON_PATHS.app).map((d) => `<path d="${esc(d)}"/>`).join("");

// Same fader taper as the mixer: -60 dB at the bottom, 0 dB at 78 %, +12 dB at the top.
const TAPER = [[0, -60], [0.22, -30], [0.5, -12], [0.78, 0], [1, 12]];
export function dbToPos(db) {
  db = Math.min(12, Math.max(-60, db));
  for (let i = 1; i < TAPER.length; i++) {
    const [p0, d0] = TAPER[i - 1], [p1, d1] = TAPER[i];
    if (db <= d1) return p0 + ((db - d0) / (d1 - d0)) * (p1 - p0);
  }
  return 1;
}
export const fmtDb = (db) => (db <= -60 ? "-inf" : (db > 0 ? "+" : "") + db.toFixed(1)) + " dB";

// Icons are Tabler outlines on a 24-unit grid: drawn as strokes, not fills.
const strokeAttrs = (c) => `fill="none" stroke="${c}" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"`;

/** A 144 x 144 key: icon, name, and a status line. state: "on" (accent), "voice" (Voice FX live), "off" (red), or "" (neutral). */
export function keyImage({ icon = "app", color, name = "", line = "", state = "", level = null }) {
  const c = safeColor(color);
  const bg = state === "off" ? ["#c8454a", "#8f2a2e"] : state === "on" ? ["#2f5f93", "#22466e"] : state === "voice" ? ["#7c3aed", "#be185d"] : ["#2d2e33", "#1e1f22"];
  const ink = state ? "#ffffff" : c;
  const bar = level === null ? "" :
    `<rect x="20" y="124" width="104" height="6" rx="1" fill="#000" opacity=".45"/><rect x="20" y="124" width="${(104 * Math.max(0, Math.min(1, level))).toFixed(1)}" height="6" rx="1" fill="${state === "off" ? "#ffffff" : c}"/>`;
  const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="144" height="144" viewBox="0 0 144 144">
<defs><linearGradient id="g" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${bg[0]}"/><stop offset="1" stop-color="${bg[1]}"/></linearGradient></defs>
<rect width="144" height="144" fill="url(#g)"/>
<g transform="translate(48 14) scale(2)" ${strokeAttrs(ink)}>${iconPaths(icon)}</g>
<text x="72" y="88" text-anchor="middle" font-family="Segoe UI, Arial, sans-serif" font-size="20" font-weight="600" fill="#ffffff">${esc(name.slice(0, 12))}</text>
<text x="72" y="112" text-anchor="middle" font-family="Segoe UI, Arial, sans-serif" font-size="17" fill="${state ? "#ffffff" : "#aeb2ba"}">${esc(line.slice(0, 14))}</text>
${bar}</svg>`;
  return svgUri(svg);
}

/** A small icon for the touch strip layout. */
export function dialIcon(icon, color, muted) {
  const c = muted ? "#e5484d" : safeColor(color);
  return svgUri(`<svg xmlns="http://www.w3.org/2000/svg" width="48" height="48" viewBox="0 0 24 24"><g ${strokeAttrs(c)}>${iconPaths(muted ? "muted" : icon)}</g></svg>`);
}
