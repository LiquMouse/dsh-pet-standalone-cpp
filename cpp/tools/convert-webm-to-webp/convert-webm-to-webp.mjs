#!/usr/bin/env node
// convert-webm-to-webp.mjs - convert assets/webm/*.webm (VP9 + alpha) to animated WebP.
//
// The runtime plays animations with libwebp's WebPAnimDecoder, so every clip needs to keep
// pixel-exact gradient alpha, the same canvas size, the same 24 fps timing and the same file name
// (only the extension changes). ffmpeg's libwebp_anim encoder is used because:
//   * it writes a real animated WebP (VP8X/ANIM/ANMF) with a lossless ALPH chunk per frame, so
//     alpha stays 8-bit gradient instead of being quantised;
//   * decoding VP9 alpha needs -c:v libvpx-vp9; ffmpeg's native VP9 decoder drops the alpha plane.
//
// Usage (from WSL: run through cmd.exe, or call node.exe directly):
//   node convert-webm-to-webp.mjs                       # incremental convert, quality 75
//   node convert-webm-to-webp.mjs --force               # re-encode everything
//   node convert-webm-to-webp.mjs --quality 90          # higher quality, larger files
//   node convert-webm-to-webp.mjs --lossless            # lossless probe (huge files, for spikes)
//   node convert-webm-to-webp.mjs --only 鲸娘-待机眨眼,东张西望
//
// Exit codes: 0 = all clips converted and verified, 1 = conversion/verification failure.

import fs from "node:fs";
import path from "node:path";
import { spawn } from "node:child_process";
import { fileURLToPath } from "node:url";
import { parseAnimation } from "./inspect-webp.mjs";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, "..", "..", "..");

function resolveTool(envName, exeName, fallback) {
  const raw = process.env[envName];
  const candidates = [];
  if (raw) {
    candidates.push(raw, path.join(raw, exeName), raw + ".exe");
  }
  candidates.push(fallback, exeName);
  for (const c of candidates) {
    if (fs.existsSync(c) && fs.statSync(c).isFile()) return c;
  }
  return exeName;
}

const FFMPEG = resolveTool("FFMPEG", "ffmpeg.exe", "D:/ffmpeg/bin/ffmpeg.exe");
const FFPROBE = resolveTool("FFPROBE", "ffprobe.exe", "D:/ffmpeg/bin/ffprobe.exe");

function parseArgs(argv) {
  const opts = {
    input: path.join(REPO_ROOT, "assets", "webm"),
    output: path.join(REPO_ROOT, "assets", "webp"),
    quality: 75,
    lossless: false,
    force: false,
    jobs: 4,
    report: path.join(REPO_ROOT, ".scratch", "anim", "convert-report.json"),
    only: null,
    limit: 0,
    quiet: false,
    dryRun: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => {
      if (i + 1 >= argv.length) throw new Error("missing value for " + a);
      return argv[++i];
    };
    switch (a) {
      case "--input": opts.input = path.resolve(next()); break;
      case "--output": opts.output = path.resolve(next()); break;
      case "--quality": opts.quality = Number(next()); break;
      case "--lossless": opts.lossless = true; break;
      case "--force": opts.force = true; break;
      case "--jobs": opts.jobs = Math.max(1, Number(next())); break;
      case "--report": opts.report = path.resolve(next()); break;
      case "--only": opts.only = new Set(next().split(",").map((s) => s.trim()).filter(Boolean)); break;
      case "--limit": opts.limit = Number(next()); break;
      case "--quiet": opts.quiet = true; break;
      case "--dry-run": opts.dryRun = true; break;
      case "--help":
      case "-h":
        console.log("usage: convert-webm-to-webp.mjs [--force] [--quality 0-100] [--lossless] [--jobs N] [--input DIR] [--output DIR] [--report FILE] [--only a,b] [--limit N] [--dry-run]");
        process.exit(0);
      // fallthrough
      default:
        if (a.startsWith("--")) throw new Error("unknown option " + a);
    }
  }
  if (!Number.isFinite(opts.quality) || opts.quality < 0 || opts.quality > 100) {
    throw new Error("--quality must be 0..100");
  }
  return opts;
}

function run(exe, args) {
  return new Promise((resolve, reject) => {
    const child = spawn(exe, args, { windowsHide: true });
    let out = "";
    let err = "";
    child.stdout.on("data", (d) => (out += d));
    child.stderr.on("data", (d) => (err += d));
    child.on("error", reject);
    child.on("close", (code) => {
      if (code === 0) resolve(out);
      else reject(new Error(exe + " exited " + code + ": " + err.trim().split("\n").slice(-3).join(" | ")));
    });
  });
}

async function probeSource(file) {
  const json = await run(FFPROBE, [
    "-v", "error",
    "-c:v", "libvpx-vp9", // native VP9 decoder reports yuv420p and hides the alpha plane
    "-select_streams", "v:0",
    "-count_frames",
    "-show_entries", "stream=width,height,avg_frame_rate,nb_read_frames,pix_fmt:format=duration,size",
    "-of", "json",
    file,
  ]);
  const data = JSON.parse(json);
  const s = data.streams[0];
  const [num, den] = String(s.avg_frame_rate).split("/").map(Number);
  return {
    width: s.width,
    height: s.height,
    fps: den ? +(num / den).toFixed(3) : null,
    frames: Number(s.nb_read_frames),
    pixFmt: s.pix_fmt,
    durationMs: Math.round(Number(data.format.duration) * 1000),
    sizeBytes: Number(data.format.size),
  };
}

function encode(source, target, opts) {
  const codecArgs = opts.lossless
    ? ["-c:v", "libwebp_anim", "-lossless", "1"]
    : ["-c:v", "libwebp_anim", "-lossless", "0", "-quality", String(opts.quality)];
  return run(FFMPEG, [
    "-hide_banner", "-v", "error", "-nostdin", "-y",
    "-c:v", "libvpx-vp9", "-i", source,
    ...codecArgs,
    "-loop", "0",           // 0 = loop forever, matches the old <video loop> behaviour
    "-fps_mode", "passthrough", // keep the 24 fps timestamps instead of resampling
    "-an",
    target,
  ]);
}

function fmtBytes(n) {
  if (n >= 1024 * 1024) return (n / 1024 / 1024).toFixed(2) + "MiB";
  if (n >= 1024) return (n / 1024).toFixed(1) + "KiB";
  return n + "B";
}

function median(values) {
  if (!values.length) return 0;
  const s = [...values].sort((a, b) => a - b);
  const mid = s.length >> 1;
  return s.length % 2 ? s[mid] : (s[mid - 1] + s[mid]) / 2;
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  if (!fs.existsSync(opts.input)) throw new Error("input directory not found: " + opts.input);
  fs.mkdirSync(opts.output, { recursive: true });

  const collator = new Intl.Collator("zh-Hans");
  let files = fs.readdirSync(opts.input)
    .filter((f) => f.toLowerCase().endsWith(".webm"))
    .sort(collator.compare);
  if (opts.only) files = files.filter((f) => opts.only.has(f.replace(/\.webm$/i, "")));
  if (opts.limit > 0) files = files.slice(0, opts.limit);
  if (!files.length) throw new Error("no .webm files matched");

  console.log(
    "ffmpeg=" + FFMPEG + " mode=" + (opts.lossless ? "lossless" : "lossy q=" + opts.quality) +
    " jobs=" + opts.jobs + " input=" + opts.input + " output=" + opts.output,
  );

  const records = [];
  const failures = [];
  let cursor = 0;

  async function worker() {
    for (;;) {
      const i = cursor++;
      if (i >= files.length) return;
      const file = files[i];
      const name = file.replace(/\.webm$/i, "");
      const source = path.join(opts.input, file);
      const target = path.join(opts.output, name + ".webp");
      const tag = "[" + String(i + 1).padStart(3) + "/" + files.length + "] " + name;

      let src;
      try {
        src = await probeSource(source);
      } catch (err) {
        failures.push({ name, stage: "probe", error: err.message });
        console.log(tag + "  PROBE FAILED: " + err.message);
        continue;
      }

      const upToDate = !opts.force && !opts.dryRun && fs.existsSync(target)
        && fs.statSync(target).size > 0
        && fs.statSync(target).mtimeMs >= fs.statSync(source).mtimeMs;

      let elapsedMs = 0;
      if (upToDate) {
        console.log(tag + "  skip (up to date)  webm=" + fmtBytes(src.sizeBytes) + " webp=" + fmtBytes(fs.statSync(target).size));
      } else if (opts.dryRun) {
        console.log(tag + "  would convert " + src.width + "x" + src.height + " " + src.fps + "fps " + src.frames + " frames " + src.durationMs + "ms");
        records.push({ name, source, target, src, skipped: false, dryRun: true });
        continue;
      } else {
        const started = process.hrtime.bigint();
        try {
          await encode(source, target, opts);
        } catch (err) {
          failures.push({ name, stage: "encode", error: err.message });
          console.log(tag + "  ENCODE FAILED: " + err.message);
          continue;
        }
        elapsedMs = Number(process.hrtime.bigint() - started) / 1e6;
      }

      // Verify the container: canvas size and total animation duration must match the source.
      let out;
      let verify = "ok";
      try {
        const anim = parseAnimation(fs.readFileSync(target));
        out = {
          width: anim.canvasWidth,
          height: anim.canvasHeight,
          frames: anim.frames.length,
          durationMs: anim.durationMs,
          sizeBytes: anim.size,
          // Lossy frames carry their alpha plane in a separate ALPH chunk; lossless frames carry it
          // inside the VP8L bitstream. Either way a frame must be able to reproduce alpha.
          alphaFrames: anim.frames.filter((f) => f.subChunks.ALPH || f.subChunks.VP8L).length,
        };
        const problems = [];
        if (out.width !== src.width || out.height !== src.height) {
          problems.push("canvas " + out.width + "x" + out.height + " != " + src.width + "x" + src.height);
        }
        if (Math.abs(out.durationMs - src.durationMs) > 42) {
          problems.push("duration " + out.durationMs + "ms != " + src.durationMs + "ms");
        }
        if (!out.alphaFrames) problems.push("no ALPH/VP8L frame (alpha lost)");
        if (problems.length) {
          verify = "FAILED: " + problems.join("; ");
          failures.push({ name, stage: "verify", error: verify });
        }
      } catch (err) {
        verify = "FAILED: " + err.message;
        failures.push({ name, stage: "verify", error: verify });
      }
      const sizeNow = fs.statSync(target).size;
      const ratio = sizeNow / src.sizeBytes;
      const perf = elapsedMs ? elapsedMs.toFixed(0) + "ms" : "-";
      console.log(
        tag +
        "  webm=" + fmtBytes(src.sizeBytes) +
        " webp=" + fmtBytes(sizeNow) +
        " ratio=" + ratio.toFixed(2) + "x" +
        " frames=" + src.frames + "->" + (out ? out.frames : "?") +
        " " + perf +
        " verify=" + verify,
      );
      records.push({ name, source, target, src, out, sizeBytes: sizeNow, ratio, elapsedMs, verify });
    }
  }

  const startedAll = process.hrtime.bigint();
  await Promise.all(Array.from({ length: Math.min(opts.jobs, files.length) }, () => worker()));
  const totalMs = Number(process.hrtime.bigint() - startedAll) / 1e6;

  const converted = records.filter((r) => r.verify === "ok");
  const ratios = converted.filter((r) => !r.dryRun).map((r) => r.ratio).sort((a, b) => a - b);
  const totalSource = converted.reduce((a, r) => a + r.src.sizeBytes, 0);
  const totalOutput = converted.reduce((a, r) => a + (r.sizeBytes || 0), 0);

  const summary = {
    generatedAt: new Date().toISOString(),
    mode: opts.lossless ? "lossless" : "quality=" + opts.quality,
    input: opts.input,
    output: opts.output,
    ffmpeg: FFMPEG,
    clips: records.length,
    converted: converted.length,
    failed: failures.length,
    totalSourceBytes: totalSource,
    totalOutputBytes: totalOutput,
    totalRatio: totalSource ? +(totalOutput / totalSource).toFixed(3) : 0,
    medianRatio: +median(ratios).toFixed(3),
    minRatio: ratios.length ? +ratios[0].toFixed(3) : 0,
    maxRatio: ratios.length ? +ratios[ratios.length - 1].toFixed(3) : 0,
    wallClockMs: Math.round(totalMs),
    totalEncodeMs: Math.round(converted.reduce((a, r) => a + (r.elapsedMs || 0), 0)),
    failures,
    records: records.map((r) => ({
      name: r.name,
      sourceBytes: r.src.sizeBytes,
      webpBytes: r.sizeBytes || 0,
      ratio: r.ratio ? +r.ratio.toFixed(3) : null,
      width: r.src.width,
      height: r.src.height,
      fps: r.src.fps,
      sourceFrames: r.src.frames,
      webpFrames: r.out ? r.out.frames : null,
      sourceDurationMs: r.src.durationMs,
      webpDurationMs: r.out ? r.out.durationMs : null,
      elapsedMs: Math.round(r.elapsedMs || 0),
      verify: r.verify,
    })),
  };

  const reportPath = opts.dryRun ? opts.report.replace(/\.json$/i, "") + ".dry-run.json" : opts.report;
  fs.mkdirSync(path.dirname(reportPath), { recursive: true });
  fs.writeFileSync(reportPath, JSON.stringify(summary, null, 2) + "\n");

  console.log("");
  console.log(
    "converted=" + converted.length + "/" + records.length +
    " failed=" + failures.length +
    " source=" + fmtBytes(totalSource) +
    " webp=" + fmtBytes(totalOutput) +
    " total=" + summary.totalRatio + "x" +
    " median=" + summary.medianRatio + "x" +
    " min=" + summary.minRatio + "x max=" + summary.maxRatio + "x" +
    " wall=" + (totalMs / 1000).toFixed(1) + "s",
  );
  console.log("report=" + reportPath);
  return failures.length ? 1 : 0;
}

main().then(
  (code) => { process.exitCode = code; },
  (err) => { console.error("error: " + err.message); process.exitCode = 1; },
);
