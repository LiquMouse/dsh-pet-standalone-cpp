/**
 * 契约夹具的归一化（M0）——**抓取与差分共用这一份实现**，避免"录制时归一化、比对时忘了"的漂移。
 *
 * 归一化只替换「每次运行都会变、但不承载语义」的字段，把它们换成固定占位符：
 *   counter / ts / configVersion / uptimeSec / 端口 / 版本号 / 绝对路径。
 * 结构与语义字段（8 档枚举、优先级、TTL 行为、错误码、HTTP 状态码、错误文案）**一律不动**。
 *
 * 每条规则的「为什么要归一化」写在 docs/contract-normalization.md，改这里必须同步改文档。
 */

/** 归一化占位符（同时是差分失败时要打印的"期望值"字面量） */
export const PLACEHOLDERS = {
  counter: '<counter>',
  ts: '<ts>',
  configVersion: '<configVersion>',
  uptimeSec: '<uptimeSec>',
  port: '<port>',
  version: '<version>',
  dshHome: '<dsh-home>',
  packageRoot: '<package-root>',
  absPath: '<abs-path>',
  urlPort: '<port>',
};

/** 键名 → 占位符：值类型对不上（不是数字/字符串）时不动，让差分暴露真实的形状变化 */
const KEY_RULES = new Map([
  ['counter', { placeholder: PLACEHOLDERS.counter, expect: 'number' }],
  ['ts', { placeholder: PLACEHOLDERS.ts, expect: 'number' }],
  ['configVersion', { placeholder: PLACEHOLDERS.configVersion, expect: 'string' }],
  ['uptimeSec', { placeholder: PLACEHOLDERS.uptimeSec, expect: 'number' }],
  ['port', { placeholder: PLACEHOLDERS.port, expect: 'number' }],
  ['version', { placeholder: PLACEHOLDERS.version, expect: 'string' }],
]);

/** 正则里要转义的字面量 */
function escapeRegExp(text) {
  return text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
}

/**
 * 建一个归一化器。
 * @param {{ dshHome?: string }} options dshHome = 本次运行的数据根（$DSH_HOME），用于把绝对路径压成占位符
 * @returns {{ normalize: (value: unknown) => { value: unknown, count: number, fields: Record<string, number> } }}
 */
export function createNormalizer(options = {}) {
  const dshHome = String(options.dshHome ?? '').replace(/[\\/]+$/, '');
  const homePattern = dshHome === '' ? null : new RegExp(escapeRegExp(dshHome).replace(/\\\\/g, '[\\\\/]'), 'gi');

  /** 一次 normalize 调用的统计（字段名 → 归一化次数） */
  let fields = {};

  const bump = (name) => {
    fields[name] = (fields[name] ?? 0) + 1;
  };

  /** 把 Windows 绝对路径压成占位符；返回 [新值, 是否命中] */
  const normalizePathString = (text) => {
    let out = text;
    let hit = false;
    if (homePattern) {
      const replaced = out.replace(homePattern, PLACEHOLDERS.dshHome);
      if (replaced !== out) {
        out = replaced;
        hit = true;
      }
    }
    // 包内默认配置：<任意前缀>\assets\config.jsonc（开发态/打包版/新 C++ 版的包根各不相同）
    const packageConfig = /[A-Za-z]:[\\/][^"',<>|\r\n]*?[\\/]assets[\\/]config\.jsonc/;
    if (packageConfig.test(out)) {
      out = out.replace(packageConfig, PLACEHOLDERS.packageRoot + '/assets/config.jsonc');
      hit = true;
    }
    // 其余盘符绝对路径（含用户名/临时目录）：整段压成 <abs-path>
    // （先用非全局副本探测，避免 /g 正则的 lastIndex 在 test 与 replace 之间串味）
    if (/[A-Za-z]:[\\/]/.test(out)) {
      out = out.replace(/[A-Za-z]:[\\/][^"',<>|\r\n]*/g, PLACEHOLDERS.absPath);
      hit = true;
    }
    // 已经压成占位符的路径统一用 / 分隔：Windows 反斜杠与 POSIX 正斜杠的差异不承载语义
    if (hit) out = out.replace(/\\/g, '/');
    return [out, hit];
  };

  /** 字符串值里的端口（127.0.0.1:7340 / localhost:7451）不承载语义 */
  const normalizeUrlPort = (text) => {
    const replaced = text.replace(/\b(127\.0\.0\.1|localhost|\[::1\]):\d{1,5}\b/g, (_m, host) => `${host}:${PLACEHOLDERS.urlPort}`);
    return [replaced, replaced !== text];
  };

  const normalizeString = (text) => {
    let out = text;
    let count = 0;
    const [pathOut, pathHit] = normalizePathString(out);
    if (pathHit) {
      out = pathOut;
      bump('path');
      count += 1;
    }
    const [urlOut, urlHit] = normalizeUrlPort(out);
    if (urlHit) {
      out = urlOut;
      bump('urlPort');
      count += 1;
    }
    return [out, count];
  };

  const walk = (value, key) => {
    if (Array.isArray(value)) return value.map((item) => walk(item, undefined));
    if (value && typeof value === 'object') {
      const out = {};
      for (const [k, v] of Object.entries(value)) out[k] = walk(v, k);
      return out;
    }
    // 键名规则优先于字符串规则：version / configVersion 也是字符串，一旦落到下面的字符串分支就漏掉了
    if (key !== undefined && KEY_RULES.has(key)) {
      const rule = KEY_RULES.get(key);
      // 类型对不上（例如 counter 变成字符串）时**不归一化**：那是形状变化，必须让差分报出来
      if (rule.expect === typeof value) {
        bump(key);
        return rule.placeholder;
      }
    }
    if (typeof value === 'string') {
      const [text, count] = normalizeString(value);
      return count > 0 ? text : value;
    }
    return value;
  };

  return {
    normalize(value) {
      fields = {};
      const out = walk(value, undefined);
      const count = Object.values(fields).reduce((sum, n) => sum + n, 0);
      return { value: out, count, fields };
    },
  };
}
