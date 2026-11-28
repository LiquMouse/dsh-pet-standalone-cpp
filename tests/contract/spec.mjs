/**
 * 契约用例清单（M0）——**抓取脚本与差分脚本共用这一份定义**。
 *
 * 一次用例 = 一串按顺序执行的请求（可夹带对隔离数据目录的文件读写），外加一组「归一化断言」。
 *  - 抓取（scripts/capture-golden.mjs）：对旧服务跑一遍，把每步响应归一化后写进 tests/fixtures/golden/；
 *  - 差分（scripts/contract-diff.ps1）：对被测 exe 重放同一串请求，归一化后与夹具比对，并再跑一遍断言。
 *
 * 用例顺序是契约的一部分：读用例在前（要求新起的服务还没有任何写入），写用例在后。
 * 每条用例开头都先清掉自己会用到的会话，避免上一条用例的残留通过优先级聚合影响本条（多会话语义见文档）。
 *
 * 步骤字段：
 *   label       步骤名（同一用例内唯一，也是夹具里的键）
 *   req         请求：{ method, path, json?, body?, headers?, noPrefix? }；path 是不含 /dsh-pet-ng-7340 的相对路径
 *   pick        只记录响应里的某几段（点号路径；字符串或数组），用于压低夹具体量
 *   as          'binary' = 素材响应记成 {contentType,size,sha256}，不记录字节
 *   skipRecord  准备步骤：照样执行，但不写进夹具、也不参与比对
 */

export const ROUTE_PREFIX = '/dsh-pet-ng-7340';

const enc = encodeURIComponent;

/** 素材/字体：必须是 assets/ 里真实存在的文件（按实际清单取，绝不虚构文件名） */
export const MATERIALS = {
  animation: '鲸娘-东张西望.webm',
  font: '上首软糖体.ttf',
  pic: 'notify-done.png',
  meme: '大烧货.png',
};

/** 可点播动画名：必须是 GET /config 里 main.animations 池里真的出现过的名字（播放端名字即文件名） */
export const ANIMATION_NAME = '鲸娘-东张西望';

/** 内置默认宠物（与 assets/config.jsonc 一致）：PUT /config 的合法最小请求体 */
export const DEFAULT_PET = {
  id: 'main',
  name: '像素鲸娘',
  size: 462,
  balanceEnabled: true,
  whisperEnabled: true,
  workStatusEnabled: true,
  fixedEnabled: false,
  display: 'both',
  position: { corner: 'top-right', marginX: 24, marginY: 100 },
};

/** 8 档状态顺序（= animations.events.workStatus 的索引；顺序本身是契约，不得归一化/重排） */
export const WORK_STATES = [
  'thinking',
  'working',
  'result',
  'waiting',
  'success',
  'error',
  'compacting',
  'subagent',
];

/** 旧客户端兼容会话 id（不传 sessionId 时宿主落到这个固定会话） */
export const EXTERNAL_SESSION = 'dsh-pet-ng-external';

/**
 * 全部用例会用到的会话 id。每条写用例开头都先清一遍：
 * 多会话展示按优先级取最高（waiting 100 压过一切），上一条用例残留的 waiting 会让本条永远看到 waiting。
 */
export const ALL_SESSIONS = [
  'dsh-pet-ng-external',
  'dsh-pet-ng-local',
  ...WORK_STATES.map((state) => 'sess-' + state),
  'prio-success',
  'prio-thinking',
  'prio-working',
  'prio-result',
  'prio-compacting',
  'prio-subagent',
  'prio-error',
  'prio-waiting',
  'prio-work-a',
  'prio-work-b',
  'ttl-short',
  'ttl-long',
  'clear-a',
  'clear-b',
];

/** 归一化后 /config/meta 的期望值形状（盘符与包根被压成占位符，只保留相对部分） */
export const META_SUFFIX = {
  user: '/dsh-pet-ng/main-config.jsonc',
  default: '/assets/config.jsonc',
  animations: '/dsh-pet-ng/main-animation',
  memes: '/dsh-pet-ng/memes',
};

// ---------- 小工具：把重复的请求写法收敛成一行 ----------

/** POST /work-status 一步 */
function workStatus(label, input) {
  return { label, req: { method: 'POST', path: '/work-status', json: input } };
}

/** 清空某个会话（准备步骤，不进夹具） */
function clearSession(sessionId) {
  return {
    label: 'clear:' + sessionId,
    skipRecord: true,
    req: { method: 'POST', path: '/work-status', json: { sessionId, state: null } },
  };
}

/** GET /state 一步（默认整段记录：/state 是唯一数据出口，形状本身就是契约） */
function readState(label) {
  return { label, req: { method: 'GET', path: '/state' } };
}

/** 读隔离数据目录里的用户配置（准备步骤，不进夹具；供断言用） */
function readUserConfig(label) {
  return { label, skipRecord: true, fs: { op: 'read', target: 'user-config' } };
}

/** 往隔离数据目录写用户配置（准备步骤，不进夹具） */
function writeUserConfig(label, content) {
  return { label, skipRecord: true, fs: { op: 'write', target: 'user-config', content } };
}

/** 清空全部已知会话（准备步骤；保证本条的展示只受本条写入影响） */
function clearAllSessions() {
  return ALL_SESSIONS.map(clearSession);
}

export const cases = [
  // ======================= 一、只读快照（必须在任何写入之前跑） =======================
  {
    id: 'health',
    title: 'GET /health 运维探活：字段形状固定（值归一化）',
    fixture: 'health.json',
    steps: [{ label: 'health', req: { method: 'GET', path: '/health', noPrefix: true } }],
    check(t, h) {
      const body = h.raw('health');
      h.deep(Object.keys(body).sort(), ['name', 'port', 'uptimeSec', 'version'], '/health 字段集合');
      h.eq(body.name, 'dsh-petNG', '/health name');
      h.eq(typeof body.port, 'number', '/health port 类型');
      h.eq(typeof body.uptimeSec, 'number', '/health uptimeSec 类型');
      h.eq(typeof body.version, 'string', '/health version 类型');
    },
  },
  {
    id: 'state-fresh',
    title: 'GET /state 新起服务：sections 形状、余额 credential-missing、轮询零副作用',
    fixture: 'state-fresh.json',
    steps: [readState('state'), readState('state-again')],
    check(t, h) {
      const first = h.raw('state');
      h.deep(Object.keys(first).sort(), ['configVersion', 'pets', 'sections'], '/state 顶层字段');
      h.deep(Object.keys(first.sections).sort(), ['balance', 'notify', 'workStatus'], '/state sections 字段');
      h.eq(first.sections.workStatus.counter, 0, '新起服务 workStatus.counter');
      h.eq(first.sections.workStatus.data, null, '新起服务 workStatus.data');
      h.eq(first.sections.notify.data, null, '新起服务 notify.data');
      h.deep(first.pets, {}, '新起服务 pets（还没有任何写入）');
      const balance = first.sections.balance.data;
      h.eq(balance.ok, false, '无凭证时余额 ok');
      h.eq(balance.reason, 'credential-missing', '无凭证时余额 reason');
      h.eq(typeof balance.provider, 'string', '无凭证时余额 provider 类型');
      h.eq(typeof balance.message, 'string', '无凭证时余额 message 类型');
      h.eq(typeof first.configVersion, 'string', 'configVersion 是字符串');
      // 零副作用：/state 会被前端每秒轮询，读一次不许让任何 counter 变化
      h.deep(h.raw('state-again'), first, '/state 连续两次读取必须完全一致（含 counter）');
    },
  },
  {
    id: 'config',
    title: 'GET /config 成品聚合：字段填满、8 档文案、动画池与默认宠物',
    fixture: 'config.json',
    steps: [{ label: 'config', req: { method: 'GET', path: '/config' } }],
    check(t, h) {
      const body = h.raw('config');
      h.deep(Object.keys(body), ['main'], '/config 条目集合（无 pet/ 文件宠物时只有 main）');
      const main = body.main;
      const expectedKeys = [
        'animationWeights',
        'animations',
        'chatImageEnabled',
        'chatImageLimit',
        'chatMemoryRounds',
        'chatModel',
        'confineToScreen',
        'eventsRefreshSec',
        'font',
        'memes',
        'pets',
        'physics',
        'sleepAfterSec',
        'whisperImageEnabled',
        'whisperModel',
        'whisperPrompt',
        'workStatusTexts',
      ];
      h.deep(Object.keys(main).sort(), expectedKeys, '/config main 字段集合（合并后必须填满）');
      h.deep(main.pets, [DEFAULT_PET], '/config main.pets 默认宠物');
      h.eq(main.animations.events.workStatus.length, 8, 'events.workStatus 必须是 8 档');
      h.eq(main.workStatusTexts.length, 8, 'workStatusTexts 必须是 8 档');
      h.eq(main.whisperModel.provider, '', 'whisperModel 默认为空（跟随本地服务）');
      h.eq(main.chatModel.provider, '', 'chatModel 默认为空（跟随本地服务）');
      h.deep(main.font, { family: 'candy', size: 21, followPet: true }, '默认字体');
      h.deep(Object.keys(main.physics).sort(), ['ceilingBounce', 'gravity', 'groundFriction', 'petCollision', 'restitution', 'throwPower'], 'physics 字段集合');
    },
  },
  {
    id: 'config-meta',
    title: 'GET /config/meta 路径：数据目录与包内默认配置（盘符归一化）',
    fixture: 'config-meta.json',
    steps: [{ label: 'meta', req: { method: 'GET', path: '/config/meta' } }],
    check(t, h) {
      const body = h.raw('meta');
      h.deep(Object.keys(body).sort(), ['animations', 'default', 'memes', 'user'], '/config/meta 字段集合');
      h.eq(typeof body.user, 'string', 'user 是字符串');
      h.ok(body.user.endsWith('/dsh-pet-ng/main-config.jsonc') || body.user.includes('main-config.jsonc'), 'user 指向 main-config.jsonc');
      h.ok(body.default.includes('assets') && body.default.includes('config.jsonc'), 'default 指向包内 assets/config.jsonc');
      h.ok(body.animations.includes('main-animation'), 'animations 指向 main-animation');
      h.ok(body.memes.includes('memes'), 'memes 指向 memes 目录');
    },
  },
  {
    id: 'models',
    title: 'GET /models 服务商与模型清单（无凭证时是静态目录）',
    fixture: 'models.json',
    steps: [{ label: 'models', req: { method: 'GET', path: '/models' } }],
    check(t, h) {
      const body = h.raw('models');
      h.deep(Object.keys(body), ['providers'], '/models 顶层字段');
      h.ok(Array.isArray(body.providers) && body.providers.length > 0, 'providers 非空');
      for (const provider of body.providers) {
        h.deep(Object.keys(provider).sort(), ['id', 'models', 'name'], 'provider 字段集合');
        h.eq(typeof provider.id, 'string', 'provider.id 是字符串');
        h.eq(typeof provider.name, 'string', 'provider.name 是字符串');
        h.ok(Array.isArray(provider.models), 'provider.models 是数组');
      }
      h.ok(body.providers.some((x) => x.id === 'deepseek-official'), '至少包含 deepseek-official');
    },
  },
  {
    id: 'chat-get',
    title: 'GET /chat?pet=main 最近记忆窗口（新数据目录为空）',
    fixture: 'chat-get.json',
    steps: [{ label: 'chat', req: { method: 'GET', path: '/chat?pet=main' } }],
    check(t, h) {
      const body = h.raw('chat');
      h.deep(body, { ok: true, messages: [], rounds: 5 }, 'GET /chat 空记忆窗口');
    },
  },
  // ======================= 二、素材路由（二进制只记 content-type / 长度 / 摘要） =======================
  {
    id: 'thumb-main',
    title: 'GET /thumb/main/<file> 主素材链返回包内 webm',
    fixture: 'thumb-main.json',
    steps: [
      {
        label: 'webm',
        as: 'binary',
        req: { method: 'GET', path: '/thumb/main/' + enc(MATERIALS.animation) },
      },
    ],
    check(t, h) {
      h.eq(t.webm.status, 200, '素材状态码');
      h.eq(t.webm.contentType, 'video/webm', '素材 content-type');
      h.eq(t.webm.cacheControl, 'public, max-age=3600', '素材缓存头');
      h.ok(h.raw('webm').size > 0, '素材长度大于 0');
    },
  },
  {
    id: 'font',
    title: 'GET /font/<file> 包内字体',
    fixture: 'font.json',
    steps: [{ label: 'font', as: 'binary', req: { method: 'GET', path: '/font/' + enc(MATERIALS.font) } }],
    check(t, h) {
      h.eq(t.font.status, 200, '字体状态码');
      h.eq(t.font.contentType, 'font/ttf', '字体 content-type');
      h.ok(h.raw('font').size > 0, '字体长度大于 0');
    },
  },
  {
    id: 'pic',
    title: 'GET /pic/<file> 通知图标',
    fixture: 'pic.json',
    steps: [{ label: 'pic', as: 'binary', req: { method: 'GET', path: '/pic/' + MATERIALS.pic } }],
    check(t, h) {
      h.eq(t.pic.status, 200, '图标状态码');
      h.eq(t.pic.contentType, 'image/png', '图标 content-type');
    },
  },
  {
    id: 'pic-memes',
    title: 'GET /pic/memes/<素材根>/<名>.png 与旧扁平形式等价',
    fixture: 'pic-memes.json',
    steps: [
      {
        label: 'scoped',
        as: 'binary',
        req: { method: 'GET', path: '/pic/memes/main/' + enc(MATERIALS.meme) },
      },
      { label: 'flat', as: 'binary', req: { method: 'GET', path: '/pic/memes/' + enc(MATERIALS.meme) } },
    ],
    check(t, h) {
      h.eq(t.scoped.status, 200, '带素材根的表情包状态码');
      h.eq(t.flat.status, 200, '旧扁平形式状态码');
      h.eq(h.raw('flat').sha256, h.raw('scoped').sha256, '两种形式取到同一份字节（素材根 main 的目录链）');
    },
  },
  {
    id: 'traversal',
    title: '素材路由防穿越：点点点 / 百分号编码 / 非法素材根 / 非法扩展名',
    fixture: 'traversal.json',
    steps: [
      { label: 'dots-webm', req: { method: 'GET', path: '/thumb/main/..%5C..%5Cpackage.json.webm' } },
      { label: 'dots-fwd', req: { method: 'GET', path: '/thumb/main/..%2F..%2Fpackage.json.webm' } },
      { label: 'bad-pet-id', req: { method: 'GET', path: '/thumb/..%5C..%5Cx/' + enc(MATERIALS.animation) } },
      { label: 'font-dots', req: { method: 'GET', path: '/font/..%5C..%5Cpackage.json' } },
      { label: 'pic-dots', req: { method: 'GET', path: '/pic/..%2F..%2Fpackage.json' } },
      { label: 'meme-bad-root', req: { method: 'GET', path: '/pic/memes/..%5C..%5Cx/a.png' } },
      { label: 'bad-ext', req: { method: 'GET', path: '/thumb/main/notify-done.png' } },
      { label: 'missing-webm', req: { method: 'GET', path: '/thumb/main/no-such-animation.webm' } },
      { label: 'missing-pet-file', req: { method: 'GET', path: '/thumb/main' } },
      { label: 'missing-font', req: { method: 'GET', path: '/font/no-such-font.ttf' } },
      { label: 'missing-meme', req: { method: 'GET', path: '/pic/memes/no-such-meme.png' } },
      { label: 'prefix-root', req: { method: 'GET', path: '' } },
    ],
    check(t, h) {
      const expect = {
        'dots-webm': [404, 'dsh-petNG: asset not found'],
        'dots-fwd': [404, 'dsh-petNG: asset not found'],
        'bad-pet-id': [400, 'dsh-petNG: invalid pet id'],
        'font-dots': [404, 'dsh-petNG: font not found'],
        'pic-dots': [404, 'dsh-petNG: pic not found'],
        'meme-bad-root': [400, 'dsh-petNG: invalid asset root'],
        'bad-ext': [400, 'dsh-petNG: unsupported animation format (expected .webm or .mov)'],
        'missing-webm': [404, 'dsh-petNG: asset not found'],
        'missing-pet-file': [400, 'dsh-petNG: expected /dsh-pet-ng-7340/thumb/<petId>/<file>'],
        'missing-font': [404, 'dsh-petNG: font not found'],
        'missing-meme': [404, 'dsh-petNG: pic not found'],
        'prefix-root': [400, 'dsh-petNG: expected /dsh-pet-ng-7340/thumb/<petId>/<file>'],
      };
      for (const [label, [status, text]] of Object.entries(expect)) {
        h.eq(t[label].status, status, label + ' 状态码');
        h.eq(t[label].body, text, label + ' 错误文案');
      }
    },
  },
  // ======================= 三、工作状态：8 档 / 优先级 / TTL / 旧客户端 / 定向清空 =======================
  {
    id: 'work-status-8',
    title: 'POST /work-status 8 档逐档写入：响应回显档位、/state 快照同一会话、counter 严格递增',
    fixture: 'work-status-8.json',
    // 逐档推进：每档先清空全部会话再写入这一档，展示的档位才只由本条决定（不会被上一档的优先级压住）
    steps: WORK_STATES.flatMap((state) => [
      ...clearAllSessions(),
      workStatus('post:' + state, {
        sessionId: 'sess-' + state,
        sessionName: '夹具-' + state,
        state,
        text: '任务-' + state,
        ttlSec: 600,
      }),
      readState('state:' + state),
    ]),
    check(t, h) {
      let previous = 0;
      for (const state of WORK_STATES) {
        const post = h.raw('post:' + state);
        h.deep(post, { ok: true, state }, state + ' 档写入响应');
        const leaf = h.raw('state:' + state).sections.workStatus;
        h.eq(leaf.data.state, state, state + ' 档展示状态');
        h.eq(leaf.data.task, '任务-' + state, state + ' 档任务文案');
        h.eq(leaf.data.sessionId, 'sess-' + state, state + ' 档会话 id');
        h.eq(leaf.data.sessionName, '夹具-' + state, state + ' 档会话名（与档位同源，不串会话）');
        h.eq(leaf.data.kind, 'external', state + ' 档来源分类');
        h.ok(leaf.counter > previous, state + ' 档 counter 必须严格递增');
        previous = leaf.counter;
      }
    },
  },
  {
    id: 'work-status-priority',
    title: '多会话聚合：waiting > error > compacting > subagent > working > thinking > result > success，同优先级取最新',
    fixture: 'work-status-priority.json',
    steps: [
      ...clearAllSessions(),
      workStatus('post:success', { sessionId: 'prio-success', sessionName: '成功', state: 'success', text: 'a', ttlSec: 600 }),
      workStatus('post:thinking', { sessionId: 'prio-thinking', sessionName: '思考', state: 'thinking', text: 'b', ttlSec: 600 }),
      workStatus('post:working', { sessionId: 'prio-working', sessionName: '干活', state: 'working', text: 'c', ttlSec: 600 }),
      workStatus('post:result', { sessionId: 'prio-result', sessionName: '收尾', state: 'result', text: 'd', ttlSec: 600 }),
      readState('state:working-wins'),
      workStatus('post:compacting', { sessionId: 'prio-compacting', sessionName: '压缩', state: 'compacting', text: 'e', ttlSec: 600 }),
      readState('state:compacting-wins'),
      workStatus('post:subagent', { sessionId: 'prio-subagent', sessionName: '分身', state: 'subagent', text: 'f', ttlSec: 600 }),
      readState('state:subagent-loses'),
      workStatus('post:error', { sessionId: 'prio-error', sessionName: '出错', state: 'error', text: 'g', ttlSec: 600 }),
      readState('state:error-wins'),
      clearSession('prio-error'),
      readState('state:after-error-clear'),
      workStatus('post:waiting', { sessionId: 'prio-waiting', sessionName: '等待', state: 'waiting', text: 'h', ttlSec: 600 }),
      readState('state:waiting-wins'),
      clearSession('prio-waiting'),
      readState('state:after-waiting-clear'),
      clearSession('prio-compacting'),
      readState('state:after-compacting-clear'),
      clearSession('prio-subagent'),
      readState('state:after-subagent-clear'),
      clearSession('prio-working'),
      readState('state:after-working-clear'),
      clearSession('prio-thinking'),
      readState('state:after-thinking-clear'),
      clearSession('prio-result'),
      readState('state:idle'),
      { label: 'sleep-before-a', sleepMs: 40 },
      workStatus('post:work-a', { sessionId: 'prio-work-a', sessionName: 'A', state: 'working', text: 'A 在干活', ttlSec: 600 }),
      { label: 'sleep-before-b', sleepMs: 40 },
      workStatus('post:work-b', { sessionId: 'prio-work-b', sessionName: 'B', state: 'working', text: 'B 在干活', ttlSec: 600 }),
      readState('state:newest-wins'),
      clearSession('prio-work-b'),
      readState('state:after-newest-clear'),
      clearSession('prio-work-a'),
    ],
    check(t, h) {
      const shown = (label) => h.raw(label).sections.workStatus.data;
      h.eq(shown('state:working-wins').state, 'working', 'working(60) 压过 thinking(50)/result(40)/success(30)');
      h.eq(shown('state:compacting-wins').state, 'compacting', 'compacting(80) 压过 working');
      h.eq(shown('state:subagent-loses').state, 'compacting', 'subagent(70) 压不过 compacting(80)');
      h.eq(shown('state:error-wins').state, 'error', 'error(90) 压过 compacting');
      h.eq(shown('state:after-error-clear').state, 'compacting', '清掉 error 后回到 compacting');
      h.eq(shown('state:waiting-wins').state, 'waiting', 'waiting(100) 优先级最高');
      h.eq(shown('state:after-waiting-clear').state, 'compacting', '清掉 waiting 后回到 compacting');
      h.eq(shown('state:after-compacting-clear').state, 'subagent', '清掉 compacting 后回到 subagent');
      h.eq(shown('state:after-subagent-clear').state, 'working', '清掉 subagent 后回到 working');
      h.eq(shown('state:after-working-clear').state, 'thinking', '清掉 working 后回到 thinking');
      h.eq(shown('state:after-thinking-clear').state, 'result', '清掉 thinking 后回到 result');
      h.eq(shown('state:idle').state, null, '会话全清后回到空闲（state=null）');
      h.eq(shown('state:newest-wins').sessionId, 'prio-work-b', '同优先级取最新写入的会话');
      h.eq(shown('state:after-newest-clear').sessionId, 'prio-work-a', '清掉最新后回落到同档位的另一会话');
    },
  },
  {
    id: 'work-status-ttl',
    title: 'TTL 按会话独立计时：到期只清掉对应会话，其他会话接管展示',
    fixture: 'work-status-ttl.json',
    steps: [
      ...clearAllSessions(),
      workStatus('post:short', { sessionId: 'ttl-short', sessionName: '短', state: 'waiting', text: '短 TTL', ttlSec: 1 }),
      workStatus('post:long', { sessionId: 'ttl-long', sessionName: '长', state: 'working', text: '长 TTL', ttlSec: 600 }),
      readState('state:before'),
      // TTL 到期是异步的：断言「5 秒内收敛到长 TTL 会话」，而不是赌一个固定 sleep
      {
        label: 'state:after',
        waitUntil: {
          pick: 'sections.workStatus',
          predicate: (leaf) => leaf.data !== null && leaf.data.sessionId === 'ttl-long',
          timeoutMs: 15000,
        },
      },
      clearSession('ttl-long'),
    ],
    check(t, h) {
      const before = h.raw('state:before').sections.workStatus;
      const after = h.raw('state:after').sections.workStatus;
      h.eq(before.data.state, 'waiting', 'TTL 到期前 waiting 档展示');
      h.eq(before.data.sessionId, 'ttl-short', 'TTL 到期前展示短 TTL 会话');
      h.eq(after.data.state, 'working', 'TTL 到期后回落到长 TTL 会话');
      h.eq(after.data.sessionId, 'ttl-long', 'TTL 到期只清对应会话');
      h.eq(after.data.task, '长 TTL', '长 TTL 会话的任务文案保持');
      h.ok(after.counter > before.counter, 'TTL 清理也要推进 counter');
    },
  },
  {
    id: 'work-status-legacy',
    title: '旧客户端兼容：不传 sessionId 落到 dsh-pet-ng-external，state=null 只清它',
    fixture: 'work-status-legacy.json',
    steps: [
      ...clearAllSessions(),
      workStatus('post:legacy', { state: 'working', text: '旧客户端', ttlSec: 600 }),
      readState('state:shown'),
      workStatus('post:legacy-clear', { state: null }),
      readState('state:cleared'),
    ],
    check(t, h) {
      const shown = h.raw('state:shown').sections.workStatus.data;
      h.eq(shown.state, 'working', '旧客户端写入后展示 working');
      h.eq(shown.sessionId, EXTERNAL_SESSION, '不传 sessionId 时落到固定兼容会话');
      h.eq(shown.task, '旧客户端', '旧客户端文案');
      h.eq(h.raw('state:cleared').sections.workStatus.data.state, null, '旧客户端 state=null 清空全局外部会话');
    },
  },
  {
    id: 'work-status-clear',
    title: 'state=null 只清指定会话：另一个会话的档位与文案必须原样保留',
    fixture: 'work-status-clear.json',
    steps: [
      ...clearAllSessions(),
      workStatus('post:a', { sessionId: 'clear-a', sessionName: '甲', state: 'waiting', text: '甲在等确认', ttlSec: 600 }),
      workStatus('post:b', { sessionId: 'clear-b', sessionName: '乙', state: 'working', text: '乙在干活', ttlSec: 600 }),
      readState('state:both'),
      workStatus('post:clear-b', { sessionId: 'clear-b', state: null }),
      readState('state:after-b'),
      workStatus('post:clear-a', { sessionId: 'clear-a', state: null }),
      readState('state:after-a'),
    ],
    check(t, h) {
      const both = h.raw('state:both').sections.workStatus.data;
      const afterB = h.raw('state:after-b').sections.workStatus.data;
      h.eq(both.sessionId, 'clear-a', '高优先级会话优先展示');
      h.eq(afterB.sessionId, 'clear-a', '清掉低优先级会话不影响展示的会话');
      h.eq(afterB.task, '甲在等确认', '清掉另一个会话后任务文案仍然是本会话的');
      h.eq(h.raw('state:after-a').sections.workStatus.data.state, null, '清掉最后一个会话后回到空闲');
    },
  },
  // ======================= 四、动作端点（只回 {ok}，数据从 /state 读） =======================
  {
    id: 'broadcast',
    title: 'POST /broadcast 第三方投喂：写进 pets.<id>.say、空文本/未知宠物/坏 JSON 的失败口径',
    fixture: 'broadcast.json',
    steps: [
      ...clearAllSessions(),
      { label: 'post', req: { method: 'POST', path: '/broadcast?pet=main', json: { text: '夹具巡检完毕' } } },
      { label: 'state', req: { method: 'GET', path: '/state' } },
      { label: 'empty', req: { method: 'POST', path: '/broadcast?pet=main', json: { text: '   ' } } },
      { label: 'unknown-pet', req: { method: 'POST', path: '/broadcast?pet=nope', json: { text: '喂' } } },
      { label: 'bad-json', req: { method: 'POST', path: '/broadcast?pet=main', body: '{oops' } },
      { label: 'state-after', req: { method: 'GET', path: '/state' } },
    ],
    check(t, h) {
      h.deep(h.raw('post'), { ok: true }, '正常投喂响应');
      const say = h.raw('state').pets.main.say;
      h.eq(say.data.text, '夹具巡检完毕', '/state 里读到同一句话');
      h.ok(say.counter > 0, '投喂要推进 counter');
      h.deep(h.raw('empty'), { ok: false, reason: 'bad-request', message: 'text 为空' }, '空文本失败口径');
      h.eq(h.raw('unknown-pet').ok, false, '未知宠物 ok=false');
      h.eq(h.raw('unknown-pet').reason, 'unknown-pet', '未知宠物 reason');
      h.eq(t['bad-json'].status, 400, '坏 JSON 状态码');
      h.deep(h.raw('bad-json'), { error: 'invalid JSON body' }, '坏 JSON 错误体');
      h.deep(h.raw('state-after').pets.main.say, say, '失败请求不改写气泡');
    },
  },
  {
    id: 'anim',
    title: 'POST /anim 点播动画：名字必须在该宠物动画池内',
    fixture: 'anim.json',
    steps: [
      ...clearAllSessions(),
      { label: 'post', req: { method: 'POST', path: '/anim?pet=main', json: { name: ANIMATION_NAME } } },
      { label: 'state', req: { method: 'GET', path: '/state' } },
      { label: 'empty-name', req: { method: 'POST', path: '/anim?pet=main', json: { name: '   ' } } },
      { label: 'unknown-anim', req: { method: 'POST', path: '/anim?pet=main', json: { name: '不存在的动画' } } },
      { label: 'unknown-pet', req: { method: 'POST', path: '/anim?pet=nope', json: { name: ANIMATION_NAME } } },
    ],
    check(t, h) {
      h.deep(h.raw('post'), { ok: true }, '点播动画响应');
      h.deep(h.raw('state').pets.main.anim.data, { name: ANIMATION_NAME }, '/state 里读到同一个动画名');
      h.deep(h.raw('empty-name'), { ok: false, reason: 'bad-request', message: 'name 为空' }, '空名字失败口径');
      h.eq(h.raw('unknown-anim').reason, 'unknown-animation', '池外动画 reason');
      h.eq(h.raw('unknown-anim').ok, false, '池外动画 ok=false');
      h.eq(h.raw('unknown-pet').reason, 'unknown-pet', '未知宠物 reason');
    },
  },
  {
    id: 'whisper',
    title: 'POST /whisper 无凭证时静默失败：不改写已有气泡',
    fixture: 'whisper.json',
    steps: [
      ...clearAllSessions(),
      { label: 'post', req: { method: 'POST', path: '/whisper?pet=main' } },
      { label: 'state', req: { method: 'GET', path: '/state' } },
    ],
    check(t, h) {
      h.deep(h.raw('post'), { ok: false, reason: 'generate-error' }, '无凭证碎碎念失败口径');
      h.eq(h.raw('state').pets.main.say.data.text, '夹具巡检完毕', '碎碎念失败不写 S（保留上一条气泡）');
    },
  },
  {
    id: 'chat-post',
    title: 'POST /chat 对话：空消息/无凭证的失败口径，失败不写记忆、通知帧形状',
    fixture: 'chat-post.json',
    steps: [
      ...clearAllSessions(),
      { label: 'empty', req: { method: 'POST', path: '/chat?pet=main', json: { text: '   ' } } },
      { label: 'no-key', req: { method: 'POST', path: '/chat?pet=main', json: { text: '你好' } } },
      { label: 'state', req: { method: 'GET', path: '/state' } },
      { label: 'memory', req: { method: 'GET', path: '/chat?pet=main' } },
    ],
    check(t, h) {
      h.deep(h.raw('empty'), { ok: false, reason: 'bad-request', message: '消息为空' }, '空消息失败口径');
      const noKey = h.raw('no-key');
      h.eq(noKey.ok, false, '无凭证对话 ok=false');
      h.eq(noKey.reason, 'generate-error', '无凭证对话 reason');
      h.ok(String(noKey.message).includes('API Key'), '无凭证对话 message 要点明缺 Key');
      const notify = h.raw('state').sections.notify.data;
      h.ok(notify && typeof notify === 'object', '失败对话也要产生通知帧');
      h.eq(notify.type, 'session/event', '通知帧来源类型');
      h.eq(notify.event.type, 'turn/end', '通知帧是回合结束');
      h.deep(h.raw('memory').messages, [], '生成失败不写记忆');
    },
  },
  {
    id: 'balance',
    title: 'POST /balance 手动刷新：返回 {ok}，余额落在 /state 且带 manual 标记',
    fixture: 'balance.json',
    steps: [
      ...clearAllSessions(),
      { label: 'post', req: { method: 'POST', path: '/balance' } },
      { label: 'state', req: { method: 'GET', path: '/state' } },
    ],
    check(t, h) {
      h.deep(h.raw('post'), { ok: true }, '刷新动作响应');
      const balance = h.raw('state').sections.balance.data;
      h.eq(balance.ok, false, '无凭证余额 ok=false');
      h.eq(balance.reason, 'credential-missing', '无凭证余额 reason');
      h.eq(balance.manual, true, '手动刷新带 manual 标记');
    },
  },
  {
    id: 'reload',
    title: 'POST /reload 重载桌面（响应不等桌面重建，立刻返回 reloading）',
    fixture: 'reload.json',
    steps: [{ label: 'post', req: { method: 'POST', path: '/reload' } }],
    check(t, h) {
      h.deep(h.raw('post'), { reloading: true }, '重载响应');
    },
  },
  // ======================= 五、配置写入（白名单 / 透传 / 409 预检 / 恢复默认） =======================
  {
    id: 'config-put',
    title: 'PUT /config 保存用户层：白名单重建、响应体是成品聚合',
    fixture: 'config-put.json',
    steps: [
      readUserConfig('before'),
      { label: 'put', req: { method: 'PUT', path: '/config', json: { pets: [DEFAULT_PET] } } },
      readUserConfig('after'),
    ],
    check(t, h) {
      h.eq(h.fs('before').exists, false, '首次保存前用户配置不存在');
      const put = h.raw('put');
      h.deep(put.main.pets, [DEFAULT_PET], 'PUT 响应是保存后的成品聚合');
      const after = h.fs('after');
      h.eq(after.exists, true, 'PUT 之后用户配置落盘');
      h.ok(after.json && Array.isArray(after.json.pets), '落盘文件是 pets 结构');
      h.deep(Object.keys(after.json).sort(), ['pets'], '白名单：只写请求体里出现过的顶层字段');
      h.deep(after.json.pets, [DEFAULT_PET], '落盘的宠物条目与请求一致（display 等字段归一化写入）');
    },
  },
  {
    id: 'config-put-passthrough',
    title: 'PUT /config 透传保留：非白名单字段以磁盘既有值为准（请求体同名值被忽略）',
    fixture: 'config-put-passthrough.json',
    steps: [
      writeUserConfig('seed', {
        whisperPrompt: '夹具人设（勿改）',
        physics: {
          gravity: 1800,
          restitution: 0.5,
          groundFriction: 0.8,
          ceilingBounce: true,
          throwPower: 1.5,
          petCollision: false,
        },
        pets: [DEFAULT_PET],
      }),
      {
        label: 'put',
        pick: ['main.whisperPrompt', 'main.physics', 'main.chatMemoryRounds', 'main.pets'],
        req: {
          method: 'PUT',
          path: '/config',
          json: { pets: [DEFAULT_PET], whisperPrompt: '请求体里的人设应被忽略' },
        },
      },
      readUserConfig('after'),
    ],
    check(t, h) {
      const put = h.raw('put');
      h.eq(put['main.whisperPrompt'], '夹具人设（勿改）', '非白名单字段以磁盘既有值为准');
      h.deep(put['main.physics'].gravity, 1800, '磁盘既有的 physics 被保留');
      h.eq(put['main.chatMemoryRounds'], 5, '请求体没传的字段走透传/默认，不会凭空改写');
      const after = h.fs('after');
      h.eq(after.json.whisperPrompt, '夹具人设（勿改）', '落盘文件保留了用户手写的人设');
      h.deep(after.json.physics, put['main.physics'], '落盘的 physics 与响应一致');
    },
  },
  {
    id: 'config-409',
    title: 'PUT /config 损坏预检：用户层解析不了时 409（force=1 才重建）',
    fixture: 'config-409.json',
    steps: [
      // 前置的一致性检查：宿主报的 user 路径必须就是我们写坏的那个文件（否则 409 根本不会触发，且原因在别处）
      { label: 'meta', skipRecord: true, req: { method: 'GET', path: '/config/meta' } },
      writeUserConfig('corrupt', '{ "pets": [ 这一行不是合法 JSONC'),
      readUserConfig('corrupt-readback'),
      { label: 'blocked', req: { method: 'PUT', path: '/config', json: { pets: [DEFAULT_PET] } } },
      { label: 'forced', req: { method: 'PUT', path: '/config?force=1', json: { pets: [DEFAULT_PET] } } },
      readUserConfig('after'),
    ],
    check(t, h) {
      const reported = String(h.raw('meta').user).split(String.fromCharCode(92)).join('/').toLowerCase();
      h.ok(
        reported.endsWith('/dsh-pet-ng/main-config.jsonc'),
        '宿主报告的 user 配置路径应以 /dsh-pet-ng/main-config.jsonc 结尾（实际 ' + reported + '）',
      );
      if (h.dataDir) {
        const expected = (h.dataDir + '/main-config.jsonc').split(String.fromCharCode(92)).join('/').toLowerCase();
        h.eq(reported, expected, '宿主读取的用户配置必须就是本用例写坏的那一份（数据目录对不上时 409 不会触发）');
      }
      const readback = h.fs('corrupt-readback');
      h.eq(readback.exists, true, '准备步骤：损坏的用户配置必须已落盘（否则 409 分支根本不会触发）');
      h.eq(readback.json, undefined, '准备步骤：损坏的用户配置必须解析不了');
      const blocked = h.raw('blocked');
      h.eq(blocked.error, 'user config is unparsable', '409 错误码文案');
      h.eq(blocked.needConfirm, true, '409 要求确认');
      h.ok(String(blocked.userFile).includes('main-config.jsonc'), '409 指出损坏的用户文件');
      h.deep(h.raw('forced').main.pets, [DEFAULT_PET], 'force=1 后白名单重建');
      h.eq(h.fs('after').exists, true, 'force=1 之后用户配置可解析');
    },
  },
  {
    id: 'config-post',
    title: 'POST /config 同步内置默认：用户层整份写成包内 config.jsonc 原文',
    fixture: 'config-post.json',
    steps: [
      { label: 'sync', req: { method: 'POST', path: '/config' }, pick: ['main.pets', 'main.whisperPrompt', 'main.chatMemoryRounds'] },
      { label: 'get', req: { method: 'GET', path: '/config' }, pick: ['main.pets', 'main.whisperPrompt', 'main.chatMemoryRounds'] },
      readUserConfig('after'),
    ],
    check(t, h) {
      const sync = h.raw('sync');
      h.deep(sync['main.pets'], [DEFAULT_PET], '同步后恢复内置默认宠物');
      h.eq(sync['main.chatMemoryRounds'], 5, '同步后对话记忆轮数回默认');
      h.deep(h.raw('get'), sync, '同步响应与随后 GET /config 一致');
      const after = h.fs('after');
      h.eq(after.exists, true, '同步把默认配置落盘');
      const normalize = (text) => String(text).replace(/\r\n/g, '\n');
      h.eq(normalize(after.text), normalize(h.assetsConfigText), '落盘内容是包内 config.jsonc 原文（含注释）');
    },
  },
  {
    id: 'pet-display',
    title: 'POST /pet-display 单只宠物显示位置：400/404 分支与成品聚合',
    fixture: 'pet-display.json',
    steps: [
      { label: 'missing-id', req: { method: 'POST', path: '/pet-display', json: {} } },
      { label: 'bad-display', req: { method: 'POST', path: '/pet-display', json: { id: 'main', display: 'bogus' } } },
      { label: 'unknown-pet', req: { method: 'POST', path: '/pet-display', json: { id: 'nope', display: 'none' } } },
      {
        label: 'none',
        pick: 'main.pets',
        req: { method: 'POST', path: '/pet-display', json: { id: 'main', display: 'none' } },
      },
      {
        label: 'both',
        pick: 'main.pets',
        req: { method: 'POST', path: '/pet-display', json: { id: 'main', display: 'both' } },
      },
      { label: 'bad-json', req: { method: 'POST', path: '/pet-display', body: '{oops' } },
    ],
    check(t, h) {
      h.deep(h.raw('missing-id'), { error: 'missing pet id' }, '缺 id 的错误体');
      h.deep(h.raw('bad-display'), { error: 'invalid display: bogus' }, '非法 display 的错误体');
      h.deep(h.raw('unknown-pet'), { error: 'pet not found: nope' }, '未知宠物 404 错误体');
      h.eq(t['unknown-pet'].status, 404, '未知宠物状态码');
      h.eq(t['missing-id'].status, 400, '缺 id 状态码');
      h.eq(h.raw('none')[0].display, 'none', 'display=none 写回成品聚合');
      h.eq(h.raw('both')[0].display, 'both', 'display=both 写回成品聚合');
      h.eq(t['bad-json'].status, 400, '坏 JSON 状态码');
    },
  },
];

