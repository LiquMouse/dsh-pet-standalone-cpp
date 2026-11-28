#!/usr/bin/env node
/**
 * 契约用例执行器（M0）——抓取与差分共用的那一个引擎。
 *
 * 两种模式：
 *   --mode record  对旧服务跑一遍用例，把每一步的归一化响应写进 tests/fixtures/golden/
 *   --mode diff    对被测服务重放同一批用例，归一化后与夹具逐条比对（并重跑断言）
 *
 * 输出约定（差分脚本与验收按它取数）：
 *   每条用例一行：<id>  PASS / FAIL（失败时最多打印 3 个差异字段）
 *   最后一行：contract diff: N differences（N = 差异数，也是退出码；0 才算过）
 */
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import http from 'node:http';
import { dirname, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { createNormalizer } from './normalize.mjs';
import { ROUTE_PREFIX, cases } from './spec.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(HERE, '..', '..');
const DEFAULT_FIXTURE_DIR = join(REPO_ROOT, 'tests', 'fixtures', 'golden');
const DEFAULT_ASSETS_CONFIG = join(REPO_ROOT, 'assets', 'config.jsonc');

/** 一条用例最多打印几个差异字段（验收要求：前 3 个） */
const MAX_DIFF_LINES = 3;

const sleep = (ms) => new Promise((accept) => setTimeout(accept, ms));

// ---------- JSONC（与宿主同一个容忍口径：剥 // 与 /* */ 注释后按 JSON 解析） ----------

const BACKSLASH = String.fromCharCode(92);

/** 剥注释：逐字符扫描，字符串里的 // 与 /* 不当注释 */
export function parseJsonc(text) {
  let out = '';
  let inString = false;
  let escape = false;
  for (let i = 0; i < text.length; i += 1) {
    const ch = text[i];
    const next = text[i + 1];
    if (inString) {
      out += ch;
      if (escape) escape = false;
      else if (ch === BACKSLASH) escape = true;
      else if (ch === '"') inString = false;
      continue;
    }
    if (ch === '"') {
      inString = true;
      out += ch;
      continue;
    }
    if (ch === '/' && next === '/') {
      while (i < text.length && text[i] !== '\n') i += 1;
      continue;
    }
    if (ch === '/' && next === '*') {
      i += 2;
      while (i < text.length && !(text[i] === '*' && text[i + 1] === '/')) i += 1;
      i += 1;
      continue;
    }
    out += ch;
  }
  try {
    return JSON.parse(out);
  } catch {
    return undefined;
  }
}

// ---------- HTTP（用 node:http 而不是 fetch：需要能自定义 Host 头做访问边界用例） ----------

function httpRequest(base, step) {
  const req = step.req;
  const target = new URL(base);
  const path = (req.noPrefix ? '' : ROUTE_PREFIX) + (req.path ?? '');
  const payload =
    req.json !== undefined
      ? Buffer.from(JSON.stringify(req.json), 'utf8')
      : req.body !== undefined
        ? Buffer.from(String(req.body), 'utf8')
        : null;
  const headers = { ...(req.headers ?? {}) };
  if (payload) {
    headers['content-type'] = 'application/json';
    headers['content-length'] = String(payload.length);
  }
  const method = req.method ?? 'GET';
  return new Promise((accept, reject) => {
    const request = http.request(
      {
        host: target.hostname,
        port: target.port,
        path,
        method,
        headers,
        timeout: 20000,
      },
      (res) => {
        const chunks = [];
        res.on('data', (chunk) => chunks.push(chunk));
        res.on('end', () => {
          accept({
            status: res.statusCode ?? 0,
            contentType: res.headers['content-type'],
            cacheControl: res.headers['cache-control'],
            buffer: Buffer.concat(chunks),
          });
        });
      },
    );
    request.on('timeout', () => request.destroy(new Error(method + ' ' + path + ' 超时')));
    request.on('error', (error) => reject(new Error(method + ' ' + path + ' 失败：' + error.message)));
    if (payload) request.write(payload);
    request.end();
  });
}

/**
 * 有界轮询：TTL / 异步收敛这类语义只能断言「在有界时间内收敛到某个状态」，不能靠一次固定 sleep。
 * step.waitUntil = { path?, pick?, predicate, timeoutMs?, intervalMs? }；超时后仍返回最后一次响应，
 * 由随后的 check 给出可读的差异（并额外抛一条超时说明）。
 */
async function pollUntil(step, ctx) {
  const spec = step.waitUntil;
  const path = spec.path ?? '/state';
  const timeoutMs = spec.timeoutMs ?? 6000;
  const intervalMs = spec.intervalMs ?? 100;
  const deadline = Date.now() + timeoutMs;
  let last;
  let lastValue;
  const startedAt = Date.now();
  while (Date.now() < deadline) {
    last = await httpRequest(ctx.base, { req: { method: 'GET', path } });
    const body = readBody({ req: {} }, last);
    lastValue = spec.pick ? pickPath(body, spec.pick) : body;
    if (spec.predicate(lastValue, body)) {
      if (ctx.verbose) console.log('  (waitUntil ' + step.label + ' 收敛于 ' + (Date.now() - startedAt) + 'ms)');
      return last;
    }
    await sleep(intervalMs);
  }
  console.log(
    '  [warn] waitUntil 超时 ' + timeoutMs + 'ms：' + step.label + ' 最后值 ' + JSON.stringify(lastValue),
  );
  return last;
}

/** 取点号路径（只走对象属性，不参与数组下标；数组按值返回） */
function pickPath(value, path) {
  let cursor = value;
  for (const key of String(path).split('.')) {
    if (cursor === null || typeof cursor !== 'object' || !(key in cursor)) {
      throw new Error('夹具取值路径不存在：' + path);
    }
    cursor = cursor[key];
  }
  return cursor;
}

/** 把响应正文解析成可比较的值：JSON / 文本 / 素材摘要（不记录字节本身） */
function readBody(step, response) {
  if (step.as === 'binary') {
    return {
      size: response.buffer.length,
      sha256: createHash('sha256').update(response.buffer).digest('hex'),
    };
  }
  const text = response.buffer.toString('utf8');
  const contentType = String(response.contentType ?? '');
  if (contentType.includes('json')) {
    try {
      return JSON.parse(text);
    } catch {
      throw new Error('响应声明是 JSON 但解析失败：' + text.slice(0, 120));
    }
  }
  return text;
}

/** 只挑 step.pick 指定的几段：字符串 → 该值；数组 → {路径: 值} */
function applyPick(step, body) {
  if (step.pick === undefined) return body;
  if (typeof step.pick === 'string') return pickPath(body, step.pick);
  const out = {};
  for (const path of step.pick) out[path] = pickPath(body, path);
  return out;
}

// ---------- 隔离数据目录上的文件步骤（准备步骤：种用户配置 / 读回白名单落盘结果） ----------

const FS_TARGETS = {
  'user-config': 'main-config.jsonc',
  memory: 'memory.json',
};

function fsFilePath(target, ctx) {
  const name = FS_TARGETS[target];
  if (!name) throw new Error('未知的 fs target：' + target);
  if (!ctx.dataDir) throw new Error('用例需要 --data-dir（隔离数据目录）才能做文件断言');
  return join(ctx.dataDir, name);
}

function runFsStep(step, ctx) {
  const file = fsFilePath(step.fs.target, ctx);
  if (step.fs.op === 'write') {
    mkdirSync(dirname(file), { recursive: true });
    const text =
      typeof step.fs.content === 'string'
        ? step.fs.content
        : JSON.stringify(step.fs.content, null, 2) + '\n';
    writeFileSync(file, text, 'utf8');
    // 写后回读校验：Windows 上偶发的写盘/占用抖动不该变成一条「协议差异」（也让诊断指向真正的原因）
    if (readFileSync(file, 'utf8') !== text) {
      writeFileSync(file, text, 'utf8');
      if (readFileSync(file, 'utf8') !== text) {
        throw new Error('准备步骤写入未生效：' + file + '（用例需要它来构造前置状态）');
      }
    }
    return { op: 'write', target: step.fs.target, bytes: Buffer.byteLength(text, 'utf8') };
  }
  if (step.fs.op === 'remove') {
    rmSync(file, { force: true });
    return { op: 'remove', target: step.fs.target, removed: true };
  }
  if (!existsSync(file)) return { op: 'read', target: step.fs.target, exists: false };
  const text = readFileSync(file, 'utf8');
  return {
    op: 'read',
    target: step.fs.target,
    exists: true,
    bytes: Buffer.byteLength(text, 'utf8'),
    text,
    json: parseJsonc(text),
  };
}

// ---------- 深度比较：只为了打印「第几个字段不同」 ----------

function show(value) {
  const text = JSON.stringify(value);
  if (text === undefined) return String(value);
  return text.length > 160 ? text.slice(0, 157) + '...' : text;
}

function typeOf(value) {
  if (value === null) return 'null';
  if (Array.isArray(value)) return 'array';
  return typeof value;
}

export function collectDiffs(expected, actual, path, out) {
  out = out ?? [];
  path = path ?? '';
  if (out.length >= MAX_DIFF_LINES) return out;
  const typeE = typeOf(expected);
  const typeA = typeOf(actual);
  if (typeE !== typeA) {
    out.push({ path: path || '(root)', expected, actual, kind: 'type' });
    return out;
  }
  if (typeE === 'array') {
    if (expected.length !== actual.length) {
      out.push({ path: path + '.length', expected: expected.length, actual: actual.length, kind: 'length' });
    }
    const max = Math.max(expected.length, actual.length);
    for (let i = 0; i < max && out.length < MAX_DIFF_LINES; i += 1) {
      collectDiffs(expected[i], actual[i], path + '[' + i + ']', out);
    }
    return out;
  }
  if (typeE === 'object') {
    const keysE = Object.keys(expected);
    const keysA = Object.keys(actual);
    for (const key of keysE) {
      if (!keysA.includes(key)) {
        out.push({ path: (path ? path + '.' : '') + key, expected: expected[key], actual: '<缺失>', kind: 'missing' });
        if (out.length >= MAX_DIFF_LINES) return out;
      }
    }
    for (const key of keysA) {
      if (!keysE.includes(key)) {
        out.push({ path: (path ? path + '.' : '') + key, expected: '<缺失>', actual: actual[key], kind: 'extra' });
        if (out.length >= MAX_DIFF_LINES) return out;
      }
    }
    for (const key of keysE) {
      if (!keysA.includes(key)) continue;
      if (out.length >= MAX_DIFF_LINES) return out;
      collectDiffs(expected[key], actual[key], (path ? path + '.' : '') + key, out);
    }
    return out;
  }
  if (expected !== actual) out.push({ path: path || '(root)', expected, actual, kind: 'value' });
  return out;
}

// ---------- 断言助手：用例里的 check(t, h) 用它表达「归一化断言」 ----------

function makeHelpers(ctx) {
  return {
    eq(actual, expected, what) {
      if (actual !== expected) {
        throw new Error(what + '：期望 ' + show(expected) + '，实际 ' + show(actual));
      }
    },
    deep(actual, expected, what) {
      const diffs = collectDiffs(expected, actual, '', []);
      if (diffs.length > 0) {
        const first = diffs[0];
        throw new Error(whyText(what, first));
      }
    },
    ok(condition, what) {
      if (!condition) throw new Error(what);
    },
    /** 原始（未归一化）响应正文：counter / TTL 这类断言要看真值 */
    raw(label) {
      if (!(label in ctx.raw)) throw new Error('用例没有这一步：' + label);
      return ctx.raw[label];
    },
    /** 归一化后的响应正文（与夹具同一口径） */
    norm(label) {
      if (!(label in ctx.normalized)) throw new Error('用例没有这一步：' + label);
      return ctx.normalized[label];
    },
    /** 文件步骤的结果（准备步骤专用） */
    fs(label) {
      if (!(label in ctx.fsResults)) throw new Error('用例没有这个文件步骤：' + label);
      return ctx.fsResults[label];
    },
    get assetsConfigText() {
      return ctx.assetsConfigText;
    },
    /** 本次运行的隔离数据目录（= <DSH_HOME>/dsh-pet-ng）与数据根 */
    get dataDir() {
      return ctx.dataDir;
    },
    get dshHome() {
      return ctx.dshHome;
    },
  };
}

function whyText(what, diff) {
  const expected = diff.kind === 'missing' ? '<缺失>' : show(diff.expected);
  const actual = diff.kind === 'extra' ? '<缺失>' : show(diff.actual);
  return what + '：' + diff.path + ' 期望 ' + expected + '，实际 ' + actual;
}

/** 等新服务就绪：/health 通 + 启动那一拍余额已写入 + 还没有任何工作状态/宠物写入 */
async function waitReady(ctx, timeoutMs) {
  const started = Date.now();
  let last = '';
  while (Date.now() - started < timeoutMs) {
    try {
      const health = await httpRequest(ctx.base, { req: { method: 'GET', path: '/health', noPrefix: true } });
      if (health.status !== 200) throw new Error('/health 状态码 ' + health.status);
      const state = await httpRequest(ctx.base, { req: { method: 'GET', path: '/state' } });
      const body = JSON.parse(state.buffer.toString('utf8'));
      const balanceReady = body.sections.balance.data !== null;
      const idle = body.sections.workStatus.data === null;
      const noPets = Object.keys(body.pets).length === 0;
      if (balanceReady && idle && noPets) return;
      last =
        'balance=' +
        (balanceReady ? 'ready' : 'pending') +
        ' workStatus=' +
        (idle ? 'null' : String(body.sections.workStatus.data?.state)) +
        ' pets=' +
        Object.keys(body.pets).length;
    } catch (error) {
      last = error.message;
    }
    await sleep(250);
  }
  throw new Error(
    '服务在 ' +
      timeoutMs +
      'ms 内没有进入「新起且空闲」状态（' +
      last +
      '）。夹具必须在**新起的**服务上录制/比对：请用隔离数据目录重启被测程序。',
  );
}

/**
 * 数据目录一致性检查：宿主报的 /config/meta.user 必须就是我们即将做文件断言的那个文件。
 *
 * 为什么必须有：端口被上一轮残留实例占着时，新进程会顺延到 7452，而探测用的 7451 会连到旧实例——
 * 于是「HTTP 断言打在一个数据目录、文件断言打在另一个」这种鬼差异会冒出来，且极难定位。
 * 这里先把它变成一句明确的话。
 */
async function verifyDataDir(ctx) {
  if (!ctx.dataDir) return;
  const meta = JSON.parse((await httpRequest(ctx.base, { req: { method: 'GET', path: '/config/meta' } })).buffer.toString('utf8'));
  const reported = String(meta.user ?? '');
  const expected = join(ctx.dataDir, 'main-config.jsonc');
  const norm = (value) => value.split(String.fromCharCode(92)).join('/').toLowerCase();
  if (norm(reported) !== norm(expected)) {
    throw new Error(
      '数据目录对不上：宿主报的 user 配置是 ' + reported + '，本用例要做文件断言的是 ' + expected +
        '（常见原因：端口 ' + ctx.base + ' 被上一轮残留实例占着，新进程顺延到了别的端口）',
    );
  }
}

// ---------- 单条用例 ----------

async function runCase(testCase, ctx, normalizer) {
  ctx.raw = {};
  ctx.normalized = {};
  ctx.fsResults = {};
  const steps = {};
  let normalizeCount = 0;
  const fields = {};
  const stepCount = testCase.steps.filter((step) => step.sleepMs === undefined).length;
  for (const step of testCase.steps) {
    if (step.sleepMs !== undefined) {
      await sleep(step.sleepMs);
      continue;
    }
    if (step.fs) {
      const result = runFsStep(step, ctx);
      ctx.fsResults[step.label] = result;
      continue;
    }
    if (step.waitUntil) {
      const response = await pollUntil(step, ctx);
      const picked = applyPick(step, readBody(step, response));
      ctx.raw[step.label] = picked;
      const normalized = normalizer.normalize(picked);
      ctx.normalized[step.label] = normalized.value;
      if (!step.skipRecord) {
        steps[step.label] = {
          status: response.status,
          contentType: response.contentType,
          ...(response.cacheControl === undefined ? {} : { cacheControl: response.cacheControl }),
          body: normalized.value,
        };
        normalizeCount += normalized.count;
        for (const [name, count] of Object.entries(normalized.fields)) {
          fields[name] = (fields[name] ?? 0) + count;
        }
      }
      continue;
    }
    const response = await httpRequest(ctx.base, step);
    const picked = applyPick(step, readBody(step, response));
    // raw 与 normalized 都是「pick 之后」的值：断言看真值（counter / TTL），夹具看归一化值，两者同源
    ctx.raw[step.label] = picked;
    const normalized = normalizer.normalize(picked);
    ctx.normalized[step.label] = normalized.value;
    if (step.skipRecord) continue;
    steps[step.label] = {
      status: response.status,
      contentType: response.contentType,
      ...(response.cacheControl === undefined ? {} : { cacheControl: response.cacheControl }),
      body: normalized.value,
    };
    normalizeCount += normalized.count;
    for (const [name, count] of Object.entries(normalized.fields)) {
      fields[name] = (fields[name] ?? 0) + count;
    }
  }
  const helpers = makeHelpers(ctx);
  testCase.check(steps, helpers);
  return { steps, stepCount, normalizeCount, fields };
}

function fixturePath(ctx, testCase) {
  return join(ctx.fixtureDir, testCase.fixture);
}

function loadFixture(ctx, testCase) {
  const file = fixturePath(ctx, testCase);
  if (!existsSync(file)) {
    throw new Error('夹具缺失：' + file + '（先跑 scripts/capture-golden.mjs 录制）');
  }
  return JSON.parse(readFileSync(file, 'utf8'));
}

function writeFixture(ctx, testCase, steps) {
  const file = fixturePath(ctx, testCase);
  mkdirSync(dirname(file), { recursive: true });
  const doc = {
    case: testCase.id,
    title: testCase.title,
    routePrefix: ROUTE_PREFIX,
    source: ctx.sourceLabel,
    steps,
  };
  writeFileSync(file, JSON.stringify(doc, null, 2) + '\n', 'utf8');
  return file;
}

// ---------- 主流程 ----------

function parseArgs(argv) {
  const out = {};
  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (!arg.startsWith('--')) continue;
    const eq = arg.indexOf('=');
    if (eq > 0) {
      out[arg.slice(2, eq)] = arg.slice(eq + 1);
      continue;
    }
    const key = arg.slice(2);
    const next = argv[i + 1];
    if (next !== undefined && !next.startsWith('--')) {
      out[key] = next;
      i += 1;
    } else {
      out[key] = true;
    }
  }
  return out;
}

/**
 * 跑完整套用例。
 * @returns {{ differences: number, results: Array<{ id: string, ok: boolean, lines: string[] }> }}
 */
export async function runCases(options) {
  const mode = options.mode ?? 'diff';
  const ctx = {
    base: options.base,
    dataDir: options.dataDir,
    dshHome: options.dshHome ?? '',
    fixtureDir: options.fixtureDir ?? DEFAULT_FIXTURE_DIR,
    verbose: options.verbose === true,
    sourceLabel: options.sourceLabel ?? 'legacy-electron-1.0.2',
    assetsConfigText: readFileSync(options.assetsConfig ?? DEFAULT_ASSETS_CONFIG, 'utf8'),
    raw: {},
    normalized: {},
    fsResults: {},
    normalizeCount: 0,
    fields: {},
  };
  const normalizer = createNormalizer({ dshHome: options.dshHome ?? '' });
  const results = [];
  let differences = 0;
  const log = options.log ?? ((line) => console.log(line));
  if (!options.skipWait) {
    await waitReady(ctx, options.readyTimeoutMs ?? 45000);
    await verifyDataDir(ctx);
    // 启动余波：旧版在头几秒里还要建桌面窗口/装载字体，主进程会被占住几秒（实测 TTL 定时器一度被
    // 拖到 7s 才触发）。所有用例都在「启动彻底安静下来」之后才开始，断言口径才稳定。
    const settleMs = options.settleMs ?? 2500;
    if (settleMs > 0) await sleep(settleMs);
  }
  const suiteStarted = Date.now();
  for (const testCase of cases) {
    const lines = [];
    let caseOk = true;
    if (ctx.verbose) console.log('  (case ' + testCase.id + ' at +' + (Date.now() - suiteStarted) + 'ms)');
    try {
      const { steps, normalizeCount } = await runCase(testCase, ctx, normalizer);
      if (mode === 'record') {
        const file = writeFixture(ctx, testCase, steps);
        lines.push(
          '  recorded ' +
            relative(REPO_ROOT, file).split(String.fromCharCode(92)).join('/') +
            '  steps=' +
            Object.keys(steps).length +
            '  normalized=' +
            normalizeCount,
        );
      } else {
        const fixture = loadFixture(ctx, testCase);
        const diffs = compareSteps(fixture.steps ?? {}, steps);
        for (const diff of diffs) lines.push('  - ' + diff);
        if (diffs.length > 0) {
          caseOk = false;
          differences += diffs.length;
        }
      }
    } catch (error) {
      caseOk = false;
      differences += 1;
      lines.push('  - ' + (error instanceof Error ? error.message : String(error)));
    }
    results.push({ id: testCase.id, ok: caseOk, lines });
    const tag = caseOk ? 'PASS' : 'FAIL';
    log(tag + '  ' + testCase.id.padEnd(26) + testCase.title);
    for (const line of lines) log(line);
  }
  log('contract diff: ' + differences + ' differences');
  return { differences, results };
}

/** 比对一份夹具与本次实际步骤：返回人类可读的差异行（每条用例最多 3 条） */
export function compareSteps(expectedSteps, actualSteps) {
  const lines = [];
  const expectedKeys = Object.keys(expectedSteps);
  const actualKeys = Object.keys(actualSteps);
  for (const key of expectedKeys) {
    if (!actualKeys.includes(key)) lines.push('步骤缺失：' + key);
  }
  for (const key of actualKeys) {
    if (!expectedKeys.includes(key)) lines.push('多出步骤：' + key);
  }
  for (const key of expectedKeys) {
    if (!actualKeys.includes(key)) continue;
    const diffs = collectDiffs(expectedSteps[key], actualSteps[key], '', []);
    for (const diff of diffs) {
      lines.push(
        key +
          (diff.path && diff.path !== '(root)' ? '.' + diff.path : '') +
          ': 期望 ' +
          show(diff.expected) +
          '，实际 ' +
          show(diff.actual),
      );
    }
    if (lines.length >= MAX_DIFF_LINES) break;
  }
  return lines.slice(0, MAX_DIFF_LINES);
}

export const defaults = { REPO_ROOT, DEFAULT_FIXTURE_DIR, DEFAULT_ASSETS_CONFIG };

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const args = parseArgs(process.argv.slice(2));
  const base = String(args.base ?? 'http://127.0.0.1:7451');
  const mode = String(args.mode ?? 'diff');
  try {
    const { differences } = await runCases({
      base,
      mode,
      dataDir: args['data-dir'] ? String(args['data-dir']) : undefined,
      dshHome: args['dsh-home'] ? String(args['dsh-home']) : '',
      fixtureDir: args.fixtures ? String(args.fixtures) : DEFAULT_FIXTURE_DIR,
      assetsConfig: args.assets ? String(args.assets) : DEFAULT_ASSETS_CONFIG,
      sourceLabel: args.source ? String(args.source) : undefined,
      verbose: args.verbose === true,
      settleMs: args['settle-ms'] ? Number(args['settle-ms']) : undefined,
      readyTimeoutMs: args['ready-timeout'] ? Number(args['ready-timeout']) : 45000,
    });
    process.exitCode = Math.min(differences, 250);
  } catch (error) {
    // 用例没跑起来（服务没起、没就绪、夹具缺失）：这不算「差异」，但也不是 0，退出码必须非零
    console.error('[contract] 失败：' + (error instanceof Error ? error.message : String(error)));
    process.exitCode = 1;
  }
}

