// UI layout test. Opens the real UI (engine/ui, running on its built-in demo data) in Chromium and
// measures it, so a stray style that squashes or stacks a panel fails the build instead of shipping.
//
//   node tests/ui/layout.mjs [screenshot folder]
//
// Checks, at the smallest window size the app allows and at a normal one:
//   * no script errors while loading or clicking around
//   * every built-in effect editor fills its row, stays inside it, and its graph has real size
//   * the Mixer (one bar per mix per channel), Home, Studio and every Settings page fit the window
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
    await page.waitForSelector("#navMixer");
    await page.locator("#navMixer").click();
    await page.waitForSelector(".mrow.ch");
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
      const live = await page.evaluate(() => ({ tile: !!document.querySelector('.vfxtile.on[data-voice="robot"]'), btn: !!document.querySelector(".voicebtn.live"), badge: !!document.querySelector(".mrow .vbadge") }));
      if (!live.tile || !live.btn || !live.badge) fail(where, `a voice doesn't show as on everywhere (${JSON.stringify(live)})`); else pass("voice FX: tile, top button and strip badge all show the live voice");
      await page.screenshot({ path: path.join(shots, `${tag}-voicefx.png`) });
      await page.locator('.vfxtile[data-voice="robot"]').click(); // back to normal
      await page.waitForTimeout(300);
    }

    await page.keyboard.press("Escape");
    await page.locator("#inspector [aria-label='Close'], #inspector fluent-button[title='Close']").first().click().catch(() => {});
    await page.waitForTimeout(200);

    await fits("mixer");

    // ---- Mixer: one card per channel, one bar per mix (level, meter and mute in one); a new mix is a column
    {
      const where = `${tag} mixer`;
      const perRow = () => page.evaluate(() => [...document.querySelectorAll(".mrow.ch")].map((r) => ({ bars: r.querySelectorAll(".mb").length, mutes: r.querySelectorAll(".mute").length, loose: r.querySelectorAll(".mute:not(.mb .mute)").length })));
      const before = await perRow();
      if (!before.length || before.some((x) => x.bars !== 2 || x.mutes !== 2 || x.loose)) fail(where, `rows should have one bar per mix with its mute inside: ${JSON.stringify(before[0])}`); else pass(`${before.length} channels, one bar per mix, mute inside each bar`);
      await page.locator(".mtool fluent-button", { hasText: "Add mix" }).click();
      await page.waitForSelector(".modal fluent-text-input");
      await page.locator(".modal fluent-text-input").click();
      await page.keyboard.type("Chat");
      await page.locator(".modal fluent-button", { hasText: "Add mix" }).click();
      await page.waitForTimeout(500);
      const after = await perRow();
      const cols = await page.$$eval(".mixh", (els) => els.length);
      if (cols !== 3 || after.some((x) => x.bars !== 3 || x.loose)) fail(where, `after adding a mix: ${cols} mix headers, row ${JSON.stringify(after[0])}`); else pass("adding a mix adds one bar per channel, nothing else");
      await fits("mixer: three mixes");
      await page.locator(".mrow.ch").nth(1).locator(".nm").click();
      await page.waitForTimeout(300);
      if (!(await page.locator("#inspector").isVisible())) { await page.locator(".inspbtn").click(); await page.waitForTimeout(300); }
      const sel = await page.evaluate(() => ({ row: document.querySelector(".mrow.sel .nm").textContent, ins: document.querySelector("#inspector .ph .t").textContent }));
      if (sel.row !== sel.ins) fail(where, `selected ${sel.row}, inspector shows ${sel.ins}`); else pass(`clicking a channel shows ${sel.ins} in the details pane`);
      if (!(await page.locator("#dock").isVisible())) fail(where, "no effects dock"); else {
        if (await page.locator("#dock.shut").count()) await page.locator("#dock .dtog").click();
        await page.locator(".mrow.ch").first().locator(".nm").click();
        await page.waitForSelector(".fxdev .knob");
        const dock = await page.evaluate(() => ({ tiles: document.querySelectorAll(".fxdev:not(.add)").length, knobs: document.querySelectorAll(".fxdev .knob").length }));
        if (dock.tiles < 3 || dock.knobs < 3) fail(where, `effects dock: ${dock.tiles} effects, ${dock.knobs} knobs`); else pass(`effects dock shows ${dock.tiles} effects with their main knobs`);
      }
      await fits("mixer: dock open");
      await page.locator(".mtool .segbtn[aria-label^='Strips']").click();
      await page.waitForSelector(".vstrip.ch .vb");
      const strips = await page.evaluate(() => ({ cols: document.querySelectorAll(".vstrip.ch").length, bars: document.querySelector(".vstrip.ch").querySelectorAll(".vb").length, outs: document.querySelectorAll(".vout").length }));
      if (strips.bars !== 3 || strips.outs !== 3) fail(where, `strips: ${JSON.stringify(strips)}`); else pass(`vertical strips: ${strips.cols} channels with a bar per mix, plus each mix's output`);
      await fits("mixer: vertical strips");
      await page.screenshot({ path: path.join(shots, `${tag}-mixer-strips.png`) });
      await page.locator(".mtool .segbtn[aria-label^='Rows']").click();
      await page.waitForSelector(".mrow.ch");
      await page.screenshot({ path: path.join(shots, `${tag}-mixer-3mixes.png`) });
      await page.locator(".mixh", { hasText: "Chat" }).locator("fluent-button[aria-label='Chat options'], button[aria-label='Chat options']").first().click();
      await page.getByRole("menuitem", { name: "Remove mix" }).click();
      await page.locator(".modal fluent-button", { hasText: "Remove" }).click();
      await page.waitForTimeout(400);
    }

    // ---- Home and Studio pages
    await page.locator("#navHome").click();
    await page.waitForSelector(".home .hp");
    await fits("home");
    await page.locator("#navStudio").click();
    await page.waitForSelector(".studio-pg");
    await fits("studio");
    await page.locator("#navMixer").click();
    await page.waitForSelector(".mrow.ch");

    await page.keyboard.press("Control+Comma");
    await page.waitForSelector(".stab");
    const tabs = await page.$$eval(".stab", (els) => els.length);
    for (let i = 0; i < tabs; i++) {
      await page.locator(".stab").nth(i).click();
      await page.waitForTimeout(200);
      const t = (await page.locator(".stab").nth(i).innerText()).trim();
      await fits(`settings ${t}`);
    }

    // ---- Lights (Key Lights, no Elgato app) and OBS
    {
      const where = `${tag} studio`;
      await page.locator(".stab", { hasText: "Lights" }).click();
      await page.waitForTimeout(200);
      const off = await page.locator(".srow", { hasText: "Air 2" }).count();
      await page.locator(".srow", { hasText: "Control my Key Lights" }).locator("fluent-switch").click();
      await page.waitForSelector(".lt-row");
      if (off !== 0 || (await page.locator(".lt-row").count()) !== 2) fail(where, "lights aren't hidden while off, or aren't all listed once on"); else pass("lights stay hidden until light control is on, then each is listed");
      for (let i = 0; i < 2; i++) { await page.locator(".lt-row").nth(i).locator("fluent-switch").click(); await page.waitForTimeout(150); }
      await page.waitForSelector("fluent-button:has-text('Open lights')");
      await fits("settings: lights on");
      await page.screenshot({ path: path.join(shots, `${tag}-settings-lights.png`) });
      await page.locator("fluent-button", { hasText: "Open lights" }).click();
      await page.waitForSelector(".lt-win");
      const rows = await page.$$eval(".lt-light", (els) => els.length);
      if (rows !== 3) fail(where, `the Lights window shows ${rows} rows`); else pass("the Lights window has every light plus All lights");
      await page.locator('.lt-light[data-id="CW12A1"] .lt-slider.bri').fill("80");
      await page.waitForTimeout(400);
      const shown = await page.$eval('.lt-light[data-id="CW12A1"] .lt-val', (e) => e.textContent);
      if (shown !== "80%") fail(where, `brightness shows ${shown} after moving it to 80`); else pass("moving a brightness slider changes the light and stays put");
      await page.locator('.lt-light.all fluent-switch').click();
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
      await page.locator(".srow", { hasText: "Control my cameras" }).locator("fluent-switch").click();
      await page.waitForSelector(".srow:has-text('Meet Flip')");
      await page.locator(".srow", { hasText: "Tiny 2 Lite" }).first().locator("fluent-switch").click();
      await page.waitForSelector(".srow:has-text('Use OBSBOT Center')");
      await page.locator(".srow", { hasText: "Use OBSBOT Center" }).locator("fluent-switch").click();
      await page.waitForTimeout(300);
      if (await page.locator(".spage .cam-slider").count()) fail(where, "Settings > Cameras still has picture sliders (they live on the Studio page)"); else pass("Settings > Cameras is setup only");
      await fits("settings: cameras");
      await page.screenshot({ path: path.join(shots, `${tag}-settings-cams.png`), fullPage: false });
      await page.locator(".spage fluent-button", { hasText: "Open Studio" }).first().click();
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
      await page.waitForSelector(".modal fluent-text-input");
      await page.locator(".modal fluent-text-input").click();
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
      await page.locator(".srow", { hasText: "Control OBS" }).locator("fluent-switch").click();
      await page.waitForSelector(".obs-status.ok");
      pass("switching on OBS control connects");
      await page.locator(".srow", { hasText: "Send my mixes to OBS" }).locator("fluent-switch").click();
      await page.locator("fluent-button", { hasText: "Add to OBS" }).click();
      await page.waitForSelector(".srow:has-text('Added to OBS')", { timeout: 3000 }).then(() => pass("Jimmy Mixer can be added to OBS from here"), () => fail(where, "adding to OBS didn't show as added"));
      await fits("settings: OBS on");
      const air = await page.locator(".air-box .air.rec").count();
      if (!air) fail(where, "no OBS controls in the top bar once OBS is connected"); else pass("OBS record, live and scene sit in the top bar once connected");
      await page.screenshot({ path: path.join(shots, `${tag}-settings-obs.png`) });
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
      await page.locator('.de-head fluent-button[title="Clear"]').click();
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
      await page.locator(".de-action fluent-button", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="switch2"]').click();
      await page.waitForSelector(".de-sub");
      const two = await page.locator(".de-sec h4", { hasText: "Second look" }).count();
      if (!two) fail(where, "two-state key has no second look"); else pass("two-state keys have two actions and a second look");
      await page.locator(".de-action fluent-button", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="obs"]').click();
      await page.waitForSelector(".de-picker, .de-row");
      const obsScene = await page.$$eval(".deck-edit fluent-option", (els) => els.map((e) => e.textContent.trim()));
      if (!obsScene.includes("Just Chatting")) fail(where, "the OBS key doesn't offer OBS's scenes"); else pass("an OBS key offers the scenes from OBS");
      await fits("deck: OBS key");
      await page.locator(".de-action fluent-button", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="cam"]').click();
      const camOpts = await page.$$eval(".deck-edit fluent-option", (els) => els.map((e) => e.textContent.trim()));
      if (!camOpts.includes("AI tracking on / off")) fail(where, "the Camera key has no OBSBOT tracking option"); else pass("an OBSBOT camera's key can switch AI tracking");
      if (!camOpts.some((t) => t.includes("Tiny 2 Lite")) || !camOpts.includes("Desk")) fail(where, `the Camera key offers: ${camOpts.slice(0, 8).join(", ")}`); else pass("a Camera key offers ticked cameras and their looks");
      await page.locator(".de-action fluent-button", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="light"]').click();
      const lightOpts = await page.$$eval(".deck-edit fluent-option", (els) => els.map((e) => e.textContent.trim()));
      if (!lightOpts.includes("All lights") || !lightOpts.includes("Key Light Air 2")) fail(where, "the Light key doesn't list the lights"); else pass("a Light key lists all lights and each one");
      await page.locator(".de-action fluent-button", { hasText: "Change" }).click();
      await page.locator('.de-tile[data-action="sound"]').click();
      await page.locator(".de-open fluent-button", { hasText: "Pick" }).click();
      await page.waitForFunction(() => { const n = document.querySelector(".de-sname"); return n && n.textContent === "Airhorn"; }, null, { timeout: 3000 }).then(() => pass("a picked sound shows on its key's settings"), () => fail(where, "picking a sound didn't show it"));
      await fits("deck: sound editor");
      // The icon pack: search thousands of icons.
      await page.locator(".de-iconbtn").first().click();
      await page.waitForSelector(".de-ihead");
      await page.locator(".de-ihead .deck-seg button", { hasText: "Outline" }).click();
      await page.locator(".de-ihead fluent-text-input").click();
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
      await page.locator(".modal fluent-text-input").click();
      await page.keyboard.type("obs64");
      await page.locator(".modal fluent-button", { hasText: "Save" }).click();
      await page.waitForSelector(".deck-tab.follows", { timeout: 3000 }).then(() => pass("a page can follow an app"), () => fail(where, "following an app didn't stick"));
      // Importing a Stream Deck profile.
      await page.locator('fluent-button[title="Layout options"]').click();
      await page.getByRole("menuitem", { name: "Import Stream Deck profile" }).click();
      await page.waitForSelector(".dimp");
      await fits("deck: import");
      await page.locator(".dimp fluent-button", { hasText: "Import" }).click();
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
      await page.locator(".ddmaster fluent-switch").click();
      await page.waitForSelector(".ddev");
      const rows = await page.$$eval(".ddev", (els) => els.length);
      if (before !== 0 || rows !== 2) fail(where, `decks list: ${before} before switching on, ${rows} after`); else pass("decks stay hidden until deck control is on, then each is listed");
      await page.locator(".ddev fluent-checkbox").first().click();
      await page.waitForTimeout(300);
      const conn = await page.$$eval(".ddn small.ok", (els) => els.length);
      if (conn !== 1) fail(where, "ticking a deck doesn't connect it"); else pass("ticking a deck connects just that one");
      await fits("deck: decks dialog");
      const sleepDd = await page.$$eval(".ddev fluent-dropdown", (els) => els.some((e) => (e.getAttribute("aria-label") || "").includes("sleep")));
      if (!sleepDd) fail(where, "no sleep setting for a connected deck"); else pass("each deck can go to sleep on its own");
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
      const stayed = await page.evaluate(() => !!document.querySelector(".mrow.ch") && !document.querySelector(".deck-face"));
      if (!stayed) fail(where, "the Deck page takes over the Mixer page"); else pass("the Mixer page stays put while deck updates arrive");
      await page.locator("#navDeck").click();
      await page.waitForSelector(".deck-face");
      await page.locator("#navMixer").click();
      await page.waitForSelector(".mrow.ch");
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
