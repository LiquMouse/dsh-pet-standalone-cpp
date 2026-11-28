#!/usr/bin/env node
/**
 * golden 夹具录制器（M0）——**只允许从真实运行的服务抓取，禁止手写响应体**。
 *
 * 两种用法：
 *  1) 自带旧版应用（推荐，一条命令即可，全程隔离）：
 *       node scripts/capture-golden.mjs --legacy-app D:/dsh-pet-standalone/dist/dsh-pet-ng-app
 *     它会把打包版应用复制到 `.scratch/legacy-app-<RunId>/`（每次运行一个全新目录，绝不写旧仓库的 data/），
 *     用全新的 data/ 和固定端口启动，录完自动停机、清理并打印残留进程。
 *  2) 抓一个已经在跑的服务（自己用脚本/手工起好的）：
 *       node scripts/capture-golden.mjs --base http://127.0.0.1:7451 --data-dir <数据根>/dsh-pet-ng --dsh-home <数据根>
 *     服务必须是**新起且空闲**的（第一批用例是只读快照），否则会被 run-cases 的就绪检查挡住。
 *
 * 录制结果：tests/fixtures/golden/*.json（每个文件打印归一化字段数）。夹具只读，更新需重跑本脚本并在文档说明。
 */
import { spawn, spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, rmSync, writeFileSync } from 'node:fs';
import { basename, dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

import { runCases, defaults } from '../tests/contract/run-cases.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(HERE, '..');
const DEFAULT_PORT = 7451;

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

const sleep = (ms) => new Promise((accept) => setTimeout(accept, ms));

/** 删目录：清理失败只告警（上一轮残留的进程可能还占着文件），绝不因此中断录制 */
function removeDirSafe(dir, why) {
  if (!dir || !existsSync(dir)) return true;
  try {
    rmSync(dir, { recursive: true, force: true, maxRetries: 3, retryDelay: 200 });
    return true;
  } catch (error) {
    console.warn('[capture] 清理失败（' + why + '）：' + dir + ' :: ' + error.message);
    return false;
  }
}

/** 用 robocopy 做隔离副本（整份打包版应用，但排除 data/） */
function prepareLegacyCopy(sourceDir, runDir) {
  const targetExe = join(runDir, 'dsh-petNG.exe');
  if (existsSync(targetExe)) return targetExe;
  mkdirSync(runDir, { recursive: true });
  const result = spawnSync(
    'robocopy',
    [sourceDir, runDir, '/E', '/XD', 'data', '/NFL', '/NDL', '/NJH', '/NJS', '/NP', '/MT:16'],
    { stdio: 'inherit' },
  );
  // robocopy 的 0-7 都是成功（1 = 复制了新文件）
  if (result.status !== 0 && result.status > 7) {
    throw new Error('复制旧版应用到 ' + runDir + ' 失败，robocopy 退出码 ' + result.status);
  }
  return targetExe;
}

/** 全新数据目录 + 首启标记（不弹设置窗、不接管真实用户数据） */
function resetDataDir(appDir) {
  const dataRoot = join(appDir, 'data');
  removeDirSafe(dataRoot, '上一轮的数据目录');
  const petDir = join(dataRoot, 'dsh-pet-ng');
  mkdirSync(petDir, { recursive: true });
  writeFileSync(join(petDir, '.initialized'), '1970-01-01T00:00:00.000Z');
  return { dataRoot, petDir };
}

async function waitHealth(base, timeoutMs) {
  const started = Date.now();
  let last = '';
  while (Date.now() - started < timeoutMs) {
    try {
      const res = await fetch(base + '/health');
      if (res.ok) return await res.json();
      last = 'status ' + res.status;
    } catch (error) {
      last = error.message;
    }
    await sleep(250);
  }
  throw new Error('等待 /health 超时（' + last + '）');
}

/** 本次运行的残留进程：按「可执行文件路径」精确匹配，避免把用户自己开的实例算进来 */
function residualPids(exePath) {
  const imageName = basename(exePath).replace(/\.exe$/i, '');
  const command =
    "Get-Process -Name '" +
    imageName +
    "' -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq '" +
    exePath +
    "' } | ForEach-Object { $_.Id }";
  const result = spawnSync('powershell.exe', ['-NoProfile', '-Command', command], { encoding: 'utf8' });
  return String(result.stdout ?? '')
    .split(/\s+/)
    .filter((item) => /^\d+$/.test(item));
}

async function stopTarget(base, child, exePath) {
  try {
    await fetch(base + '/shutdown', { method: 'POST' });
  } catch {
    /* 已经退出 */
  }
  const exited = await Promise.race([
    new Promise((accept) => child.once('exit', () => accept(true))),
    sleep(8000).then(() => false),
  ]);
  if (!exited) {
    spawnSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { stdio: 'ignore' });
    await sleep(500);
  }
  // 父进程已退出但子进程成孤儿的情况：只清「可执行文件路径 = 本次副本」的那些
  for (const pid of residualPids(exePath)) {
    spawnSync('taskkill', ['/PID', pid, '/T', '/F'], { stdio: 'ignore' });
  }
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const port = Number(args.port ?? DEFAULT_PORT);
  const runId = String(args['run-id'] ?? Date.now().toString(36));
  const sourceLabel = String(args.source ?? 'legacy-electron-1.0.2-standalone');
  let base = String(args.base ?? 'http://127.0.0.1:' + port);
  let dataDir = args['data-dir'] ? String(args['data-dir']) : undefined;
  let dshHome = args['dsh-home'] ? String(args['dsh-home']) : '';
  let runDir = null;
  let exePath = null;
  let child;

  if (args['legacy-app']) {
    const sourceDir = resolve(String(args['legacy-app']));
    if (!existsSync(sourceDir)) throw new Error('找不到旧版应用目录：' + sourceDir);
    runDir = join(REPO_ROOT, '.scratch', 'legacy-app-' + runId);
    removeDirSafe(runDir, '上一次同 RunId 的副本');
    exePath = prepareLegacyCopy(sourceDir, runDir);
    const { dataRoot, petDir } = resetDataDir(dirname(exePath));
    base = 'http://127.0.0.1:' + port;
    dataDir = petDir;
    dshHome = dataRoot;
    console.log('[capture] run id：' + runId);
    console.log('[capture] 启动隔离副本：' + exePath);
    console.log('[capture] 数据根：' + dataRoot);
    console.log('[capture] 端口：' + port);
    child = spawn(exePath, ['--port', String(port)], {
      cwd: dirname(exePath),
      env: {
        ...process.env,
        DSH_PET_SKIP_MIGRATION: '1',
        DSH_PET_UPDATE_DELAY_MS: '600000',
      },
      stdio: 'ignore',
      detached: false,
    });
    const health = await waitHealth(base, 120000);
    console.log('[capture] 服务就绪：' + JSON.stringify(health));
  } else if (!dataDir) {
    console.warn('[capture] 没有 --data-dir：涉及数据目录的文件断言会被跳过（抓取仍会继续）');
  }

  try {
    const { differences } = await runCases({
      base,
      mode: 'record',
      dataDir,
      dshHome,
      fixtureDir: args.fixtures ? String(args.fixtures) : defaults.DEFAULT_FIXTURE_DIR,
      assetsConfig: args.assets ? String(args.assets) : defaults.DEFAULT_ASSETS_CONFIG,
      sourceLabel,
      verbose: args.verbose === true,
      readyTimeoutMs: args['ready-timeout'] ? Number(args['ready-timeout']) : 90000,
    });
    console.log('');
    console.log('[capture] 夹具目录：' + (args.fixtures ? String(args.fixtures) : 'tests/fixtures/golden'));
    if (differences !== 0) {
      console.error('[capture] 录制过程中有 ' + differences + ' 处断言不成立：夹具已写出，但断言口径需要修正');
      process.exitCode = Math.min(differences, 250);
    }
  } finally {
    if (child) {
      if (args['keep-running']) {
        console.log('[capture] --keep-running：服务仍在运行（pid ' + child.pid + '）');
      } else {
        await stopTarget(base, child, exePath);
      }
      const left = residualPids(exePath);
      console.log('[capture] 残留进程：' + (left.length === 0 ? '无' : left.join(', ')));
      if (!args['keep-running'] && !args['keep-artifacts']) {
        if (left.length === 0) {
          removeDirSafe(runDir, '运行结束');
        } else {
          console.warn('[capture] 仍有残留进程占着文件，保留运行目录：' + runDir);
        }
      }
    }
  }
}

main().catch((error) => {
  console.error('[capture] 失败：' + (error instanceof Error ? error.stack : String(error)));
  process.exitCode = 1;
});

