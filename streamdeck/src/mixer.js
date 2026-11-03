// Talks to Jimmy Mixer over its private named pipe (\\.\pipe\JimmyMixer-<your Windows account SID>).
// Only your account can open it, and the mixer only accepts a short list of commands from it (levels,
// mutes, presets, effects on/off, output switch, and a read-only snapshot for the keys and dials).
// One request per connection; requests are queued so they never collide.
import net from "node:net";
import { execFileSync } from "node:child_process";
import path from "node:path";

let pipeName = null;
function getPipeName() {
  if (pipeName) return pipeName;
  // Full path, so a "whoami" earlier on PATH can't stand in for the real one.
  const whoami = path.join(process.env.SystemRoot || "C:\\Windows", "System32", "whoami.exe");
  const out = execFileSync(whoami, ["/user", "/fo", "csv", "/nh"], { encoding: "utf8", windowsHide: true, timeout: 5000 });
  const sid = out.trim().split(",").pop().replace(/"/g, "").trim();
  if (!/^S-1-[0-9-]{3,200}$/.test(sid)) throw new Error("Couldn't read your Windows account id");
  pipeName = `\\\\.\\pipe\\JimmyMixer-${sid}`;
  return pipeName;
}

function once(req) {
  return new Promise((resolve, reject) => {
    let buf = "";
    const sock = net.connect(getPipeName());
    const timer = setTimeout(() => { sock.destroy(); reject(new Error("Jimmy Mixer didn't answer")); }, 3000);
    sock.setEncoding("utf8");
    sock.on("connect", () => sock.write(JSON.stringify({ ...req, json: true }) + "\n"));
    sock.on("data", (d) => {
      buf += d;
      if (buf.length > 256 * 1024) { sock.destroy(); clearTimeout(timer); reject(new Error("Reply too large")); return; }
      const nl = buf.indexOf("\n");
      if (nl < 0) return;
      clearTimeout(timer);
      sock.end();
      const line = buf.slice(0, nl);
      if (line.startsWith("JSON ")) {
        try { resolve(JSON.parse(line.slice(5))); } catch { reject(new Error("Bad reply")); }
      } else resolve({ ok: line.startsWith("OK"), label: line.slice(3), error: line.startsWith("ERR") ? line.slice(4) : "" });
    });
    sock.on("error", (e) => { clearTimeout(timer); reject(e); });
  });
}

let chain = Promise.resolve();
/** Send one command; waits its turn. Retries briefly while the pipe is busy with another client. */
export function send(req) {
  const run = async () => {
    for (let attempt = 0; ; attempt++) {
      try {
        return await once(req);
      } catch (e) {
        const busy = e && (e.code === "EBUSY" || e.code === "EPIPE" || e.code === "ECONNRESET");
        if (!busy || attempt >= 6) throw e;
        await new Promise((r) => setTimeout(r, 15 + attempt * 20));
      }
    }
  };
  const p = chain.then(run, run);
  chain = p.catch(() => {});
  return p;
}
