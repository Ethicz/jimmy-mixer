// UI layout test. Opens the real UI (engine/ui, running on its built-in demo data) in Chromium and
// measures it, so a stray style that squashes or stacks a panel fails the build instead of shipping.
//
//   node tests/ui/layout.mjs [screenshot folder]
//
// Checks, at the smallest window size the app allows and at a normal one:
//   * no script errors while loading or clicking around
//   * every built-in effect editor fills its row, stays inside it, and its graph has real size
//   * the mixes drawer, Compact view and every Settings page fit the window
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
const base = `http://127.0.0.1:${server.address().port}/index.html`;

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

    // ---- effect editors
    await page.locator(".mfx").first().click();
    await page.waitForSelector("#inspector .ins.builtin");
    const names = await page.$$eval("#inspector .ins.builtin b", (els) => els.map((e) => e.textContent));
    for (const name of names) {
      const where = `${tag} ${name} editor`;
      const row = page.locator("#inspector .ins.builtin", { hasText: name }).first();
      if (!(await row.evaluate((el) => el.classList.contains("open")))) await row.click();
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
    await page.keyboard.press("Escape");
    await page.locator("#inspector [aria-label='Close'], #inspector fluent-button[title='Close']").first().click().catch(() => {});
    await page.waitForTimeout(200);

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
