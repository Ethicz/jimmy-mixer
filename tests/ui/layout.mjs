// UI layout test. Opens the real UI (engine/ui, running on its built-in demo data) in Chromium and
// measures it, so a stray style that squashes or stacks a panel fails the build instead of shipping.
//
//   node tests/ui/layout.mjs [screenshot folder]
//
// Checks, at the smallest window size the app allows and at a normal one:
//   * no script errors while loading or clicking around
//   * every built-in effect editor fills its row, stays inside it, and its graph has real size
//   * the mixes drawer, Compact view and every Settings page fit the window
//   * the Deck page: picking a deck, editing keys and dials, the decks dialog
import http from "node:http";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { chromium } from "playwright";

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, "../../engine/ui");
const shots = path.resolve(process.argv[2] || path.join(here, "shots"));
fs.mkdirSync(shots, { recursive: true });

// ---- tiny static server for engine/ui, local only, no directory listing, no paths outside root
const TYPES = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".svg": "image/svg+xml", ".woff2": "font/woff2", ".json": "application/json", ".png": "image/png" };
const server = http.createServer((req, res) => {
  const url = new URL(req.url, "http://x");
  const file = path.resolve(root, "." + decodeURIComponent(url.pathname));
  if (!file.startsWith(root + path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) { res.writeHead(404); return res.end(); }
  res.writeHead(200, { "Content-Type": TYPES[path.extname(file)] || "application/octet-stream" });
  fs.createReadStream(file).pipe(res);
});
await new Promise((r) => server.listen(0, "127.0.0.1", r));
const base = `http://127.0.0.1:${server.address().port}/index.html?voicefast&allfx`; // demo mode: the voice assistant runs 10x faster, and every built-in effect is on the mic

const failures = [];
const fail = (where, msg) => { failures.push(`${where}: ${msg}`); console.log(`  FAIL ${msg}`); };
const pass = (msg) => console.log(`  ok   ${msg}`);
const SIZES = [[960, 620], [1280, 860]]; // 960x620 is MainWindow's minimum size

const browser = await chromium.launch();
try {
  for (const [w, hgt] of SIZES) {
    const tag = `${w}x${hgt}`;
    const page = await browser.newPage({ viewport: { width: w, height: hgt } });
    const errors = [];
    page.on("pageerror", (e) => errors.push(e.message));
    page.on("console", (m) => { if (m.type() === "error") errors.push(m.text()); });
    await page.goto(base);
    await page.waitForSelector(".mstrip");
    await page.waitForTimeout(500);
    console.log(`\n== ${tag}`);

    // ---- whole-window checks: nothing wider than the window
    const fits = async (where) => {
      const o = await page.evaluate(() => {
        const vw = document.documentElement.clientWidth;
        const bad = [];
        for (const el of document.querySelectorAll("body *")) {
          const cs = getComputedStyle(el);
          if (cs.display === "none" || cs.visibility === "hidden") continue;
          // What you can actually see: the box clipped by every scrolling or clipping parent.
          const b = el.getBoundingClientRect();
          if (!b.width || !b.height) continue;
          let right = b.right, left = b.left;
          for (let a = el.parentElement; a && a !== document.body; a = a.parentElement) {
            const s = getComputedStyle(a);
            if (s.overflowX !== "visible" || s.overflow !== "visible") { const r = a.getBoundingClientRect(); right = Math.min(right, r.right); left = Math.max(left, r.left); }
          }
          if (right > left && right > vw + 1) bad.push(`${el.tagName.toLowerCase()}.${[...el.classList].join(".")}`);
        }
        return { scroll: document.documentElement.scrollWidth > vw + 1, bad: bad.slice(0, 5), n: bad.length };
      });
      if (o.scroll || o.n) fail(`${tag} ${where}`, `content runs off the right edge (${o.bad.join(", ") || "page scrolls sideways"})`);
      else pass(`${where} fits the window`);
      await page.screenshot({ path: path.join(shots, `${tag}-${where.replace(/\W+/g, "-")}.png`) });
    };
    // ---- effect editors
    await page.locator(".mfx").first().click();
    await page.waitForSelector("#inspector .ins.builtin");
    const names = await page.$$eval("#inspector .ins.builtin b", (els) => els.map((e) => e.textContent));
    for (const name of names) {
      const where = `${tag} ${name} editor`;
      const row = page.locator("#inspector .ins.builtin", { hasText: name }).first();
      if (!(await row.evaluate((el) => el.classList.contains("open")))) await row.locator(".n").click();
      await page.waitForSelector("#inspector .edrow .fxed");
      await page.waitForTimeout(250);
      const m = await page.evaluate(() => {
        const ed = document.querySelector("#inspector .edrow .fxed");
        const li = ed.closest(".edrow");
        const box = (el) => el.getBoundingClientRect();
        const e = box(ed), l = box(li);
        const next = li.nextElementSibling ? box(li.nextElementSibling) : null;
        const outside = [];
        for (const el of ed.querySelectorAll("*")) {
          const cs = getComputedStyle(el);
          if (cs.display === "none" || cs.visibility === "hidden" || cs.position === "fixed") continue;
          const b = box(el);
          if (!b.width || !b.height) continue;
          if (b.left < e.left - 1 || b.right > e.right + 1 || b.top < e.top - 1 || b.bottom > e.bottom + 1)
            outside.push(`${el.tagName.toLowerCase()}.${[...el.classList].join(".")}`);
        }
        const canvases = [...ed.querySelectorAll("canvas")].map((c) => [Math.round(box(c).width), Math.round(box(c).height)]);
        return { edW: e.width, rowW: l.width, edBottom: e.bottom, nextTop: next ? next.top : null, outside: outside.slice(0, 5), outsideCount: outside.length, canvases };
      });
      if (m.edW < m.rowW * 0.85) fail(where, `editor is ${Math.round(m.edW)}px wide in a ${Math.round(m.rowW)}px row`); else pass(`${name} fills its row`);
      if (m.outsideCount) fail(where, `${m.outsideCount} parts spill outside the editor (${m.outside.join(", ")})`); else pass(`${name} stays inside its box`);
      if (m.nextTop !== null && m.edBottom > m.nextTop + 1) fail(where, "editor overlaps the effect below it");
      for (const [cw, ch] of m.canvases) if (cw < 120 || ch < 60) fail(where, `graph is only ${cw}x${ch}px`);
      if (m.canvases.length && Math.max(...m.canvases.map(([cw]) => cw)) < m.rowW * 0.5) fail(where, "graph is less than half the panel wide");
      if (m.canvases.length) pass(`${name} graph ${m.canvases.map((c) => c.join("x")).join(", ")}`);
      await page.locator("#inspector").screenshot({ path: path.join(shots, `${tag}-fx-${name.replace(/\W+/g, "-")}.png`) });
    }
    if (!names.includes("De-esser")) fail(tag, "the De-esser isn't offered as a built-in effect");

    // ---- voice assistant: set up, record, results, apply
    {
      const where = `${tag} voice assistant`;
      const inModal = async (label) => {
        const r = await page.evaluate(() => { const m = document.querySelector("#modal").getBoundingClientRect(); return { l: m.left, t: m.top, r: m.right, b: m.bottom, vw: innerWidth, vh: innerHeight }; });
        if (r.l < 0 || r.t < 0 || r.r > r.vw + 1 || r.b > r.vh + 1) fail(where, `${label}: the dialog doesn't fit the window`); else pass(`voice assistant ${label} fits the window`);
      };
      await page.locator("#inspector fluent-button", { hasText: "Voice assistant" }).click();
      await page.waitForSelector(".va-vibe");
      await inModal("set up");
      await fits("voice assistant set up");
      await page.locator(".modal fluent-button", { hasText: "Record" }).click();
      await page.waitForSelector(".va-meter");
      await page.waitForTimeout(800);
      await inModal("recording");
      await page.screenshot({ path: path.join(shots, `${tag}-voice-recording.png`) });
      await page.waitForSelector(".va-chain li", { timeout: 15000 });
      await page.waitForTimeout(400);
      await inModal("results");
      const g = await page.evaluate(() => {
        const cv = document.querySelector(".va-graph"), col = cv.closest(".va-col"), h4 = col.querySelector("h4");
        const cs = getComputedStyle(col);
        const inner = col.clientWidth - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight);
        return { w: cv.clientWidth, h: cv.clientHeight, inner, h4Left: h4.getBoundingClientRect().left - col.getBoundingClientRect().left, items: document.querySelectorAll(".va-chain li").length };
      });
      if (g.w < g.inner * 0.9 || g.h < 120) fail(where, `tone graph is ${g.w}x${g.h}px in a ${Math.round(g.inner)}px column`); else pass(`voice assistant graph ${g.w}x${g.h}`);
      if (g.h4Left > 30) fail(where, "results headings are pushed off the left edge (a style from somewhere else is leaking in)");
      if (g.items < 3) fail(where, `only ${g.items} effects suggested`);
      await fits("voice assistant results");
      await page.locator(".modal fluent-button", { hasText: "Use this chain" }).click();
      await page.waitForTimeout(600);
      const after = await page.$$eval("#inspector .ins.builtin", (els) => els.length);
      if (after !== g.items) fail(where, `applied ${after} effects, expected ${g.items}`); else pass(`voice assistant applied ${after} effects`);
    }

    // ---- Voice FX: panel fits, a voice lights its tile, the button and the mic strip's badge
    {
      const where = `${tag} voice FX`;
      await page.locator(".voicebtn").click();
      await page.waitForSelector(".vfxtile");
      await fits("voice FX panel");
      const tiles = await page.$$eval(".vfxtile", (els) => els.map((e) => { const b = e.getBoundingClientRect(); const p = e.closest("#inspector").getBoundingClientRect(); return b.right <= p.right + 1 && b.width >= 80; }));
      if (tiles.length < 20 || tiles.some((ok) => !ok)) fail(where, "voice tiles are missing or squeezed"); else pass(`voice FX shows ${tiles.length} voices`);
      await page.locator('.vfxtile[data-voice="robot"]').click();
      await page.waitForTimeout(400);
      const live = await page.evaluate(() => ({ tile: !!document.querySelector('.vfxtile.on[data-voice="robot"]'), btn: !!document.querySelector(".voicebtn.live"), badge: !!document.querySelector(".mstrip .vbadge") }));
      if (!live.tile || !live.btn || !live.badge) fail(where, `a voice doesn't show as on everywhere (${JSON.stringify(live)})`); else pass("voice FX: tile, top button and strip badge all show the live voice");
      await page.screenshot({ path: path.join(shots, `${tag}-voicefx.png`) });
      await page.locator('.vfxtile[data-voice="robot"]').click(); // back to normal
      await page.waitForTimeout(300);
    }

    await page.keyboard.press("Escape");
    await page.locator("#inspector [aria-label='Close'], #inspector fluent-button[title='Close']").first().click().catch(() => {});
    await page.waitForTimeout(200);

    await fits("mixer");
    await page.locator(".mrail-open").click();
    await page.waitForTimeout(400);
    const drawer = await page.evaluate(() => { const d = document.querySelector(".mdrawer").getBoundingClientRect(); return { left: d.left, right: d.right, vw: innerWidth }; });
    if (drawer.left < 0 || drawer.right > drawer.vw + 1) fail(`${tag} drawer`, "open drawer is outside the window"); else pass("mixes drawer opens inside the window");
    await page.screenshot({ path: path.join(shots, `${tag}-drawer.png`) });
    await page.keyboard.press("Escape");
    await page.waitForTimeout(300);

    await page.getByText("Compact", { exact: true }).click();
    await page.waitForTimeout(400);
    await fits("compact view");
    await page.getByText("Mixer", { exact: true }).click();

    await page.keyboard.press("Control+Comma");
    await page.waitForSelector(".stab");
    const tabs = await page.$$eval(".stab", (els) => els.length);
    for (let i = 0; i < tabs; i++) {
      await page.locator(".stab").nth(i).click();
      await page.waitForTimeout(200);
      const t = (await page.locator(".stab").nth(i).innerText()).trim();
      await fits(`settings ${t}`);
    }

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
      await page.locator(".ddmaster fluent-switch").click();
      await page.waitForSelector(".ddev");
      const rows = await page.$$eval(".ddev", (els) => els.length);
      if (before !== 0 || rows !== 2) fail(where, `decks list: ${before} before switching on, ${rows} after`); else pass("decks stay hidden until deck control is on, then each is listed");
      await page.locator(".ddev fluent-checkbox").first().click();
      await page.waitForTimeout(300);
      const conn = await page.$$eval(".ddn small.ok", (els) => els.length);
      if (conn !== 1) fail(where, "ticking a deck doesn't connect it"); else pass("ticking a deck connects just that one");
      await fits("deck: decks dialog");
      await page.screenshot({ path: path.join(shots, `${tag}-deck-devices.png`) });
      await page.keyboard.press("Escape");
      await page.waitForTimeout(200);
      await page.locator('fluent-button[title="Layout options"]').click();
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
      const stayed = await page.evaluate(() => !!document.querySelector(".mstrip") && !document.querySelector(".deck-face"));
      if (!stayed) fail(where, "the Deck page takes over the Mixer page"); else pass("the Mixer page stays put while deck updates arrive");
      await page.locator("#navDeck").click();
      await page.waitForSelector(".deck-face");
      await page.locator("#navMixer").click();
      await page.waitForSelector(".mstrip");
    }

    if (errors.length) fail(tag, `script errors: ${[...new Set(errors)].slice(0, 3).join(" | ")}`); else pass("no script errors");
    await page.close();
  }
} finally {
  await browser.close();
  server.close();
}

console.log(`\nScreenshots in ${shots}`);
if (failures.length) { console.log(`\n${failures.length} layout problem(s):\n  ${failures.join("\n  ")}`); process.exit(1); }
console.log("\nAll layout checks passed.");
