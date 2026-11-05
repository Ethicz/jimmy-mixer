// Renders the plugin's PNG images from the same Tabler icons the mixer uses (run once; PNGs are committed).
import { chromium } from "playwright";
import { mkdirSync } from "node:fs";
import { ICON_PATHS } from "../engine/ui/icons.js";
const dir = "plugin-static/imgs";
mkdirSync(dir, { recursive: true });
const icon = (name, color, px, pad = 0, bg = "") => {
  const s = (px - pad * 2) / 24; // Tabler outlines: 24-unit grid, drawn as strokes
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${px}" height="${px}" viewBox="0 0 ${px} ${px}">${bg}<g transform="translate(${pad} ${pad}) scale(${s})" fill="none" stroke="${color}" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">${ICON_PATHS[name].map((d) => `<path d="${d}"/>`).join("")}</g></svg>`;
};
const keyBg = (px) => `<defs><linearGradient id="g" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#2d2e33"/><stop offset="1" stop-color="#1e1f22"/></linearGradient></defs><rect width="${px}" height="${px}" fill="url(#g)"/>`;
const jobs = [];
for (const [file, name] of [["volume", "speaker"], ["mute", "muted"], ["switch", "headphones"], ["preset", "library"], ["effects", "fx"], ["voicefx", "masks"]]) {
  jobs.push([`${file}.png`, icon(name, "#ffffff", 20)], [`${file}@2x.png`, icon(name, "#ffffff", 40)]);
  jobs.push([`${file}-key.png`, icon(name, "#3b8fe0", 72, 20, keyBg(72))], [`${file}-key@2x.png`, icon(name, "#3b8fe0", 144, 40, keyBg(144))]);
}
jobs.push(["category.png", icon("bars", "#ffffff", 28)], ["category@2x.png", icon("bars", "#ffffff", 56)]);
const plug = (px) => `<svg xmlns="http://www.w3.org/2000/svg" width="${px}" height="${px}" viewBox="0 0 256 256"><defs><linearGradient id="g" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#4a9be8"/><stop offset="1" stop-color="#2f7cc7"/></linearGradient></defs><rect width="256" height="256" rx="28" fill="url(#g)"/><g transform="translate(40 40) scale(7.33)" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">${ICON_PATHS.bars.map((d) => `<path d="${d}"/>`).join("")}</g></svg>`;
jobs.push(["plugin.png", plug(256)], ["plugin@2x.png", plug(512)]);
const b = await chromium.launch();
const p = await b.newPage();
for (const [file, svg] of jobs) {
  const m = svg.match(/width="(\d+)"/);
  const px = Number(m[1]);
  await p.setViewportSize({ width: px, height: px });
  await p.setContent(`<html><body style="margin:0;background:transparent">${svg}</body></html>`);
  await p.locator("svg").screenshot({ path: `${dir}/${file}`, omitBackground: true });
}
await b.close();
console.log(`${jobs.length} images`);
