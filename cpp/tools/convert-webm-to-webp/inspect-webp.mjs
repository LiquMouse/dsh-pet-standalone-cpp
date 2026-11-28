#!/usr/bin/env node
// inspect-webp.mjs - dev tool for the animated WebP assets produced by convert-webm-to-webp.mjs.
//
// Why this exists: the ffmpeg 8.1 build on the build machine has a native "webp" decoder that
// rejects animated files ("skipping unsupported chunk: ANIM/ANMF", "image data not found"), so
// ffprobe cannot report canvas size / frame count / duration for assets/webp/*.webp. This tool
// parses the RIFF container itself and reconstructs single frames as standalone still WebP files,
// which ffmpeg *can* decode, so alpha/RGB can still be measured against the source WebM.
//
// Subcommands
//   probe  <file.webp...>                     - RIFF metadata as JSON (canvas, frames, duration, loop)
//   frames <file.webp> --frames 0,63,126      - frame table (rect/duration/flags/alpha chunk)
//   extract <file.webp> --frames ... --out D  - extract frames as .webp/.png + alpha histogram
//   compare <file.webp> <source.webm> --frames ... - per-frame alpha + RGB diff vs the source WebM
//
// No npm dependencies; needs ffmpeg/ffprobe (FFMPEG / FFPROBE env vars, else D:\\ffmpeg\\bin).

import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";

// FFMPEG / FFPROBE may point at either the executable or its directory (the build machine's
// environment exports FFMPEG=D:\\ffmpeg\\bin). Resolve to an existing executable.
function resolveTool(envName, exeName, fallback) {
  const raw = process.env[envName];
  const candidates = [];
  if (raw) {
    candidates.push(raw);
    candidates.push(path.join(raw, exeName));
    candidates.push(raw + ".exe");
  }
  candidates.push(fallback, exeName);
  for (const c of candidates) {
    if (fs.existsSync(c) && fs.statSync(c).isFile()) return c;
  }
  return exeName; // let the OS resolve it from PATH
}

const FFMPEG = resolveTool("FFMPEG", "ffmpeg.exe", "D:/ffmpeg/bin/ffmpeg.exe");
const FFPROBE = resolveTool("FFPROBE", "ffprobe.exe", "D:/ffmpeg/bin/ffprobe.exe");

function run(args, opts = {}) {
  const r = spawnSync(FFMPEG, args, { maxBuffer: 64 * 1024 * 1024, ...opts });
  if (r.error) throw r.error;
  if (r.status !== 0) {
    throw new Error(FFMPEG + " " + args.join(" ") + " failed (" + r.status + "): " + String(r.stderr || ""));
  }
  return r.stdout;
}

function tag(buf, off) {
  return buf.toString("latin1", off, off + 4);
}

export function parseAnimation(buf) {
  if (tag(buf, 0) !== "RIFF" || tag(buf, 8) !== "WEBP") throw new Error("not a RIFF/WEBP file");
  const result = { size: buf.length, canvasWidth: 0, canvasHeight: 0, hasAlpha: false, loopCount: 0, backgroundColor: 0, frames: [] };
  let off = 12;
  let pendingAnim = null;
  while (off + 8 <= buf.length) {
    const id = tag(buf, off);
    const chunkSize = buf.readUInt32LE(off + 4);
    const body = off + 8;
    if (id === "VP8X") {
      const flags = buf[body];
      result.hasAlpha = (flags & 0x10) !== 0;
      result.canvasWidth = buf.readUIntLE(body + 4, 3) + 1;
      result.canvasHeight = buf.readUIntLE(body + 7, 3) + 1;
    } else if (id === "ANIM") {
      const bg = buf.readUInt32LE(body);
      result.backgroundColor = bg;
      result.loopCount = buf.readUInt16LE(body + 4);
      pendingAnim = true;
    } else if (id === "ANMF") {
      const x = buf.readUIntLE(body, 3) * 2;
      const y = buf.readUIntLE(body + 3, 3) * 2;
      const w = buf.readUIntLE(body + 6, 3) + 1;
      const h = buf.readUIntLE(body + 9, 3) + 1;
      const durationMs = buf.readUIntLE(body + 12, 3);
      const flags = buf[body + 15];
      const frame = {
        index: result.frames.length,
        x, y, width: w, height: h, durationMs,
        disposeToBackground: (flags & 0x01) !== 0,
        noBlend: (flags & 0x02) !== 0,
        subChunks: {},
        bitstream: [],
      };
      // Sub-chunks: ALPH (lossless alpha plane) + VP8 (lossy) or VP8L (lossless).
      let sub = body + 16;
      const end = body + chunkSize;
      while (sub + 8 <= end) {
        const subId = tag(buf, sub);
        const subSize = buf.readUInt32LE(sub + 4);
        frame.subChunks[subId.trim()] = subSize;
        if (subId === "ALPH" || subId === "VP8 " || subId === "VP8L") {
          frame.bitstream.push({ id: subId, data: buf.subarray(sub + 8, sub + 8 + subSize) });
        }
        sub += 8 + subSize + (subSize & 1);
      }
      result.frames.push(frame);
    }
    off += 8 + chunkSize + (chunkSize & 1);
  }
  if (!result.frames.length) throw new Error("no ANMF frames found");
  result.durationMs = result.frames.reduce((a, f) => a + f.durationMs, 0);
  result.isAnimation = !!pendingAnim;
  return result;
}

function riffChunk(id, payload) {
  const head = Buffer.alloc(8);
  head.write(id, 0, "latin1");
  head.writeUInt32LE(payload.length, 4);
  const pad = payload.length & 1 ? Buffer.alloc(1) : Buffer.alloc(0);
  return Buffer.concat([head, payload, pad]);
}

// Rebuild one ANMF frame as a standalone still WebP that ffmpeg can decode.
export function frameToStill(anim, frame) {
  const vp8x = Buffer.alloc(10);
  const hasAlpha = frame.bitstream.some((b) => b.id === "ALPH");
  vp8x[0] = hasAlpha ? 0x10 : 0x00;
  vp8x.writeUIntLE(frame.width - 1, 4, 3);
  vp8x.writeUIntLE(frame.height - 1, 7, 3);
  const chunks = [riffChunk("VP8X", vp8x)];
  for (const b of frame.bitstream) chunks.push(riffChunk(b.id, b.data));
  const body = Buffer.concat(chunks);
  const riff = Buffer.alloc(12);
  riff.write("RIFF", 0, "latin1");
  riff.writeUInt32LE(body.length + 4, 4);
  riff.write("WEBP", 8, "latin1");
  return Buffer.concat([riff, body]);
}

function decodeStillRgba(stillBuffer) {
  const tmp = path.join(process.env.TEMP || ".", "inspect-webp-" + process.pid + "-" + Date.now() + ".webp");
  fs.writeFileSync(tmp, stillBuffer);
  try {
    return run(["-hide_banner", "-v", "error", "-nostdin", "-f", "image2", "-c:v", "webp", "-i", tmp,
      "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgba", "-"]);
  } finally {
    fs.rmSync(tmp, { force: true });
  }
}

function alphaStats(rgba, width, height) {
  let min = 255, max = 0, transparent = 0, partial = 0, opaque = 0, sum = 0;
  const hist = new Array(256).fill(0);
  const n = width * height;
  for (let i = 0; i < n; i++) {
    const a = rgba[i * 4 + 3];
    hist[a]++;
    sum += a;
    if (a < min) min = a;
    if (a > max) max = a;
    if (a === 0) transparent++;
    else if (a === 255) opaque++;
    else partial++;
  }
  return { min, max, mean: +(sum / n).toFixed(3), transparent, partial, opaque, hist };
}

// RGB of the fully transparent border pixels must not be a black fringe; report the darkest
// pixels that are semi-transparent (0 < a < 250), which is where premultiply errors show up.
function edgeStats(rgba, width, height) {
  let edgeCount = 0, darkestLuma = 255, darkEdgePixels = 0;
  const n = width * height;
  for (let i = 0; i < n; i++) {
    const a = rgba[i * 4 + 3];
    if (a === 0 || a >= 250) continue;
    edgeCount++;
    const luma = 0.2126 * rgba[i * 4] + 0.7152 * rgba[i * 4 + 1] + 0.0722 * rgba[i * 4 + 2];
    if (luma < darkestLuma) darkestLuma = luma;
    if (luma < 6) darkEdgePixels++;
  }
  return { edgePixels: edgeCount, darkestEdgeLuma: +darkestLuma.toFixed(2), nearBlackEdgePixels: darkEdgePixels };
}

function decodeSourceFrames(webm, indices, width, height) {
  const expr = indices.map((i) => "eq(n\\," + i + ")").join("+");
  const raw = run(["-hide_banner", "-v", "error", "-nostdin", "-c:v", "libvpx-vp9", "-i", webm,
    "-vf", "select='" + expr + "'", "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgba", "-"]);
  const frameSize = width * height * 4;
  if (raw.length < frameSize * indices.length) {
    throw new Error("source decode returned " + raw.length + " bytes, expected " + frameSize * indices.length);
  }
  return indices.map((idx, k) => ({ index: idx, data: raw.subarray(k * frameSize, (k + 1) * frameSize) }));
}

// RGB under fully transparent pixels is not defined by the format (libwebp stores premultiplied
// RGB, so alpha=0 pixels decode to black). Compare premultiplied RGB, which is what the compositor
// actually shows, otherwise the score is dominated by meaningless transparent-area colour.
function psnrPremultiplied(a, b) {
  let se = 0, count = 0;
  for (let i = 0; i < a.length; i += 4) {
    const ba = b[i + 3] / 255, aa = a[i + 3] / 255;
    for (let c = 0; c < 3; c++) {
      const d = a[i + c] * aa - b[i + c] * ba;
      se += d * d;
      count++;
    }
  }
  const mse = se / count;
  return mse === 0 ? 99 : +(10 * Math.log10((255 * 255) / mse)).toFixed(3);
}

function alphaDiff(a, b) {
  let max = 0, se = 0, n = 0, changed = 0;
  for (let i = 3; i < a.length; i += 4) {
    const d = Math.abs(a[i] - b[i]);
    if (d > max) max = d;
    if (d > 0) changed++;
    se += d * d;
    n++;
  }
  return { maxAbsDiff: max, changedPixels: changed, totalPixels: n, psnrAlpha: se === 0 ? 99 : +(10 * Math.log10((255 * 255) / (se / n))).toFixed(3) };
}

function pickIndices(spec, frameCount) {
  if (!spec) {
    return [...new Set([0, Math.floor(frameCount / 2), frameCount - 1])];
  }
  return spec.split(",").map((s) => {
    const t = s.trim();
    if (t === "mid") return Math.floor(frameCount / 2);
    if (t === "last") return frameCount - 1;
    if (t === "first") return 0;
    const n = Number(t);
    if (!Number.isInteger(n) || n < 0 || n >= frameCount) throw new Error("frame index out of range: " + t);
    return n;
  });
}

function argValue(argv, name, fallback) {
  const i = argv.indexOf(name);
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback;
}

function main(argv) {
  const [cmd, ...rest] = argv;
  if (!cmd || cmd === "--help" || cmd === "-h") {
    console.log("usage: node inspect-webp.mjs <probe|frames|extract|compare> <file.webp> [--frames 0,mid,last] [--out DIR] [--source x.webm]");
    return 0;
  }
  if (cmd === "probe") {
    const files = rest.filter((a) => !a.startsWith("--"));
    for (const f of files) {
      const anim = parseAnimation(fs.readFileSync(f));
      console.log(JSON.stringify({
        file: f,
        canvas: anim.canvasWidth + "x" + anim.canvasHeight,
        frameCount: anim.frames.length,
        durationMs: anim.durationMs,
        loopCount: anim.loopCount,
        hasAlpha: anim.hasAlpha,
        sizeBytes: anim.size,
      }));
    }
    return 0;
  }
  const file = rest[0];
  if (!file) throw new Error("missing <file.webp>");
  const anim = parseAnimation(fs.readFileSync(file));
  const indices = pickIndices(argValue(rest, "--frames", null), anim.frames.length);
  if (cmd === "frames") {
    for (const f of anim.frames) {
      console.log(JSON.stringify({ index: f.index, x: f.x, y: f.y, w: f.width, h: f.height, durationMs: f.durationMs, disposeToBackground: f.disposeToBackground, noBlend: f.noBlend, subChunks: f.subChunks, bytes: anim.size }));
    }
    return 0;
  }
  if (cmd === "extract") {
    const outDir = argValue(rest, "--out", ".scratch/anim/frames");
    fs.mkdirSync(outDir, { recursive: true });
    const base = path.basename(file).replace(/\.webp$/i, "");
    for (const idx of indices) {
      const frame = anim.frames[idx];
      const still = frameToStill(anim, frame);
      const rgba = decodeStillRgba(still);
      const p = path.join(outDir, base + "-f" + String(idx).padStart(3, "0"));
      fs.writeFileSync(p + ".webp", still);
      const stats = alphaStats(rgba, frame.width, frame.height);
      const edge = edgeStats(rgba, frame.width, frame.height);
      run(["-hide_banner", "-v", "error", "-nostdin", "-f", "image2", "-c:v", "webp", "-i", p + ".webp",
        "-frames:v", "1", "-pix_fmt", "rgba", "-y", p + ".png"]);
      console.log(JSON.stringify({ file, frame: idx, rect: frame.width + "x" + frame.height + "+" + frame.x + "+" + frame.y, png: p + ".png", alpha: { min: stats.min, max: stats.max, mean: stats.mean, partialAlphaPixels: stats.partial, transparentPixels: stats.transparent, opaquePixels: stats.opaque }, edge }));
    }
    return 0;
  }
  if (cmd === "compare") {
    const source = argValue(rest, "--source", null) || rest[1];
    if (!source) throw new Error("compare needs --source <source.webm>");
    const { canvasWidth: w, canvasHeight: h } = anim;
    const srcFrames = decodeSourceFrames(source, indices, w, h);
    const out = { webp: file, source, canvas: w + "x" + h, frames: [] };
    for (let k = 0; k < indices.length; k++) {
      const idx = indices[k];
      const frame = anim.frames[idx];
      // Compose the frame onto a transparent canvas at its rect offset, honoring no-blend.
      const still = decodeStillRgba(frameToStill(anim, frame));
      const canvas = Buffer.alloc(w * h * 4);
      for (let row = 0; row < frame.height; row++) {
        const s = row * frame.width * 4;
        const d = ((frame.y + row) * w + frame.x) * 4;
        still.copy(canvas, d, s, s + frame.width * 4);
      }
      const src = srcFrames[k].data;
      const a = alphaStats(canvas, w, h);
      const b = alphaStats(src, w, h);
      out.frames.push({
        index: idx,
        rect: frame.width + "x" + frame.height + "+" + frame.x + "+" + frame.y,
        durationMs: frame.durationMs,
        alpha: alphaDiff(canvas, src),
        psnrRgbPremultiplied: psnrPremultiplied(canvas, src),
        webpAlpha: { partialAlphaPixels: a.partial, transparentPixels: a.transparent, histogramLevels: a.hist.filter((c) => c > 0).length },
        sourceAlpha: { partialAlphaPixels: b.partial, transparentPixels: b.transparent, histogramLevels: b.hist.filter((c) => c > 0).length },
        edge: edgeStats(canvas, w, h),
        sourceEdge: edgeStats(src, w, h),
      });
    }
    console.log(JSON.stringify(out, null, 2));
    return 0;
  }
  throw new Error("unknown subcommand: " + cmd);
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try {
    process.exitCode = main(process.argv.slice(2));
  } catch (err) {
    console.error("error: " + err.message);
    process.exitCode = 1;
  }
}
