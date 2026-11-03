// Curve math for the built-in effect editors. Mirrors engine/src/fx/Dsp.h exactly, so what you see is
// what you hear (tests/eq_curve_test.mjs checks this against the real filter's measured response).
export const FS = 48000;
export const TYPES = ["bell", "lowshelf", "highshelf", "lowcut", "highcut", "notch"];
const SLOPE_SECTIONS = [1, 2, 4];

function design(type, fc, q, gainDb) {
  fc = Math.min(Math.max(fc, 1), 0.49 * FS);
  q = Math.max(q, 0.025);
  const A = Math.pow(10, gainDb / 40);
  let g = Math.tan(Math.PI * fc / FS), k = 1 / q, m0 = 1, m1 = 0, m2 = 0;
  switch (type) {
    case 0: k = 1 / (q * A); m1 = k * (A * A - 1); break;                       // bell
    case 1: g /= Math.sqrt(A); m1 = k * (A - 1); m2 = A * A - 1; break;          // low shelf
    case 2: g *= Math.sqrt(A); m0 = A * A; m1 = k * (1 - A) * A; m2 = 1 - A * A; break; // high shelf
    case 3: m1 = -k; m2 = -1; break;                                             // low cut (high-pass)
    case 4: m0 = 0; m2 = 1; break;                                               // high cut (low-pass)
    default: m1 = -k; break;                                                     // notch
  }
  return { g, k, m0, m1, m2 };
}

/** |H| of one section at f: H = m0 + m1*s/D + m2/D with s = j*tan(pi f/fs)/g, D = s^2 + k s + 1. */
function mag(c, f) {
  const w = Math.tan(Math.PI * Math.min(f, 0.4999 * FS) / FS) / c.g;
  // s = j w ; D = (1 - w^2) + j k w
  const dr = 1 - w * w, di = c.k * w, dd = dr * dr + di * di;
  // s/D = j w / D ; 1/D
  const invr = dr / dd, invi = -di / dd;
  const sdr = -w * invi, sdi = w * invr;
  const re = c.m0 + c.m1 * sdr + c.m2 * invr, im = c.m1 * sdi + c.m2 * invi;
  return Math.hypot(re, im);
}

function butterQ(sections, i) { const n = sections * 2; return 1 / (2 * Math.cos(Math.PI * (2 * i + 1) / (2 * n))); }

/** A band as the engine stores it: { on, type (0-5), freq, gain, q, slope (0-2) }. Returns dB at f. */
export function bandDb(b, f) {
  if (!b.on) return 0;
  const cut = b.type === 3 || b.type === 4;
  const n = cut ? SLOPE_SECTIONS[Math.min(Math.max(b.slope | 0, 0), 2)] : 1;
  let m = 1;
  for (let i = 0; i < n; i++) m *= mag(design(b.type, b.freq, cut ? (n === 1 ? b.q : butterQ(n, i)) : b.q, b.gain), f);
  return 20 * Math.log10(Math.max(m, 1e-12));
}

/** Reads the 8 bands out of an EQ params object. */
export function eqBands(p) {
  const out = [];
  for (let i = 1; i <= 8; i++) out.push({ i, on: p[`b${i}on`] > 0.5, type: Math.round(p[`b${i}type`]), freq: p[`b${i}freq`], gain: p[`b${i}gain`], q: p[`b${i}q`], slope: Math.round(p[`b${i}slope`]) });
  return out;
}

export function totalDb(bands, f, outputDb = 0) { return bands.reduce((t, b) => t + bandDb(b, f), outputDb); }

/** Compressor static curve (Giannoulis et al. eq. 4). */
export function compCurve(x, T, R, W) {
  if (W > 0 && 2 * Math.abs(x - T) <= W) return x + (1 / R - 1) * (x - T + W / 2) ** 2 / (2 * W);
  if (2 * (x - T) > W) return T + (x - T) / R;
  return x;
}
export function compAutoMakeup(T, R, W) { return -(compCurve(-18, T, R, W) + 18); }

/** Gate static curve: what comes out for a steady input level (closed below threshold - hysteresis). */
export function gateCurve(x, T, range) { return x >= T ? x : x + range; }
