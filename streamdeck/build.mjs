// Builds dist/com.pixelslasher.jimmymixer.sdPlugin: the bundled plugin, manifest, inspector and images.
import { build } from "esbuild";
import { cpSync, mkdirSync, rmSync } from "node:fs";
const out = "dist/com.pixelslasher.jimmymixer.sdPlugin";
rmSync("dist", { recursive: true, force: true });
mkdirSync(out + "/bin", { recursive: true });
cpSync("plugin-static", out, { recursive: true });
await build({ entryPoints: ["src/plugin.js"], bundle: true, platform: "node", target: "node20", format: "esm", outfile: out + "/bin/plugin.js", legalComments: "eof",
  banner: { js: "// Jimmy Mixer Stream Deck plugin. Bundles @elgato/streamdeck (MIT) and its dependencies ws, zod (MIT)." } });
console.log("built " + out);
