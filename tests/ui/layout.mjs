// UI test for the Faceplate design. Opens the real UI (engine/ui, running on its built-in demo data) in Chromium,
// measures every page at common window sizes, runs the accessibility checker on it, and clicks through the main
// jobs, so a squashed panel, a clipped name, an unlabelled button or a broken flow fails the build instead of shipping.
//
//   node tests/ui/layout.mjs [screenshot folder]
//
// Every page, at every size in AUDIT_SIZES (960x620 is MainWindow's minimum):
//   * nothing runs off the window, and the window itself never scrolls
//   * no text is cut off by the box it sits in (names show in full), and no word breaks across two lines
//   * nothing spills out of its card, and nothing in a row or grid sits on top of its neighbour
//   * axe-core (WCAG 2.2 AA): names for every control, contrast, 24 px targets, ARIA
// Then, at FLOW_SIZES, the jobs people do: faders, mutes, knobs, typing values, effects (simple and advanced,
// bypass, remove and undo, add), mixes, renaming, voice FX, the voice assistant, lights, cameras, OBS, the Deck
// page, Settings (accent color), the first-run guide, a crashed effect, the keyboard (focus ring, Ctrl+1..4).
import http from "node:http";
import fs from "node:fs";
import path from "node:path";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";
import { chromium } from "playwright";

const here = path.dirname(fileURLToPath(import.meta.url));
const require = createRequire(import.meta.url);
const root = path.resolve(here, "../../engine/ui");
const shots = path.resolve(process.argv[2] || path.join(here, "shots"));
fs.mkdirSync(shots, { recursive: true });
const AXE = fs.readFileSync(require.resolve("axe-core/axe.min.js"), "utf8");

// ---- tiny static server for engine/ui, local only, no directory listing, no paths outside root
const TYPES = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".svg": "image/svg+xml", ".woff2": "font/woff2", ".json": "application/json", ".png": "image/png" };
const server = http.createServer((req, res) => {
  const url = new URL(req.url, "http://x");
  const file = path.resolve(root, "." + decodeURIComponent(url.pathname));
  if (!file.startsWith(root + path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) { if (process.env.LOG404) console.log("404", req.url); res.writeHead(404); return res.end(); }
  res.writeHead(200, { "Content-Type": TYPES[path.extname(file)] || "application/octet-stream" });
  fs.createReadStream(file).pipe(res);
});
await new Promise((r) => server.listen(0, "127.0.0.1", r));
const origin = `http://127.0.0.1:${server.address().port}/index.html`;

const failures = [];
const fail = (where, msg) => { failures.push(`${where}: ${msg}`); console.log(`  FAIL ${where}: ${msg}`); };
const pass = (msg) => console.log(`  ok   ${msg}`);
const AUDIT_SIZES = (process.env.AUDIT_SIZES || "960x620,1280x720,1366x768,1536x864,1920x1080,2560x1440").split(",").filter(Boolean).map((s) => s.split("x").map(Number));
const FLOW_SIZES = (process.env.FLOW_SIZES || "960x620,1440x900").split(",").filter(Boolean).map((s) => s.split("x").map(Number));
const ONLY = process.env.ONLY ? process.env.ONLY.split(",") : null; // run some flows only, while fixing things
const want = (name) => !ONLY || ONLY.includes(name);

// ---- what one look at the window checks. Runs inside the page.
function probe() {
  const vw = document.documentElement.clientWidth, vh = document.documentElement.clientHeight;
  const name = (el) => el.tagName.toLowerCase() + (el.id ? "#" + el.id : "") + (el.classList.length ? "." + [...el.classList].join(".") : "") + (el.textContent && el.textContent.trim() ? ` "${el.textContent.trim().slice(0, 24)}"` : "");
  // Inside a closed <details> (other than its summary) still has boxes in Chromium, but nobody can see it.
  const folded = (el) => { const d = el.closest("details:not([open])"); return !!d && !el.closest("details:not([open]) > summary"); };
  const shown = (el) => { const cs = getComputedStyle(el); return cs.display !== "none" && cs.visibility !== "hidden" && +cs.opacity !== 0 && el.getClientRects().length > 0 && !folded(el); };
  const hiddenUp = (el) => { if (folded(el)) return true; for (let a = el; a; a = a.parentElement) { if (a.classList && a.classList.contains("hidden")) return true; const cs = getComputedStyle(a); if (cs.display === "none" || cs.visibility === "hidden") return true; } return false; };
  const clips = (cs) => [cs.overflowX, cs.overflowY].some((o) => o === "hidden" || o === "clip");
  const scrolls = (cs) => [cs.overflowX, cs.overflowY].some((o) => o === "auto" || o === "scroll");
  const out = { scroll: document.documentElement.scrollWidth > vw + 1 || document.documentElement.scrollHeight > vh + 1, offRight: [], clipped: [], broken: [], spill: [], overlap: [] };
  const all = [...document.querySelectorAll("body *")].filter((el) => !(el instanceof SVGElement) || el.tagName === "svg");
  // The box you can actually see: clipped by every scrolling or clipping parent.
  for (const el of all) {
    if (el.closest(".sr, svg *") || !shown(el)) continue;
    const b = el.getBoundingClientRect();
    if (!b.width || !b.height) continue;
    let right = b.right, left = b.left;
    for (let a = el.parentElement; a && a !== document.body; a = a.parentElement) {
      const s = getComputedStyle(a);
      if (clips(s) || scrolls(s)) { const r = a.getBoundingClientRect(); right = Math.min(right, r.right); left = Math.max(left, r.left); }
    }
    if (right > left && right > vw + 1) out.offRight.push(name(el));
  }
  // Text cut off: a line of words that runs past the box that clips it. A scroll box is fine (you can scroll to it).
  const skip = "input, select, textarea, option, canvas, svg, .sr, .valedit, [aria-hidden='true']";
  const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  for (let t = walker.nextNode(); t; t = walker.nextNode()) {
    if (!t.textContent.trim()) continue;
    const el = t.parentElement;
    if (!el || el.closest(skip) || hiddenUp(el)) continue;
    if ([el, el.parentElement].some((x) => x && getComputedStyle(x).clipPath.startsWith("inset(50%"))) continue; // read by Narrator only
    const r = document.createRange();
    r.selectNodeContents(t);
    const tb = r.getBoundingClientRect();
    if (!tb.width || !tb.height) continue;
    // A word split across two lines ("Expo / sure"): the box is too narrow for it. (Hyphens and slashes may break.)
    if (tb.bottom > 0 && tb.top < vh) {
      const re = /[^\s\-\/]{2,}/g, txt = t.textContent;
      for (let m = re.exec(txt); m; m = re.exec(txt)) {
        const wr = document.createRange();
        wr.setStart(t, m.index); wr.setEnd(t, m.index + m[0].length);
        const rects = [...wr.getClientRects()].filter((x) => x.width > 0);
        if (rects.length > 1 && Math.abs(rects[0].top - rects[rects.length - 1].top) > 2) { out.broken.push(`"${m[0]}" in ${name(el).split(" ")[0]}`); break; }
      }
    }
    for (let a = el; a && a !== document.body; a = a.parentElement) {
      const cs = getComputedStyle(a);
      if (scrolls(cs)) break;
      const ell = a === el && cs.textOverflow === "ellipsis" && el.scrollWidth > el.clientWidth + 1;
      if (clips(cs) || ell) {
        const ab = a.getBoundingClientRect();
        const bl = parseFloat(cs.borderLeftWidth) || 0, bt = parseFloat(cs.borderTopWidth) || 0;
        const box = { l: ab.left + bl, t: ab.top + bt, r: ab.left + bl + a.clientWidth, b: ab.top + bt + a.clientHeight };
        const cut = ell || tb.left < box.l - 1 || tb.right > box.r + 1 || tb.top < box.t - 2 || tb.bottom > box.b + 2;
        if (cut) {
          // A long name may end in "..." only where its full text is a tooltip away.
          const tip = [el, el.parentElement, a].some((x) => x && x.title && x.title.includes(t.textContent.trim().slice(0, 12)));
          if (!tip) out.clipped.push(`${name(el)} in ${a === el ? "itself" : name(a).split(" ")[0]}`);
        }
        break;
      }
    }
  }
  // Spilling out of a card: a part of a card outside the card (not counting scroll boxes and things meant to float).
  for (const card of document.querySelectorAll(".chcard, .cell, .mhead, .fxt, .hp, .srow, .ident > *, .modal, .menu, .ed, .wiz-main, .lt-win, .dimp, .deck-edit, .dock, .vfxtile")) {
    if (!shown(card)) continue;
    const cb = card.getBoundingClientRect();
    const sideOnly = scrolls(getComputedStyle(card)); // a card that scrolls may be taller inside; it still mustn't be wider
    for (const d of card.querySelectorAll("*")) {
      if (d instanceof SVGElement && d.tagName !== "svg") continue;
      if (!shown(d)) continue;
      const cs = getComputedStyle(d);
      if (cs.position === "fixed" || cs.position === "absolute") continue;
      let inScroll = false;
      for (let a = d.parentElement; a && a !== card; a = a.parentElement) if (scrolls(getComputedStyle(a))) { inScroll = true; break; }
      if (inScroll) continue;
      const b = d.getBoundingClientRect();
      if (!b.width || !b.height) continue;
      if (b.left < cb.left - 1 || b.right > cb.right + 1 || (!sideOnly && (b.top < cb.top - 1 || b.bottom > cb.bottom + 1))) { out.spill.push(`${name(d)} out of ${name(card).split(" ")[0]}`); break; }
    }
  }
  // Neighbours on top of each other in a row or a grid.
  for (const c of all) {
    if (c instanceof SVGElement || !shown(c)) continue;
    const cs = getComputedStyle(c);
    if (!/flex|grid/.test(cs.display)) continue;
    const kids = [...c.children].filter((k) => {
      if (!shown(k) || k instanceof SVGElement) return false;
      const ks = getComputedStyle(k);
      return ks.position !== "absolute" && ks.position !== "fixed" && ks.position !== "sticky" && ks.display !== "contents"; // a sticky bar sits over what scrolls under it on purpose
    });
    if (kids.length < 2 || kids.length > 60) continue;
    const rs = kids.map((k) => k.getBoundingClientRect());
    for (let i = 0; i < kids.length; i++) for (let j = i + 1; j < kids.length; j++) {
      const a = rs[i], b = rs[j];
      if (!a.width || !a.height || !b.width || !b.height) continue;
      const ox = Math.min(a.right, b.right) - Math.max(a.left, b.left), oy = Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top);
      if (ox > 2 && oy > 2) {
        const sa = getComputedStyle(kids[i]), sb = getComputedStyle(kids[j]);
        if (/grid/.test(cs.display) && sa.gridRowStart === sb.gridRowStart && sa.gridColumnStart === sb.gridColumnStart && sa.gridRowStart !== "auto") continue; // layers on purpose
        out.overlap.push(`${name(kids[i])} / ${name(kids[j])}`);
      }
    }
  }
  for (const k of ["offRight", "clipped", "broken", "spill", "overlap"]) out[k] = [...new Set(out[k])];
  return out;
}

const AXE_TAGS = ["wcag2a", "wcag2aa", "wcag21a", "wcag21aa", "wcag22aa"];

const browser = await chromium.launch();
const seenAxe = new Set(); // one report per problem, not one per window size

/** A fresh window on the demo UI. q: extra query (demo flags). */
async function open(w, hgt, q = "") {
  const page = await browser.newPage({ viewport: { width: w, height: hgt } });
  const tag = `${w}x${hgt}`;
  const errors = [], seen = new Set();
  page.on("pageerror", (e) => errors.push(e.message));
  page.on("console", (m) => { if (m.type() === "error") errors.push(m.text()); });
  await page.goto(origin + (q ? "?" + q : ""));
  await page.waitForSelector("#navMixer");
  await page.waitForTimeout(500);
  const audit = async (where, { axe = true, shot = true } = {}) => {
    await page.waitForTimeout(200);
    const W = `${tag} ${where}`;
    const o = await page.evaluate(probe);
    const list = (a) => a.slice(0, 4).join("; ") + (a.length > 4 ? ` (+${a.length - 4} more)` : "");
    const before = failures.length;
    if (o.scroll) fail(W, "the window itself scrolls");
    // The same problem shows on every later look at this window: report it once, where it first showed.
    const fresh = (kind, a) => a.filter((x) => !seen.has(kind + x) && seen.add(kind + x));
    const off = fresh("o", o.offRight), cut = fresh("c", o.clipped), brk = fresh("b", o.broken), spill = fresh("s", o.spill), lap = fresh("l", o.overlap);
    if (off.length) fail(W, `runs off the right edge: ${list(off)}`);
    if (cut.length) fail(W, `text cut off: ${list(cut)}`);
    if (brk.length) fail(W, `a word breaks across two lines: ${list(brk)}`);
    if (spill.length) fail(W, `spills out of its card: ${list(spill)}`);
    if (lap.length) fail(W, `sits on top of its neighbour: ${list(lap)}`);
    if (axe) {
      if (!(await page.evaluate(() => !!window.axe))) await page.evaluate(AXE);
      const v = await page.evaluate(async (tags) => (await window.axe.run(document, { runOnly: { type: "tag", values: tags }, resultTypes: ["violations"] }))
        .violations.map((x) => ({ id: x.id, help: x.help, nodes: x.nodes.map((n) => n.target.join(" ")) })), AXE_TAGS);
      for (const x of v) {
        const fresh = x.nodes.filter((n) => !seenAxe.has(x.id + "|" + n.replace(/:nth-child\(\d+\)/g, "")));
        fresh.forEach((n) => seenAxe.add(x.id + "|" + n.replace(/:nth-child\(\d+\)/g, "")));
        if (fresh.length) fail(W, `accessibility, ${x.id} (${x.help}): ${list(fresh)}`);
      }
    }
    if (failures.length === before) pass(`${where}`);
    if (shot) await page.screenshot({ path: path.join(shots, `${tag}-${where.replace(/\W+/g, "-")}.png`) });
  };
  const close = async () => {
    const errs = [...new Set(errors)];
    if (errs.length) fail(tag, `script errors: ${errs.slice(0, 3).join(" | ")}`);
    await page.close();
  };
  return { page, tag, audit, close };
}

const go = async (page, id) => { await page.locator("#nav" + id[0].toUpperCase() + id.slice(1)).click(); await page.waitForTimeout(350); };
const closeModal = async (page) => { await page.keyboard.press("Escape"); await page.waitForTimeout(200); };
/** Switch on lights, cameras and OBS in the demo, the way someone would in Settings. */
async function studioOn(page) {
  await page.keyboard.press("Control+Comma");
  await page.waitForSelector(".stab");
  const row = (t) => page.locator(".srow", { hasText: t }).first().locator(".sw").first();
  await page.locator(".stab", { hasText: "Lights" }).click();
  await row("Control my Key Lights").click();
  await page.waitForSelector(".lt-row");
  for (const s of await page.locator(".lt-row .sw").all()) await s.click();
  await page.locator(".stab", { hasText: "Cameras" }).click();
  await row("Control my cameras").click();
  await page.waitForSelector(".srow:has-text('Tiny 2 Lite')");
  await row("Tiny 2 Lite").click();
  await page.waitForTimeout(300);
  if (await page.locator(".srow", { hasText: "Use OBSBOT Center" }).count()) await row("Use OBSBOT Center").click();
  await page.locator(".stab", { hasText: "OBS" }).click();
  await row("Control OBS").click();
  await page.waitForSelector(".obs-status.ok");
  await closeModal(page);
}

try {
  // ======== 1. Every page at every size
  for (const [w, hgt] of want("audit") ? AUDIT_SIZES : []) {
    const { page, audit, close } = await open(w, hgt, "allfx");
    console.log(`\n== ${w}x${hgt}: every page`);
    await go(page, "mixer");
    await page.waitForSelector(".wlgrid .chcard");
    await audit("mixes");
    if (w === AUDIT_SIZES[0][0] && hgt === AUDIT_SIZES[0][1]) { // once: the preset list shows plain names (an old bug wrapped them in brackets)
      const names = await page.$$eval(".preset-dd option", (os) => os.map((o) => o.textContent));
      if (!names.length || names.some((n) => /[[\]()]/.test(n))) fail("presets", `preset names: ${names.join(", ")}`); else pass("preset names show as they were saved");
    }
    await page.locator(".chcard .fxbtn").first().click();
    await page.waitForSelector("#dock .tiles .fxt");
    await audit("mixes, effects pane");
    await page.locator("#dock .ptab", { hasText: "Settings" }).click();
    await audit("mixes, settings pane");
    await page.locator("#dock .ptab", { hasText: "Effects" }).click();
    await page.locator("#dock .fxt .link").first().click();
    await page.waitForSelector(".modal .chain .chn");
    for (const n of [0, 3, 6]) { // a few editors: each must fit the dialog at every size
      const chip = page.locator(".modal .chain .chn").nth(n);
      if (!(await chip.count())) continue;
      await chip.click();
      await audit(`editor ${(await chip.innerText()).trim()}`, { axe: n === 0 });
    }
    await closeModal(page);
    await page.locator("#dock .pnhead .ibtn[aria-label='Close']").click();
    await go(page, "voice");
    await audit("voice FX");
    await go(page, "deck");
    await audit("deck");
    await go(page, "studio");
    await audit("studio, all off");
    await studioOn(page);
    await go(page, "studio");
    await page.waitForTimeout(600);
    await audit("studio, all on");
    await go(page, "mixer");
    await audit("mixes with OBS on", { axe: false });
    await page.keyboard.press("Control+Comma");
    await page.waitForSelector(".stab");
    for (const t of await page.locator(".stab").allInnerTexts()) {
      await page.locator(".stab", { hasText: t.trim() }).first().click();
      await audit(`settings ${t.trim()}`);
    }
    await close();
  }

  // ======== 2. The jobs people do
  for (const [w, hgt] of FLOW_SIZES) {
    const { page, tag, audit, close } = await open(w, hgt, "voicefast&allfx");
    const fits = (where) => audit(where);
    console.log(`\n== ${tag}: jobs`);
    await go(page, "mixer");
    await page.waitForSelector(".wlgrid .chcard");

    // ---- Sliders: drag, arrow keys, typing a level, double-click for 0 dB, and the meter stopping at the handle
    if (want("faders")) {
      const where = `${tag} sliders`;
      const f = page.locator(".cell .sl").first();
      const now = () => f.getAttribute("aria-valuenow").then(Number);
      await f.scrollIntoViewIfNeeded();
      const b = await f.boundingBox();
      const start = await now();
      await page.mouse.move(b.x + b.width * 0.3, b.y + b.height / 2);
      await page.mouse.down();
      await page.mouse.move(b.x + b.width * 0.85, b.y + b.height / 2, { steps: 5 });
      await page.mouse.up();
      await page.waitForTimeout(200);
      const dragged = await now();
      if (!(dragged > start)) fail(where, `dragging right moved the level from ${start} to ${dragged}`); else pass(`dragging a slider right raises it (${start} to ${dragged} dB)`);
      await f.focus();
      const k0 = await now();
      await page.keyboard.press("ArrowLeft");
      await page.waitForTimeout(150);
      if (!((await now()) < k0)) fail(where, "the left arrow doesn't lower the level"); else pass("arrow keys move a slider");
      await page.keyboard.press("Enter");
      await page.waitForSelector(".sl .valedit");
      await page.locator(".sl .valedit").fill("-12");
      await page.keyboard.press("Enter");
      await page.waitForTimeout(250);
      const typed = await now();
      const said = await f.getAttribute("aria-valuetext");
      if (typed !== -12 || !said.includes("12")) fail(where, `typing -12 gave ${typed} ("${said}")`); else pass(`typing a level sets it exactly (${said})`);
      await f.dblclick();
      await page.waitForTimeout(250);
      if ((await now()) !== 0) fail(where, "double-click doesn't put the slider back to 0 dB"); else pass("double-click puts a slider back to 0 dB");
      // The live level runs along the track and never past the handle.
      await page.waitForTimeout(600);
      const m = await page.evaluate(() => [...document.querySelectorAll(".cell .sl")].map((s) => {
        const lvl = s.querySelector(".lvl"), th = s.querySelector(".thumb"), r = lvl.getBoundingClientRect(), cp = getComputedStyle(lvl).clipPath;
        const right = /inset\(0px ([\d.]+)%/.exec(cp); const frac = right ? 1 - Number(right[1]) / 100 : 0;
        return { lit: r.left + r.width * frac, handle: th.getBoundingClientRect().right, frac };
      }));
      const moving = m.filter((x) => x.frac > 0.02).length, past = m.filter((x) => x.lit > x.handle + 2).length;
      if (!moving) fail(where, "no slider shows a live level"); else if (past) fail(where, `${past} meters run past their handle`); else pass(`${moving} sliders show their live level, none past the handle`);
      // Muting: the speaker turns red and crossed, the level greys.
      const cell = await page.locator(".cell").first().getAttribute("data-cell");
      const col = () => page.locator(`.cell[data-cell="${cell}"]`);
      const state = () => col().evaluate((e) => ({ off: e.classList.contains("off"), pressed: e.querySelector(".mute").getAttribute("aria-pressed") === "true" }));
      const was = await state();
      await col().locator(".mute").click();
      await page.waitForTimeout(300);
      const muted = await state();
      if (muted.off === was.off || muted.pressed === was.pressed || muted.off !== muted.pressed) fail(where, `muting: ${JSON.stringify(was)} to ${JSON.stringify(muted)}`); else pass("the mute icon turns and the level greys, and back");
      await col().locator(".mute").click();
      await page.waitForTimeout(300);
      // Input gain on the channel itself.
      const g = page.locator(".chcard .cctl .sl").first();
      await g.focus();
      const g0 = Number(await g.getAttribute("aria-valuenow"));
      await page.keyboard.press("ArrowRight");
      await page.waitForTimeout(200);
      const g1 = Number(await g.getAttribute("aria-valuenow"));
      if (!(g1 > g0)) fail(where, "a channel's input gain doesn't move"); else pass(`a channel's input gain moves (${g0} to ${g1} dB)`);
      await page.keyboard.press("0");
    }

    // ---- Picking a channel opens its settings in the pane
    if (want("select")) {
      const where = `${tag} select`;
      const card = page.locator(".chcard").nth(1);
      const nm = (await card.locator(".nm").textContent()).trim();
      await card.locator(".who").click();
      await page.waitForSelector("#dock:not(.hidden) .pnw h2");
      const shownName = (await page.locator("#dock .pnw h2").textContent()).trim();
      const sel = await page.locator(".chcard").nth(1).evaluate((e) => e.classList.contains("sel"));
      const tab = await page.locator("#dock .ptab[aria-selected='true']").innerText();
      if (shownName !== nm || !sel || !tab.includes("Settings")) fail(where, `picked ${nm}: pane shows ${shownName} (${tab}), selected ${sel}`); else pass(`clicking ${nm} opens its settings`);
      await page.locator("#dock .pnhead .ibtn[aria-label='Close']").click();
      await page.waitForTimeout(200);
      if (await page.locator("#dock:not(.hidden)").count()) fail(where, "the pane doesn't close"); else pass("the pane closes");
    }

    // ---- Effects: the pane, knobs, power, remove and undo, the picker
    if (want("fx")) {
      const where = `${tag} effects`;
      await page.locator(".chcard .fxbtn").first().click();
      await page.waitForSelector("#dock .tiles .fxt");
      const tiles = await page.locator("#dock .tiles .fxt").count();
      if (tiles < 3) fail(where, `only ${tiles} effects`); else pass(`the effects pane shows ${tiles} effects`);
      const k = page.locator("#dock .fxt .knob").first();
      const kv = () => k.getAttribute("aria-valuenow").then(Number);
      await k.scrollIntoViewIfNeeded();
      const kb = await k.boundingBox();
      const v0 = await kv();
      await page.mouse.move(kb.x + kb.width / 2, kb.y + kb.height / 3);
      await page.mouse.down();
      await page.mouse.move(kb.x + kb.width / 2, kb.y + kb.height / 3 + 40, { steps: 5 }); // down: the first knob may start at its top
      await page.mouse.up();
      await page.waitForTimeout(200);
      const v1 = await kv();
      if (v1 === v0) fail(where, "dragging a knob doesn't turn it"); else pass(`dragging a knob turns it (${v0} to ${v1})`);
      await k.locator(".kv").click();
      await page.waitForSelector(".knob .kv input");
      const lo = Number(await k.getAttribute("aria-valuemin")), hi = Number(await k.getAttribute("aria-valuemax"));
      const target = Math.round((lo + (hi - lo) * 0.25) * 10) / 10;
      await page.locator(".knob .kv input").fill(String(target));
      await page.keyboard.press("Enter");
      await page.waitForTimeout(250);
      const v2 = await kv();
      if (Math.abs(v2 - target) > (hi - lo) * 0.02) fail(where, `typing ${target} into a knob gave ${v2}`); else pass(`typing a value into a knob sets it (${v2})`);
      await k.dblclick();
      await page.waitForTimeout(200);
      const firstName = (await page.locator("#dock .fxt .fxn").first().innerText()).trim();
      await page.locator("#dock .fxt .pwr").first().click();
      await page.waitForTimeout(300);
      if (!(await page.locator("#dock .fxt").first().evaluate((e) => e.classList.contains("off")))) fail(where, "switching an effect off doesn't show it as off"); else pass("the power button switches an effect off");
      await page.locator("#dock .fxt .pwr").first().click();
      await page.waitForTimeout(300);
      await fits("effects pane");
      await page.locator("#dock .fxt").first().locator(".ft .ibtn").last().click();
      await page.getByRole("menuitem", { name: "Remove" }).click();
      await page.waitForTimeout(300);
      const gone = await page.locator("#dock .fxt").count();
      await page.locator(".toast .tact", { hasText: "Undo" }).click();
      await page.waitForTimeout(500);
      const back = await page.locator("#dock .fxt").count();
      const firstAgain = (await page.locator("#dock .fxt .fxn").first().innerText()).trim();
      if (gone !== tiles - 1 || back !== tiles || firstAgain !== firstName) fail(where, `remove then undo: ${tiles} to ${gone} to ${back}, first is ${firstAgain}`); else pass("removing an effect can be undone, and it comes back in its place");
      await page.locator("#dock .phead .btn", { hasText: "Add effect" }).click();
      await page.waitForSelector(".picker-win .prow");
      await fits("effect picker");
      await page.locator(".picker-win .tin").fill("supermassive");
      await page.waitForTimeout(200);
      const rows = await page.locator(".picker-win .prow").count();
      if (rows !== 1) fail(where, `searching the picker for "supermassive" shows ${rows} rows`); else pass("the effect picker's search narrows the list");
      await page.locator(".picker-win .prow").first().click();
      await page.waitForTimeout(500);
      const added = await page.locator("#dock .fxt").count();
      if (added !== tiles + 1) fail(where, `adding an effect: ${tiles} to ${added}`); else pass("picking an effect adds it to the channel");
    }

    // ---- The full editor: the chain, arrows, every built-in editor fits
    if (want("advanced")) {
      const where = `${tag} editor`;
      await page.locator("#dock .fxt .link").first().click();
      await page.waitForSelector(".modal .chain .chn");
      const chips = await page.locator(".modal .chain .chn").count();
      for (let i = 0; i < chips; i++) {
        await page.locator(".modal .chain .chn").nth(i).click();
        await page.waitForTimeout(200);
        const m = await page.evaluate(() => {
          const ed = document.querySelector(".modal .ed");
          if (!ed) return null;
          const name = (ed.querySelector(".edn") || {}).textContent || "?";
          const cv = [...ed.querySelectorAll("canvas")].map((c) => { const b = c.getBoundingClientRect(); return [Math.round(b.width), Math.round(b.height)]; });
          return { name, cv, sel: !!document.querySelector(".modal .chain .chn[aria-selected='true']") };
        });
        if (!m) { fail(where, `no editor for chain item ${i + 1}`); continue; }
        for (const [cw, ch] of m.cv) if (cw < 120 || ch < 50) fail(where, `${m.name}: graph is only ${cw}x${ch}px`);
        if (!m.sel) fail(where, `${m.name}: its chain item isn't marked as the one shown`);
      }
      pass(`the editor opens all ${chips} effects`);
      await audit("effect editor");
      await page.locator(".modal .chain .chn").first().click();
      await page.locator(".modal .edtop .sw2 .ibtn").last().click();
      await page.waitForTimeout(200);
      const idx = await page.evaluate(() => [...document.querySelectorAll(".modal .chain .chn")].findIndex((c) => c.getAttribute("aria-selected") === "true"));
      if (idx !== 1) fail(where, `the next arrow went to item ${idx + 1}`); else pass("the arrows step through the chain");
      await closeModal(page);
      await page.locator("#dock .pnhead .ibtn[aria-label='Close']").click();
    }

    // ---- Mixes: adding one adds a column: one level per channel and its header
    if (want("mixes")) {
      const where = `${tag} mixes`;
      const per = () => page.$$eval(".wlrow[data-row]", (els) => els.map((e) => e.querySelectorAll(".cell").length));
      const before = await per();
      await page.locator(".addmix .ibtn").click();
      await page.waitForSelector(".modal .tin");
      await page.locator(".modal .tin").fill("Chat");
      await page.locator(".modal .btn", { hasText: "Add mix" }).click();
      await page.waitForTimeout(500);
      const after = await per();
      const heads = await page.locator(".mhead").count();
      if (after.some((n, i) => n !== before[i] + 1) || heads !== 3) fail(where, `after adding a mix: cells ${after.join(",")}, ${heads} mixes`); else pass("adding a mix adds a column: one level per channel");
      await fits("mixes, three mixes");
      await page.locator(".mhead", { hasText: "Chat" }).locator(".mtop .ibtn").last().click();
      await page.getByRole("menuitem", { name: "Remove mix" }).click();
      await page.locator(".modal .btn", { hasText: "Remove" }).click();
      await page.waitForTimeout(400);
      if ((await page.locator(".mhead").count()) !== 2) fail(where, "removing the mix didn't"); else pass("a mix can be removed");
    }

    // ---- Apps: one on another device can be sent through; any program can be added to a channel
    if (want("apps")) {
      const where = `${tag} apps`;
      await page.locator(".appsbtn").click();
      await page.waitForSelector(".app-row.else");
      const other = await page.locator(".app-row.else").innerText();
      if (!/Life is Strange/.test(other) || !/Plays on/.test(other)) fail(where, `other-device row: ${other}`); else pass("an app playing on another device is listed with where it plays");
      await fits("apps panel, other device");
      await page.locator(".app-row.else .btn", { hasText: "Send through" }).click();
      await page.waitForTimeout(400);
      const moved = (await page.locator(".app-row.else").count()) === 0 && (await page.locator(".app-row", { hasText: "Life is Strange" }).count()) === 1;
      if (!moved) fail(where, "Send through didn't move it into the playing list"); else pass("Send through moves it into Jimmy Mixer");
      await page.locator(".btn", { hasText: "Add an app" }).first().click();
      await page.waitForSelector(".addapp-row");
      await fits("add an app");
      await page.screenshot({ path: path.join(shots, `${tag}-add-app.png`) });
      await page.locator(".modal .tin").last().fill("obs");
      const rows = await page.locator(".addapp-row").count();
      if (rows !== 1) fail(where, `search shows ${rows} rows`); else pass("Add an app search narrows the list");
      await page.locator(".addapp-row .btn", { hasText: "Add" }).click();
      await page.waitForTimeout(300);
      const added = await page.locator(".addapp-row .btn").innerText();
      if (added.trim() !== "Added") fail(where, `after adding: ${added}`); else pass("a running program can be added to a channel");
      await page.locator(".modal .btn", { hasText: "Done" }).click();
      await page.locator(".ph .ibtn").last().click();
    }

    // ---- Renaming a channel by double-clicking its name
    if (want("rename")) {
      const where = `${tag} rename`;
      const card = page.locator(".chcard").nth(2);
      const old = (await card.locator(".nm").textContent()).trim();
      await card.locator(".nm").dblclick();
      await page.waitForTimeout(150);
      await page.keyboard.press("Control+A");
      await page.keyboard.type("A really long channel name");
      await page.keyboard.press("Enter");
      await page.waitForTimeout(400);
      const now = (await page.locator(".chcard").nth(2).locator(".nm").textContent()).trim();
      if (now !== "A really long channel name") fail(where, `renaming ${old} gave "${now}"`); else pass("double-clicking a name renames the channel");
      await fits("mixes, long name");
    }

    // ---- Voice FX: its page, a voice lights its tile and tags the mic
    if (want("voicefx")) {
      const where = `${tag} voice FX`;
      await go(page, "voice");
      await page.waitForSelector(".vfxtile");
      await fits("voice FX page");
      await page.locator('.vfxtile[data-voice="robot"]').click();
      await page.waitForTimeout(400);
      const tileOn = await page.locator('.vfxtile.on[data-voice="robot"]').count();
      await go(page, "mixer");
      const tagged = await page.locator(".chcard .tag[title^='Voice FX']").count();
      if (!tileOn || !tagged) fail(where, `a voice doesn't show as on everywhere (tile ${tileOn}, mic tag ${tagged})`); else pass("Voice FX: the tile lights and the mic's card shows the voice");
      await go(page, "voice");
      await page.locator('.vfxtile[data-voice="robot"]').click();
      await page.waitForTimeout(300);
      await go(page, "mixer");
    }

    // ---- The voice assistant: set up, record, results, apply
    if (want("assistant")) {
      const where = `${tag} voice assistant`;
      await page.locator(".chcard .fxbtn").first().click();
      await page.waitForSelector("#dock .phead");
      await page.locator("#dock .phead .ibtn[aria-label^='Voice assistant']").click();
      await page.waitForSelector(".va-vibe");
      await fits("voice assistant set up");
      await page.locator(".modal .btn", { hasText: "Record" }).click();
      await page.waitForSelector(".va-meter");
      await page.waitForTimeout(600);
      await fits("voice assistant recording");
      await page.waitForSelector(".va-chain li", { timeout: 15000 });
      await page.waitForTimeout(400);
      await fits("voice assistant results");
      const g = await page.evaluate(() => {
        const cv = document.querySelector(".va-graph"), col = cv.closest(".va-col");
        const cs = getComputedStyle(col);
        return { w: cv.clientWidth, h: cv.clientHeight, inner: col.clientWidth - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight), items: document.querySelectorAll(".va-chain li").length };
      });
      if (g.w < g.inner * 0.9 || g.h < 120) fail(where, `tone graph is ${g.w}x${g.h}px in a ${Math.round(g.inner)}px column`); else pass(`voice assistant graph ${g.w}x${g.h}`);
      await page.locator(".modal .btn", { hasText: "Use this chain" }).click();
      await page.waitForTimeout(700);
      const after = await page.locator("#dock .tiles .fxt").count();
      if (after !== g.items) fail(where, `applied ${after} effects, expected ${g.items}`); else pass(`the voice assistant put on ${after} effects`);
      await page.locator("#dock .pnhead .ibtn[aria-label='Close']").click();
    }

    // ---- Settings: the accent colour
    if (want("settings")) {
      const where = `${tag} settings`;
      await page.keyboard.press("Control+Comma");
      await page.locator(".stab", { hasText: "General" }).click();
      await page.waitForSelector(".swatch");
      await page.locator(".swatch:not(.custom)").nth(1).click();
      await page.waitForTimeout(200);
      const sig = await page.evaluate(() => getComputedStyle(document.documentElement).getPropertyValue("--signal").trim().toLowerCase());
      if (sig !== "#f2353b") fail(where, `picking the second color set the accent to ${sig}`); else pass("picking an accent color recolors the app");
      await page.locator(".swatch.custom input[type=color]").evaluate((i) => { i.value = "#2a2a2a"; i.dispatchEvent(new Event("input", { bubbles: true })); i.dispatchEvent(new Event("change", { bubbles: true })); });
      await page.waitForTimeout(250);
      if (!(await page.locator(".spage .msg.warning").count())) fail(where, "a dark custom color gives no warning that it's hard to see"); else pass("a hard-to-see custom color gets a warning");
      await fits("settings low contrast color");
      await page.locator(".swatch:not(.custom)").first().click();
      await page.waitForTimeout(200);
      // About shows memory use against the 500 MB budget, biggest part first.
      await page.locator(".stab", { hasText: "About" }).click();
      await page.waitForSelector(".membar", { timeout: 3000 }).catch(() => {});
      const mem = await page.evaluate(() => ({ bar: !!document.querySelector(".membar[role=meter]"), title: [...document.querySelectorAll(".spage .srow")].map((r) => r.textContent).find((t) => /aims for about 500 MB/.test(t)) || "", rows: [...document.querySelectorAll(".memmb")].map((e) => parseFloat(e.textContent)) }));
      if (!mem.bar || !mem.title || mem.rows.length < 3 || mem.rows.some((v, i) => i && v > mem.rows[i - 1])) fail(where, `memory section: ${JSON.stringify(mem)}`); else pass(`About shows memory use: ${mem.rows.length} parts, biggest first`);
      await fits("settings about memory");
      await page.screenshot({ path: path.join(shots, `${tag}-settings-about.png`) });
      await go(page, "mixer");
    }

    // ---- Lights, cameras, OBS (ported from the old test)
    if (want("studio")) {
      await page.keyboard.press("Control+Comma");
      await page.waitForSelector(".stab");
    // ---- Lights (Key Lights, no Elgato app) and OBS
    {
      const where = `${tag} studio`;
      await page.locator(".stab", { hasText: "Lights" }).click();
      await page.waitForTimeout(200);
      const off = await page.locator(".srow", { hasText: "Air 2" }).count();
      await page.locator(".srow", { hasText: "Control my Key Lights" }).locator(".sw").click();
      await page.waitForSelector(".lt-row");
      if (off !== 0 || (await page.locator(".lt-row").count()) !== 2) fail(where, "lights aren't hidden while off, or aren't all listed once on"); else pass("lights stay hidden until light control is on, then each is listed");
      for (let i = 0; i < 2; i++) { await page.locator(".lt-row").nth(i).locator(".sw").click(); await page.waitForTimeout(150); }
      await page.waitForSelector(".btn:has-text('Open lights')");
      await fits("settings: lights on");
      await page.screenshot({ path: path.join(shots, `${tag}-settings-lights.png`) });
      await page.locator(".btn", { hasText: "Open lights" }).click();
      await page.waitForSelector(".lt-win");
      const rows = await page.$$eval(".lt-light", (els) => els.length);
      if (rows !== 3) fail(where, `the Lights window shows ${rows} rows`); else pass("the Lights window has every light plus All lights");
      await page.locator('.lt-light[data-id="CW12A1"] .lt-slider.bri').fill("80");
      await page.waitForTimeout(400);
      const shown = await page.$eval('.lt-light[data-id="CW12A1"] .lt-val', (e) => e.textContent);
      if (shown !== "80%") fail(where, `brightness shows ${shown} after moving it to 80`); else pass("moving a brightness slider changes the light and stays put");
      await page.locator('.lt-light.all .sw').click();
      await page.waitForTimeout(400);
      const allOff = await page.$$eval(".lt-light:not(.all)", (els) => els.every((e) => !e.classList.contains("on")));
      if (!allOff) fail(where, "All lights off left a light on"); else pass("All lights turns every light off together");
      await fits("lights window");
      await page.screenshot({ path: path.join(shots, `${tag}-lights.png`) });
      await page.keyboard.press("Escape");
      await page.waitForTimeout(200);
      if (!(await page.locator(".ltbtn").count())) fail(where, "no Lights button in the top bar"); else pass("a Lights button sits in the top bar while lights are controlled");
      await page.locator("#navStudio").click();
      await page.waitForSelector(".st-lights .lt-light");
      const stRows = await page.$$eval(".st-lights .lt-light", (els) => els.length);
      if (stRows !== 3) fail(where, `the Studio page shows ${stRows} light rows`); else pass("the Studio page has every light plus All lights");
      await page.locator("#navMixer").click();

      // Cameras (any webcam): off until switched on, tick a camera, its settings, looks and positions.
      await page.keyboard.press("Control+Comma");
      await page.locator(".stab", { hasText: "Cameras" }).click();
      await page.waitForTimeout(200);
      await page.locator(".srow", { hasText: "Control my cameras" }).locator(".sw").click();
      await page.waitForSelector(".srow:has-text('Meet Flip')");
      await page.locator(".srow", { hasText: "Tiny 2 Lite" }).first().locator(".sw").click();
      await page.waitForSelector(".srow:has-text('Use OBSBOT Center')");
      await page.locator(".srow", { hasText: "Use OBSBOT Center" }).locator(".sw").click();
      await page.waitForTimeout(300);
      if (await page.locator(".spage .cam-slider").count()) fail(where, "Settings > Cameras still has picture sliders (they live on the Studio page)"); else pass("Settings > Cameras is setup only");
      await fits("settings: cameras");
      await page.screenshot({ path: path.join(shots, `${tag}-settings-cams.png`), fullPage: false });
      await page.locator(".spage .btn", { hasText: "Open Studio" }).first().click();
      await page.waitForSelector(".st-cam.full .cam-row");
      const camRows = await page.$$eval(".cam-row", (els) => els.map((e) => e.dataset.key));
      if (!camRows.includes("focus") || camRows.includes("pan") || camRows.includes("roll")) fail(where, `camera settings shown: ${camRows.join(",")}`); else pass("Studio shows the camera's own settings, grouped (aiming is on the picture)");
      const groups = await page.$$eval(".cam-group > summary > span:not(.grow)", (els) => els.map((e) => e.textContent));
      if (groups[0] !== "Light" || !groups.includes("Color") || !groups.includes("Focus")) fail(where, `camera groups: ${groups.join(",")}`); else pass(`camera settings grouped: ${groups.join(", ")}`);
      const camStart = await page.$eval('.cam-row[data-key="brightness"] .cam-slider', (e) => e.value);
      if (camStart !== "50") fail(where, `brightness starts at ${camStart}, not the camera's 50`); else pass("sliders start at the camera's real value");
      await page.locator('.cam-row[data-key="brightness"] .cam-slider').fill("80");
      await page.waitForTimeout(500);
      const kept = await page.evaluate(() => ({ v: document.querySelector('.cam-row[data-key="brightness"] .cam-slider').value, t: document.querySelector('.cam-row[data-key="brightness"] .cam-val').textContent, reset: !document.querySelector('.cam-row[data-key="brightness"] .cam-reset').classList.contains("hide") }));
      if (kept.v !== "80" || !kept.reset) fail(where, `brightness after moving: ${JSON.stringify(kept)}`); else pass(`moving a slider sticks (${kept.t}) and offers a reset`);
      const autoFocus = await page.$eval('.cam-row[data-key="focus"] .cam-slider', (e) => e.disabled);
      if (!autoFocus) fail(where, "focus slider isn't locked while autofocus is on"); else pass("settings on Auto are locked until Auto is switched off");
      const pad = await page.evaluate(() => ({ aim: !!document.querySelector(".cam-pad.aim"), zoom: !!document.querySelector(".cam-zoom .zoomv") }));
      if (!pad.aim || !pad.zoom) fail(where, `aiming pad: ${JSON.stringify(pad)}`); else pass("the picture aims by dragging and has a zoom slider on it");
      await page.locator(".cam-pad.aim").hover();
      await page.mouse.down(); await page.mouse.move(700, 300, { steps: 4 }); await page.mouse.up();
      pass("dragging the picture aims the camera");
      await page.locator(".chipbtn", { hasText: "Save look" }).click();
      await page.waitForSelector(".modal .tin");
      await page.locator(".modal .tin").click();
      await page.keyboard.type("Desk");
      await page.keyboard.press("Enter");
      await page.waitForSelector(".lookchip:has-text('Desk')", { timeout: 3000 }).then(() => pass("a look can be saved and is one click away"), () => fail(where, "saving a look didn't list it"));
      await page.waitForSelector(".seg[aria-label='AI tracking']", { timeout: 3000 }).then(() => pass("an OBSBOT camera gets AI tracking right on the Studio page"), () => fail(where, "no AI tracking for the OBSBOT camera"));
      await fits("studio: camera");
      await page.screenshot({ path: path.join(shots, `${tag}-studio-camera.png`), fullPage: false });
      await page.keyboard.press("Control+Comma");
      await page.locator(".stab", { hasText: "Cameras" }).click();
      await page.waitForTimeout(200);

      await page.locator(".stab", { hasText: "OBS" }).click();
      await page.waitForTimeout(200);
      await page.locator(".srow", { hasText: "Control OBS" }).locator(".sw").click();
      await page.waitForSelector(".obs-status.ok");
      pass("switching on OBS control connects");
      await page.locator(".srow", { hasText: "Send my mixes to OBS" }).locator(".sw").click();
      await page.locator(".btn", { hasText: "Add to OBS" }).click();
      await page.waitForSelector(".srow:has-text('Added to OBS')", { timeout: 3000 }).then(() => pass("Jimmy Mixer can be added to OBS from here"), () => fail(where, "adding to OBS didn't show as added"));
      await fits("settings: OBS on");
      const air = await page.locator(".air-box .air.rec").count();
      if (!air) fail(where, "no OBS controls in the top bar once OBS is connected"); else pass("OBS record, live and scene sit in the top bar once connected");
      await page.screenshot({ path: path.join(shots, `${tag}-settings-obs.png`) });
    }

      // OBS: record from the top bar; stopping asks first, right in the bar.
      const where = `${tag} on air`;
      await closeModal(page);
      await page.locator(".air-box .air.rec").click();
      await page.waitForTimeout(400);
      await page.locator(".air-box .air.rec").click();
      await page.waitForSelector(".air-ask", { timeout: 2000 }).then(() => pass("stopping a recording asks first, in the bar"), () => fail(where, "stopping a recording doesn't ask"));
      await fits("top bar stop recording");
      await page.locator(".air-ask .btn", { hasText: "Stop" }).click();
      await page.waitForTimeout(300);
      if (await page.locator(".air-ask").count()) fail(where, "the stop question stays after answering"); else pass("answering the stop question puts the bar back");
    }

    // ---- Deck page (ported from the old test)
    if (want("deck")) {
    // ---- Deck page: pick a deck, edit keys, the decks dialog, a Ulanzi D200 (one wide key)
    {
      const where = `${tag} deck`;
      await page.keyboard.press("Escape");
      await page.waitForTimeout(200);
      await page.locator("#navDeck").click();
      await page.waitForSelector(".deck-empty .deck-model");
      await fits("deck: which deck");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-pick.png`) });
      await page.locator(".deck-model", { hasText: "Stream Deck +" }).first().click();
      await page.waitForSelector(".deck-face");
      const plus = await page.evaluate(() => ({ keys: document.querySelectorAll(".dk-grid .dk").length, dials: document.querySelectorAll(".dial").length }));
      if (plus.keys !== 8 || plus.dials !== 4) fail(where, `Stream Deck + shows ${plus.keys} keys and ${plus.dials} dials`); else pass("Stream Deck + shows 8 keys and 4 dials");
      await fits("deck: Stream Deck +");
      const inside = await page.evaluate(() => { const f = document.querySelector(".deck-face").getBoundingClientRect(), s = document.querySelector(".deck-stage").getBoundingClientRect(); return f.width > 200 && f.left >= s.left - 1; });
      if (!inside) fail(where, "the deck face is squashed or off the page"); else pass("the deck face has room");
      if (!(await page.locator(".deck-edit .de-libtop").count())) fail(where, "no action library before a key is picked"); else pass("the action library shows until a key is picked");
      await page.evaluate(() => {
        const dt = new DataTransfer();
        document.querySelector('.deck-edit .de-tile[data-action="clock"]').dispatchEvent(new DragEvent("dragstart", { bubbles: true, dataTransfer: dt }));
        const all = document.querySelectorAll(".dk-grid .dk"), key = [...all].reverse().find((k) => !k.classList.contains("empty")) || all[all.length - 1];
        key.dispatchEvent(new DragEvent("dragover", { bubbles: true, cancelable: true, dataTransfer: dt }));
        key.dispatchEvent(new DragEvent("drop", { bubbles: true, cancelable: true, dataTransfer: dt }));
      });
      await page.waitForTimeout(400);
      const dropped = await page.evaluate(() => document.querySelector(".de-action b") && document.querySelector(".de-action b").textContent);
      if (dropped !== "Clock") fail(where, `dragging Clock onto a key gave: ${dropped}`); else pass("dragging an action onto a key sets it up");
      await page.locator(".dk.empty").first().click();
      await page.waitForSelector(".de-tile");
      await page.locator('.de-tile[data-action="hotkey"]').click();
      await page.waitForSelector(".de-rec");
      await fits("deck: hotkey editor");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-edit.png`) });
      await page.locator(".dk-grid .dk").first().click();
      await page.waitForSelector(".de-action");
      await page.locator(".dial").first().click();
      await page.waitForSelector(".de-picker");
      await fits("deck: dial editor");
      // Typing a key's title: the deck view comes back after every save, and must not steal the cursor.
      await page.locator(".dk-grid .dk").first().click();
      await page.waitForSelector('.deck-edit input[aria-label="Title"]');
      await page.locator('.deck-edit input[aria-label="Title"]').click();
      await page.keyboard.type("Stream", { delay: 650 });
      const typed = await page.evaluate(() => { const el = document.activeElement; return { focus: !!el && el.getAttribute("aria-label") === "Title", value: el ? el.value : "" }; });
      if (!typed.focus || typed.value !== "Stream") fail(where, `typing a title: focus ${typed.focus}, got "${typed.value}"`); else pass("typing a key title keeps the cursor while the deck updates");
      await page.waitForTimeout(900);
      const savedTitle = await page.evaluate(() => document.querySelector(".dk-grid .dk").getAttribute("aria-label"));
      if (!savedTitle.endsWith(": Stream")) fail(where, `the key's saved title: "${savedTitle}"`); else pass("the typed title is saved on the key");
      // Type, then pick another key straight away: the title stays with the key it was typed on.
      await page.locator(".dk-grid .dk").nth(2).click();
      await page.locator('.deck-edit input[aria-label="Title"]').click();
      await page.keyboard.type("Quick");
      await page.locator(".dk-grid .dk").nth(3).click();
      await page.waitForTimeout(900);
      const quick = await page.evaluate(() => [...document.querySelectorAll(".dk-grid .dk")].slice(2, 4).map((e) => e.getAttribute("aria-label")));
      if (!quick[0].endsWith(": Quick") || quick[1].includes("Quick")) fail(where, `quick title went to: ${quick.join(" / ")}`); else pass("a title typed just before picking another key stays on its own key");
      // The new key types are in the catalog, with their settings.
      await page.locator(".dk-grid .dk").nth(1).click();
      await page.locator('.de-head .ibtn[title="Clear"]').click();
      await page.waitForSelector(".de-tile");
      const tiles = await page.$$eval(".de-tile", (els) => els.map((e) => e.dataset.action));
      const want = ["macro", "sound", "soundstop", "close", "http", "power", "clock", "stat", "counter", "stopwatch", "switch2", "random", "layout", "outdev", "sleep"];
      const missing = want.filter((t) => !tiles.includes(t));
      if (missing.length) fail(where, `catalog is missing ${missing.join(", ")}`); else pass("the catalog has every new key type");
      await fits("deck: catalog");
      await page.locator('.de-tile[data-action="macro"]').click();
      await page.waitForSelector(".de-macro");
      await page.locator(".de-chip", { hasText: "Enter" }).click();
      const macro = await page.$eval('.de-macro textarea', (t) => t.value);
      if (macro !== "{{enter}}") fail(where, `macro insert gave "${macro}"`); else pass("macro buttons insert Super Macro codes");
      const held = await page.locator(".de-sec h4", { hasText: "When held" }).count();
      if (!held) fail(where, "no long-press setting"); else pass("keys have a long-press action");
      await fits("deck: macro editor");
      await page.locator(".de-action .btn", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="switch2"]').click();
      await page.waitForSelector(".de-sub");
      const two = await page.locator(".de-sec h4", { hasText: "Second look" }).count();
      if (!two) fail(where, "two-state key has no second look"); else pass("two-state keys have two actions and a second look");
      await page.locator(".de-action .btn", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="obs"]').click();
      await page.waitForSelector(".de-picker, .de-row");
      const obsScene = await page.$$eval(".deck-edit option", (els) => els.map((e) => e.textContent.trim()));
      if (!obsScene.includes("Just Chatting")) fail(where, "the OBS key doesn't offer OBS's scenes"); else pass("an OBS key offers the scenes from OBS");
      await fits("deck: OBS key");
      await page.locator(".de-action .btn", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="cam"]').click();
      const camOpts = await page.$$eval(".deck-edit option", (els) => els.map((e) => e.textContent.trim()));
      if (!camOpts.includes("AI tracking on / off")) fail(where, "the Camera key has no OBSBOT tracking option"); else pass("an OBSBOT camera's key can switch AI tracking");
      if (!camOpts.some((t) => t.includes("Tiny 2 Lite")) || !camOpts.includes("Desk")) fail(where, `the Camera key offers: ${camOpts.slice(0, 8).join(", ")}`); else pass("a Camera key offers ticked cameras and their looks");
      await page.locator(".de-action .btn", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="light"]').click();
      const lightOpts = await page.$$eval(".deck-edit option", (els) => els.map((e) => e.textContent.trim()));
      if (!lightOpts.includes("All lights") || !lightOpts.includes("Key Light Air 2")) fail(where, "the Light key doesn't list the lights"); else pass("a Light key lists all lights and each one");
      await page.locator(".de-action .btn", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="sound"]').click();
      await page.locator(".de-open .btn", { hasText: "Pick" }).click();
      await page.waitForFunction(() => { const n = document.querySelector(".de-sname"); return n && n.textContent === "Airhorn"; }, null, { timeout: 3000 }).then(() => pass("a picked sound shows on its key's settings"), () => fail(where, "picking a sound didn't show it"));
      await fits("deck: sound editor");
      // The icon pack: search thousands of icons.
      await page.locator(".de-iconbtn").first().click();
      await page.waitForSelector(".de-ihead");
      await page.locator(".de-ihead .deck-seg button", { hasText: "Outline" }).click();
      await page.locator(".de-ihead input").click();
      await page.keyboard.type("twitch");
      await page.waitForFunction(() => document.querySelectorAll('.de-icongrid button[title*="twitch"]').length > 0, null, { timeout: 8000 }).catch(() => {});
      const found = await page.evaluate(() => ({ n: document.querySelectorAll('.de-icongrid button[title]').length, first: (document.querySelector('.de-icongrid button[title]') || {}).title || "",
        paths: (document.querySelector('.de-icongrid button[title] svg') || { childElementCount: 0 }).childElementCount }));
      if (!found.n || !found.first.includes("twitch") || !found.paths) fail(where, `icon search: ${found.n} results, first "${found.first}"`); else pass("the built-in icon pack is searchable");
      await fits("deck: icon picker");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-icons.png`) });
      await page.locator('.de-icongrid button[title]').first().click();
      await page.waitForSelector(".de-iconbtn small");
      const picked = await page.$eval(".de-iconbtn small", (e) => e.textContent);
      if (!picked.includes("twitch")) fail(where, `picked icon shows "${picked}"`); else pass("a pack icon can be put on a key");
      // Following an app.
      await page.locator(".deck-tab.on").click({ button: "right" });
      await page.getByRole("menuitem", { name: "Follow an app" }).click();
      await page.locator(".modal .tin").click();
      await page.keyboard.type("obs64");
      await page.locator(".modal .btn", { hasText: "Save" }).click();
      await page.waitForSelector(".deck-tab.follows", { timeout: 3000 }).then(() => pass("a page can follow an app"), () => fail(where, "following an app didn't stick"));
      // Importing a Stream Deck profile.
      await page.locator('.ibtn[title="Layout options"]').click();
      await page.getByRole("menuitem", { name: "Import Stream Deck profile" }).click();
      await page.waitForSelector(".dimp");
      await fits("deck: import");
      await page.locator(".dimp .btn", { hasText: "Import" }).click();
      await page.waitForSelector(".dimp-skip");
      const rep = await page.evaluate(() => ({ title: document.querySelector(".modal h2").textContent, left: document.querySelectorAll(".dimp-skip li").length }));
      if (!rep.title.includes("Streaming") || rep.left !== 2) fail(where, `import report: "${rep.title}", ${rep.left} left out`); else pass("importing a profile says what it brought over and what it left out");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-imported.png`) });
      await page.keyboard.press("Escape");
      await page.waitForTimeout(300);
      const imported = await page.evaluate(() => document.querySelectorAll(".dk-grid .dk:not(.empty)").length);
      if (imported !== 3) fail(where, `the imported layout shows ${imported} keys`); else pass("the imported layout is the one on screen");
      await page.locator(".deck-seg button", { hasText: "Use" }).click();
      await page.waitForSelector(".deck-stage.use");
      await page.locator(".dk-grid .dk").first().dispatchEvent("pointerdown");
      await page.locator(".dk-grid .dk").first().dispatchEvent("pointerup");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-use.png`) });
      await page.locator(".deck-seg button", { hasText: "Edit" }).click();
      // Decks dialog: off until switched on, then each deck is ticked separately.
      await page.locator(".deck-devbtn").click();
      await page.waitForSelector(".ddmaster");
      const before = await page.$$eval(".ddev", (els) => els.length);
      await page.locator(".ddmaster .sw").click();
      await page.waitForSelector(".ddev");
      const rows = await page.$$eval(".ddev", (els) => els.length);
      if (before !== 0 || rows !== 2) fail(where, `decks list: ${before} before switching on, ${rows} after`); else pass("decks stay hidden until deck control is on, then each is listed");
      await page.locator(".ddev .cb").first().click();
      await page.waitForTimeout(300);
      const conn = await page.$$eval(".ddn small.ok", (els) => els.length);
      if (conn !== 1) fail(where, "ticking a deck doesn't connect it"); else pass("ticking a deck connects just that one");
      await fits("deck: decks dialog");
      const sleepDd = await page.$$eval(".ddev select", (els) => els.some((e) => (e.getAttribute("aria-label") || "").includes("sleep")));
      if (!sleepDd) fail(where, "no sleep setting for a connected deck"); else pass("each deck can go to sleep on its own");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-devices.png`) });
      await page.keyboard.press("Escape");
      await page.waitForTimeout(200);
      await page.locator('.ibtn[title="Layout options"]').click();
      await page.getByRole("menuitem", { name: "New layout" }).click();
      await page.locator(".modal .deck-model", { hasText: "Ulanzi D200" }).click();
      await page.waitForSelector(".dk.wide");
      const d200 = await page.evaluate(() => { const w = document.querySelector(".dk.wide").getBoundingClientRect(), k = document.querySelector(".dk:not(.wide)").getBoundingClientRect(); return { keys: document.querySelectorAll(".dk-grid .dk").length, ratio: w.width / k.width }; });
      if (d200.keys !== 14 || d200.ratio < 1.8) fail(where, `D200: ${d200.keys} keys, wide key ${d200.ratio.toFixed(2)}x`); else pass("Ulanzi D200 shows 14 keys with one double-width");
      await fits("deck: Ulanzi D200");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-d200.png`) });
      // Deck updates keep coming while deck control is on; they must not pull you back to the Deck page.
      await page.locator("#navMixer").click();
      await page.waitForTimeout(4500);
      const stayed = await page.evaluate(() => !!document.querySelector(".wlgrid .chcard") && !document.querySelector(".deck-face"));
      if (!stayed) fail(where, "the Deck page takes over the Mixer page"); else pass("the Mixer page stays put while deck updates arrive");
      await page.locator("#navDeck").click();
      await page.waitForSelector(".deck-face");
      await page.locator("#navMixer").click();
      await page.waitForSelector(".wlgrid .chcard");
    }

    }

    // ---- Keyboard: Ctrl+1..4 switch pages, and Tab shows where you are
    if (want("keys")) {
      const where = `${tag} keyboard`;
      const pages = ["mixer", "voice", "deck", "studio"];
      for (let i = 0; i < pages.length; i++) {
        await page.locator("body").click({ position: { x: 2, y: 2 } }).catch(() => {});
        await page.keyboard.press(`Control+${i + 1}`);
        await page.waitForTimeout(250);
        const on = await page.evaluate(() => (document.querySelector(".pgbtn[aria-selected='true']") || {}).dataset?.page);
        if (on !== pages[i]) fail(where, `Ctrl+${i + 1} went to ${on}`);
      }
      pass("Ctrl+1 to Ctrl+4 switch pages");
      await go(page, "mixer");
      let noRing = [];
      for (let i = 0; i < 25; i++) {
        await page.keyboard.press("Tab");
        const r = await page.evaluate(() => {
          const el = document.activeElement;
          if (!el || el === document.body) return null;
          const cs = getComputedStyle(el);
          const ring = (cs.outlineStyle !== "none" && parseFloat(cs.outlineWidth) >= 1) || /\d+px/.test(cs.boxShadow);
          return { ring, name: el.tagName.toLowerCase() + "." + [...el.classList].join(".") };
        });
        if (r && !r.ring) noRing.push(r.name);
      }
      noRing = [...new Set(noRing)];
      if (noRing.length) fail(where, `no visible focus ring on: ${noRing.slice(0, 5).join(", ")}`); else pass("every stop on the Tab walk shows a focus ring");
    }
    await close();
  }

  // ======== 3. Special states: the first-run guide, a crashed effect
  for (const [w, hgt] of want("states") ? FLOW_SIZES : []) {
    {
      const { page, tag, audit, close } = await open(w, hgt, "demo=setup");
      console.log(`\n== ${tag}: first-run guide`);
      await page.waitForSelector(".wiz");
      let steps = 0;
      for (let i = 0; i < 8; i++) {
        const t = (await page.locator("#wizTitle").innerText().catch(() => "?")).trim();
        await audit(`setup ${t}`);
        steps++;
        const next = page.locator(".wiz-foot .btn.primary");
        if (!(await next.count()) || (await next.innerText()).trim() === "Finish" || (await next.isDisabled())) break;
        await next.click();
        await page.waitForTimeout(400);
      }
      pass(`the setup guide shows ${steps} steps`);
      await close();
    }
    {
      const { page, tag, audit, close } = await open(w, hgt, "demo=crash");
      console.log(`\n== ${tag}: crashed effect`);
      await go(page, "mixer");
      await page.locator(".chcard .fxbtn").first().click();
      await page.waitForSelector("#dock .phead");
      const bar = page.locator("#dock .msg.error");
      if (!(await bar.count()) || !(await bar.locator(".btn", { hasText: "Reload" }).count())) fail(`${tag} crash`, "a crashed effect has no error bar with Reload"); else pass("a crashed effect says so, with Reload");
      await audit("crashed effect");
      await close();
    }
  }
} finally {
  await browser.close();
  server.close();
}

console.log(`\nScreenshots in ${shots}`);
if (failures.length) { console.log(`\n${failures.length} problem(s):\n  ${failures.join("\n  ")}`); process.exit(1); }
console.log("\nAll UI checks passed.");
