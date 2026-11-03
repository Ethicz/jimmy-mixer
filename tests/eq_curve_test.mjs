// Checks that the EQ curve the UI draws (engine/ui/dsp.js) matches the real filter's measured response.
// EngineTest writes eq_reference.json (impulse-response measurements of the C++ EQ) to its working folder.
// Usage: node tests/eq_curve_test.mjs <path to eq_reference.json>
import { readFileSync } from "node:fs";
import { bandDb, compCurve } from "../engine/ui/dsp.js";

const cases = JSON.parse(readFileSync(process.argv[2] || "eq_reference.json", "utf8"));
const slopeIndex = { 1: 0, 2: 1, 4: 2 };
let worst = 0, failures = 0;
for (const c of cases) {
  const band = { on: true, type: c.type, freq: c.freq, gain: c.gain, q: c.q, slope: slopeIndex[c.slope] };
  for (const [f, measured] of c.points) {
    if (measured < -80) continue; // deep in a cut, both are "silent"
    const drawn = bandDb(band, f);
    worst = Math.max(worst, Math.abs(drawn - measured));
  }
}
console.log(`EQ curve vs measured audio: largest difference ${worst.toFixed(4)} dB over ${cases.length} bands`);
if (worst > 0.05) { console.log("FAIL the drawn EQ curve doesn't match the audio"); failures++; }
const knee = compCurve(-20, -20, 4, 6);
if (Math.abs(knee + 20.5625) > 1e-9) { console.log("FAIL compressor curve"); failures++; }
console.log(failures ? "FAILED" : "PASSED");
process.exit(failures ? 1 : 0);
