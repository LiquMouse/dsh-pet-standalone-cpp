# 契约夹具与归一化说明（M0）

本文件解释 golden 夹具**从哪来**、**哪些字段被归一化以及为什么**、**怎么重录**、**怎么新增用例**。
夹具本身在 `tests/fixtures/golden/`，是后续所有实现（M2 起）唯一的对照期望值；夹具只读，只能由抓取脚本重录。

## 1. 组成与数据流

| 文件 | 作用 |
| --- | --- |
| `tests/contract/spec.mjs` | **唯一用例清单**：每一步请求、要记录的字段、以及「归一化断言」。抓取与差分都读它，所以两边永远不会漂移。 |
| `tests/contract/normalize.mjs` | 唯一的归一化实现（抓取与差分共用）。 |
| `tests/contract/run-cases.mjs` | 执行器：`--mode record` 录制夹具 / `--mode diff` 比对夹具，并跑断言。 |
| `scripts/capture-golden.mjs` | 录制入口：启动隔离的旧服务 → 跑 record → 打印每个夹具的归一化字段数 → 停机。 |
| `scripts/contract-diff.ps1` | 差分入口：启动被测程序（隔离 `DSH_HOME` + 固定端口）→ 等 `/health` → 跑 diff → 以差异数退出。 |
| `tests/fixtures/golden/*.json` | 归一化后的期望响应（27 个文件，一个用例一个文件）。文件名 = 用例 id + `.json`；`/state` 首轮快照的用例 id 是 `state-fresh`，所以文件是 `state-fresh.json`（EXECPLAN 里旧写法 `state.json` 指的正是它）。 |

数据流：

```
spec.mjs ──┬─> capture-golden.mjs ─> 旧服务（真实进程）──> normalize ─> fixtures/golden/*.json
           └─> contract-diff.ps1 ─> 被测 exe（隔离数据目录）──> normalize ─> 与夹具比对 + 断言
```

## 2. 抓取来源：真实运行的服务（不手写响应体）

**来源**：旧版打包应用 `D:/dsh-pet-standalone/dist/dsh-pet-ng-app/dsh-petNG.exe`（Electron，版本 1.0.2）。
它是真正的对外服务进程：同一个 `src/api/host.ts` + `src/api/router.ts` 实现、同一个 `src/main/server.ts`（Host/Origin 校验、`/health`、`/shutdown`），没有任何测试桩。

**隔离手法**（`scripts/capture-golden.mjs --legacy-app ...` 自动完成）：

1. 用 robocopy 把打包版整目录复制到 **本次运行独有的** `.scratch/legacy-app-<RunId>/`（默认 RunId = 时间戳），**排除 `data/`**——旧仓库只读，且绝不能写它的 `data/`；每次一个全新目录，上一轮残留进程占着文件也不会影响本次；
2. 清空副本的 `data/`，只落一个 `.initialized` 标记（避免首启弹设置窗、避免去接管真实用户数据）；
3. 固定端口 `--port 7451`；
4. 环境变量 `DSH_PET_SKIP_MIGRATION=1`（不接管任何真实旧数据）、`DSH_PET_UPDATE_DELAY_MS=600000`（不联网查更新）；
5. 录完 `POST /shutdown` 停机；10 秒内没退就 `taskkill /PID <pid> /T /F` 连子进程树一起杀，再按「可执行文件路径 = 本次副本」兜底清孤儿；
6. 结束前打印 `残留进程：无 / <pid 列表>`；只有确实没有残留时才删掉本次运行目录（删不掉只告警，不中断）。

> **为什么不能用 `DSH_HOME` 隔离旧版**：旧版 `src/main/index.ts` 在启动最早期就把 `process.env.DSH_HOME` 覆盖成 `<exe 目录>/data`，环境变量对它无效。
> 所以只能把 exe 放进一个隔离目录再启动——这正是上面的复制步骤存在的原因。新 C++ 版按契约认 `DSH_HOME`，差分脚本对 `-Exe` 就是直接把 `DSH_HOME` 指向 `.scratch/contract-diff/run-*`。

**原始命令**（Windows node，工作目录 = 仓库根）：

```bat
"C:/Program Files/nodejs/node.exe" scripts/capture-golden.mjs --legacy-app D:/dsh-pet-standalone/dist/dsh-pet-ng-app
```

也可以抓一个已经起好的服务（自己用别的脚本起）：

```bat
"C:/Program Files/nodejs/node.exe" scripts/capture-golden.mjs --base http://127.0.0.1:7451 --data-dir <数据根>/dsh-pet-ng --dsh-home <数据根>
```

这种情况下服务必须是**新起且空闲**的：`run-cases` 的就绪检查要求 `sections.balance.data != null`、`sections.workStatus.data == null`、`pets == {}`，否则直接报错退出——
只读快照类用例必须录在「还没有任何写入」的服务上，否则夹具会录进上一条用例的残留。

**退化方案（本轮未使用）**：如果打包版不可用，可以改为在 Node 里用旧仓库 `src/` 的同一份 `apply()` + `handlePetRoute` 起一个无 Electron 的服务，再按上面的 `--base` 方式抓取。
若真的走到这一步，**必须**在这里补上：来源（commit/版本）、启动命令、与打包版的差异说明。禁止为了省事手写响应体。

## 3. 归一化字段表

归一化只做一件事：把**每次运行都会变、但不承载协议语义**的值换成固定占位符，让「旧版 vs 新版」的比对聚焦在结构与语义上。
实现见 `tests/contract/normalize.mjs`，占位符常量见其 `PLACEHOLDERS`。

### 3.1 逐字段说明

| 字段 / 模式 | 归一化为 | 为什么要归一化 | 影响语义？ |
| --- | --- | --- | --- |
| `*.counter`（/state 的每个叶子） | `<counter>` | 取值是 `Date.now()` 且要求严格递增，天生每次运行不同；它承载的是「变了就重渲染」的相对语义，不是绝对值 | 否。**严格递增**与「读 /state 零副作用」由用例断言单独钉住（`state-fresh` / `work-status-8` / `work-status-ttl`） |
| `configVersion`（/state 顶层） | `<configVersion>` | 是「所有参与合并的配置文件的 mtime 最大值」，随录制时刻与目录内容变化 | 否。它的真实语义（配置一变就变）由 `config-put` / `config-post` 用例覆盖 |
| `sections.workStatus.data.ts` | `<ts>` | 展示快照最后一次变化的时间戳，`Date.now()` | 否。变化条件（state/task/session/kind 任一变化才更新）由多会话用例覆盖 |
| `/health.uptimeSec` | `<uptimeSec>` | 进程已运行秒数 | 否。字段存在且是数字由断言覆盖 |
| `/health.port` | `<port>` | 端口从 7340 起顺延、也可用 `--port` 指定；夹具不该绑定某台机器上恰好空的端口 | 否。「只在 127.0.0.1 上、按请求端口监听」由 `-Exe`/`-Self` 启动流程与 `/health` 可达性覆盖 |
| `/health.version` | `<version>` | 包版本号随发布变化 | 否。「版本是字符串」由断言覆盖 |
| 绝对路径（`/config/meta` 的 `user`/`default`/`animations`/`memes`，409 的 `userFile`） | `<dsh-home>` / `<package-root>` / `<abs-path>` | 安装位置、`DSH_HOME`、用户名、临时目录因人因机而异；夹具里出现真实用户目录既不安全也不可比 | 否。**相对结构与目录名**（`/dsh-pet-ng/main-config.jsonc`、`/assets/config.jsonc`、`main-animation`、`memes`）原样保留，由断言检查 |
| 路径分隔符（Windows 反斜杠 / 正斜杠） | 统一成 `/` | 旧版是 Node（`path.join` 出反斜杠），新版是 C++（可能用正斜杠）；分隔符不承载协议语义 | 否 |
| 字符串里的 `127.0.0.1:<port>` | `127.0.0.1:<port>` | 同端口理由（错误文案里可能出现） | 否 |
| 素材响应体（`/thumb`、`/font`、`/pic`） | 记成 `{size, sha256}` | 夹具是文本 JSON，不该塞二进制；`size + sha256` 比「随便记个长度」更严格——换了文件立刻红 | 否。`content-type` / `cache-control` / 状态码仍逐字节比对 |

### 3.2 随机抽取类字段（为什么夹具里看不到随机值）

| 随机源 | 发生在哪 | 处理方式 |
| --- | --- | --- |
| `workStatusTexts` 每档随机抽一句 | **客户端渲染层**（`src/desktop/events.js`），HTTP 响应里只有 `task`（调用方给的 text）与档位 | 夹具不涉及；`/config` 夹具固定了 8 档文案池本身（`workStatusTexts.length == 8` 由断言钉住） |
| 碎碎念随机动画（`events.whisper` 池） | 生成成功后才发生，且动画名写进 `/state.pets.<id>.anim` | 隔离环境没有凭证 → 生成必然失败且**不写 S**（`whisper` 用例断言这一点），因此不会出现随机动画 |
| memes 随机配图（碎碎念） / 模型选图（对话） | 同上是生成路径 | 同上：无凭证时不发生；`/config` 夹具固定了 memes 名称→描述映射与 `chatImageLimit` |

结论：**没有凭证**的隔离数据目录里，HTTP 契约面是确定性的。一旦将来要覆盖「有凭证」的生成路径，必须引入一个本地 mock 服务商，并把 mock 端点写进本文件——不能靠归一化把随机值抹掉。

### 3.3 刻意**不**归一化的东西

- HTTP 状态码、`content-type`、`cache-control`（`/state`、`/config` 是 `no-cache, no-store`；素材是 `public, max-age=3600`）；
- JSON 结构与键集合（多一个/少一个键就是差异）；
- 8 档枚举顺序 `thinking/working/result/waiting/success/error/compacting/subagent`；
- 多会话优先级（waiting 100 > error 90 > compacting 80 > subagent 70 > working 60 > thinking 50 > result 40 > success 30）；
- `task` / `sessionId` / `sessionName` / `kind` 的取值；
- 错误码与错误文案（`{ok:false,reason:...}`、`{error:...}`、纯文本错误、`invalid JSON body` 等）；
- `main.whisperPrompt` / `physics` / `animations` / `memes` / `workStatusTexts` 等配置内容；
- `models` 的服务商与模型清单、`balance` 的 `{ok,provider,reason,message}` 形状。

## 4. 用例清单（27 条）

「12 条契约路径」的覆盖：`/state`、`/config`、`/config/meta`、`/models`、`/chat`(GET/POST)、`/thumb`、`/font`、`/pic`、`/whisper`、`/broadcast`、`/anim`、`/work-status`、`/balance`、`/reload`、`PUT /config`、`POST /config`、`POST /pet-display`，外加运维端点 `/health`。

| # | 用例 id | 请求 | 断言要点 |
| --- | --- | --- | --- |
| 1 | `health` | `GET /health` | 只有 `{name,version,port,uptimeSec}` 四个键、类型正确、`name == dsh-petNG` |
| 2 | `state-fresh` | `GET /state` ×2 | sections 三键、`workStatus/notify` 为 null、`pets == {}`、余额 `credential-missing` 形状、**两次读取完全一致（零副作用）** |
| 3 | `config` | `GET /config` | 条目集合 `{main}`、main 的 17 个字段填满、默认宠物、`events.workStatus.length == 8`、`workStatusTexts.length == 8`、模型留空 |
| 4 | `config-meta` | `GET /config/meta` | 四个路径键、指向 `main-config.jsonc` / `assets/config.jsonc` / `main-animation` / `memes` |
| 5 | `models` | `GET /models` | `providers` 非空、每项 `{id,name,models}`、含 `deepseek-official` |
| 6 | `chat-get` | `GET /chat?pet=main` | `{ok:true,messages:[],rounds:5}` |
| 7 | `thumb-main` | `GET /thumb/main/<真实 webm>` | 200 / `video/webm` / 缓存头 / 非空 + sha256 |
| 8 | `font` | `GET /font/<真实 ttf>` | 200 / `font/ttf` + sha256 |
| 9 | `pic` | `GET /pic/notify-done.png` | 200 / `image/png` + sha256 |
| 10 | `pic-memes` | `GET /pic/memes/main/<名>.png` 与 `GET /pic/memes/<名>.png` | 两种形式都 200 且**同一份字节** |
| 11 | `traversal` | 12 个穿越/非法输入 | `..%5C`、`..%2F`、非法素材根、非法扩展名、缺文件、缺段、前缀根 → 各自 404/400 与**精确错误文案** |
| 12 | `work-status-8` | 8 档逐档写入 + `/state` | 每档：响应回显档位、快照 state/task/sessionId/sessionName/kind 同源、counter 严格递增 |
| 13 | `work-status-priority` | 8 档同时在线后逐条清理 | 优先级全序、同优先级取最新（updatedAt/seq）、清一条回落到下一条、全清回空闲 |
| 14 | `work-status-ttl` | 短 TTL(1s) + 长 TTL(600s) 会话 | 到期**只清对应会话**，展示回落到另一个会话、文案跟着换、counter 推进 |
| 15 | `work-status-legacy` | 不带 `sessionId` 写入 / `state:null` | 落到固定兼容会话 `dsh-pet-ng-external`，`state:null` 清掉它 |
| 16 | `work-status-clear` | 两个会话，逐个 `state:null` | 只清指定会话，另一个会话的档位与文案原样保留 |
| 17 | `broadcast` | 正常 / 空文本 / 未知宠物 / 坏 JSON | `pets.main.say` 写入、失败口径 `{ok:false,reason,message}`、坏 JSON 400、失败不改写气泡 |
| 18 | `anim` | 池内名字 / 空名字 / 池外名字 / 未知宠物 | `pets.main.anim.data.name`、`bad-request` / `unknown-animation` / `unknown-pet` |
| 19 | `whisper` | `POST /whisper?pet=main` | 无凭证 `{ok:false,reason:'generate-error'}` 且**不写 S**（保留上一条气泡） |
| 20 | `chat-post` | 空消息 / 正常消息 / `/state` / `/chat` | `消息为空`、无 Key 的 `generate-error`、通知帧 `turn/end`、**失败不写记忆** |
| 21 | `balance` | `POST /balance` + `/state` | `{ok:true}`、余额叶子 `credential-missing` 且带 `manual:true` |
| 22 | `reload` | `POST /reload` | `{reloading:true}`（不等桌面重建、立刻返回） |
| 23 | `config-put` | `PUT /config` 最小合法体 + 读回文件 | 响应是成品聚合、落盘只含白名单顶层字段、宠物条目与请求一致 |
| 24 | `config-put-passthrough` | 预置用户层 → `PUT` | 非白名单字段（`whisperPrompt`/`physics`）**以磁盘既有值为准**，请求体同名值被忽略 |
| 25 | `config-409` | 写坏用户层 → `PUT` → `PUT ?force=1` | 409 `{error:'user config is unparsable',needConfirm:true,userFile}`；`force=1` 才重建 |
| 26 | `config-post` | `POST /config` + `GET /config` + 读回文件 | 成品聚合回默认、落盘内容 == 包内 `assets/config.jsonc` **原文**（含注释） |
| 27 | `pet-display` | 5 种请求 | 缺 id 400、非法 display 400、未知宠物 404、`none/both` 写回成品聚合、坏 JSON 400 |

准备步骤（`skipRecord`）不进夹具：每条写用例开头都会清空全部已知会话（否则上一条残留的 `waiting` 会因优先级 100 压住本条的展示），
配置类用例还会在隔离数据目录里种/读 `main-config.jsonc`。

## 4.1 三个稳定性设计（为了让断言只反映契约，不反映机器抖动）

| 设计 | 做法 | 为什么 |
| --- | --- | --- |
| 就绪 + 静默期 | 先等 `/health` 与「新起且空闲」（`balance.data != null`、`workStatus.data == null`、`pets == {}`），再静置 2.5s 才开始用例 | 旧版启动后头几秒还在建桌面窗口/装字体，主进程会被占住：实测 1 秒的 TTL 定时器一度被拖到 7.3s 才触发 |
| TTL 有界轮询 | `work-status-ttl` 不靠固定 `sleep`，而是轮询 `/state` 直到收敛到长 TTL 会话，上限 15s | TTL 是异步语义，能断言的只有「有界时间内收敛到正确状态」；固定 sleep 在小机器上必然偶发红灯 |
| 数据目录一致性预检 | 开跑前比对 `/config/meta.user` 与 `--data-dir` 指向的 `main-config.jsonc` | 端 7451 被上一轮残留实例占着时，新进程会顺延到 7452，而探测仍连到旧实例：HTTP 断言打在一个数据目录、文件断言打在另一个，差异会变得无法解释 |

这些都不放松语义：TTL 仍然要求「到期只清对应会话」，只是允许它有秒级延迟；超时/对不上都会明确报错。
## 5. 怎么跑（验收命令）

```bat
:: 1) 对旧服务跑：证明夹具 + 用例 + 断言在真实旧服务上是 0 差异
powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Self

:: 2) 对被 C++ exe 跑（M2 之后；隔离 DSH_HOME + 固定端口，端口必须空闲）
powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Exe build/windows-x64/dsh-pet-ng.exe
```

输出：每条用例一行 `PASS <id> <标题>` / `FAIL <id> <标题>`（失败时下方最多 3 行差异：`步骤.路径: 期望 X，实际 Y`），
最后一行 `contract diff: N differences`，**退出码 = N**（脚本内按 250 截断）。

可调参数：`-Port`（默认 7451）、`-DataRoot`（`-Exe` 模式的隔离数据根）、`-RunId`（本次运行 id，决定 `.scratch/legacy-app-<RunId>` 目录名）、
`-KeepRunning`（跑完不停机，便于手工复现）、`-KeepArtifacts`（保留本次复制/数据目录）、`-ReadyTimeoutSec`（等 `/health` 的上限）、
`-Node`（node.exe 路径）、`-LegacyApp`（`-Self` 的旧版应用目录）。

> **M2 之前**：C++ 宿主还没接进应用时 `-Exe` 会在 `-ReadyTimeoutSec` 后明确报
> `harness failed: timeout ... waiting for http://127.0.0.1:7451/health`，并打印 `residual processes: none`、退出码 1。
> 这一条已用 `build/windows-x64/dsh-pet-ng.exe`（M1 骨架）实测过，脚本自身的失败路径是通的。

## 6. 怎么重录夹具

夹具**只读**：不要手改 `tests/fixtures/golden/*.json`。需要更新时：

1. 跑 `node scripts/capture-golden.mjs --legacy-app D:/dsh-pet-standalone/dist/dsh-pet-ng-app`；
2. 看输出：每个文件一行 `recorded ... steps=N normalized=M`，且**全部 PASS**、最后 `contract diff: 0 differences`；
3. 立刻用 `powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Self` 复跑一次，必须仍是 0 差异；
4. 把夹具变更与「为什么重录」一起提交（协议改动必须同批提交契约、夹具、差分测试）。

录制前请确认 7451 端口空闲（`-Self` 与当前会话自带的旧实例都会抢这个端口）。

## 7. 怎么新增用例

1. 在 `tests/contract/spec.mjs` 的 `cases` 里加一条：`{ id, title, fixture, steps, check }`；
   - `steps`：`{ label, req:{method,path,json|body,headers?,noPrefix?}, pick?, as?, skipRecord? }`、`{ label, sleepMs }`、
     `{ label, fs:{op,target,content?} }`、`{ label, waitUntil:{path?,pick?,predicate,timeoutMs?,intervalMs?} }`（异步收敛用，别用固定 sleep）；
   - `check(t, h)`：断言助手 `h.eq/h.deep/h.ok`（严格等于 / 深度比较 / 布尔），`h.raw(label)` 看真值（counter、TTL），`h.norm(label)` 看归一化值，`h.fs(label)` 看文件步骤结果，`h.assetsConfigText` 是包内默认配置原文；
2. 先用 `capture-golden.mjs` 在旧服务上录一遍：**check 必须 PASS**，否则说明断言口径与旧服务不一致（要改断言，不是改夹具）；
3. 再跑 `contract-diff.ps1 -Self` 确认 0 差异；
4. 如果新增了需要归一化的字段，**同时**更新 `normalize.mjs` 与第 3 节的表；
5. 用例顺序有意义：只读快照类必须排在所有写用例之前（就绪检查也只保证「新起且空闲」）。

## 8. 已知限制与注意

- **端口**：差分脚本要求 `-Port`（默认 7451）空闲。旧版会顺延端口，顺延后就对不上 `/health` 探测，脚本会明确报超时。
- **Windows PowerShell 5.1 只认 ANSI 的 .ps1**：`scripts/contract-diff.ps1` 因此**只写 ASCII**（注释与提示都是英文）。改这个文件时不要加中文，否则某些机器上会解析失败。
- **旧版应用会短暂显示桌面宠物/托盘**：`-Self` / `capture` 起的是真的 Electron 应用。录完会自动 `POST /shutdown` 停机；用 `-KeepRunning` 时请自己收尾。
- **每次运行复制约 365MB**：`-Self` / `capture` 会把打包版复制到本次独有的 `.scratch/legacy-app-<RunId>/`（约 10–20s），结束后清理；`-KeepArtifacts` 可留档。`.scratch/` 不入库。
- **残留进程**：停机走 `POST /shutdown`，10 秒不退就 `taskkill /T /F` 杀进程树，最后只按「可执行文件路径 = 本次目标」兜底清孤儿（不会误杀用户自己开的实例），并打印 `residual processes: none / <pid>`。运行目录只有在确认无残留时才删除，删不掉只告警。
- **`src/`、`openapi.yaml`、`API.md` 是只读参考**：发现契约分歧只上报 lead，不改协议、不改夹具去迁就实现。
- **`GET /health` 只断言字段形状**（名称/类型），具体值与 `cache-control` 之外的头部不参与比对。

## 9. 本轮验收记录（2026-11-29）

录制（真实旧服务，隔离数据目录 + 固定端口 7451）：

```text
$ node scripts/capture-golden.mjs --legacy-app D:/dsh-pet-standalone/dist/dsh-pet-ng-app
[capture] run id：mx0s47yv
[capture] 启动隔离副本：D:\dsh-pet-standalone-cpp\.scratch\legacy-app-mx0s47yv\dsh-petNG.exe
[capture] 数据根：D:\dsh-pet-standalone-cpp\.scratch\legacy-app-mx0s47yv\data
[capture] 端口：7451
[capture] 服务就绪：{"name":"dsh-petNG","version":"1.0.2","port":7451,"uptimeSec":3}
PASS  health                    GET /health 运维探活：字段形状固定（值归一化）
  recorded tests/fixtures/golden/health.json  steps=1  normalized=3
...（27 条用例全部 PASS，每个夹具打印 steps / normalized 字段数）
contract diff: 0 differences
[capture] 夹具目录：tests/fixtures/golden
[capture] 残留进程：无
```

自检（同一批夹具 + 用例 + 断言，对旧服务重放）：

```text
$ powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Self
[diff] copying legacy app to isolated dir: D:\dsh-pet-standalone-cpp\.scratch\legacy-app-20261129-030435
[diff] run id      : 20261129-030435
[diff] target      : D:\dsh-pet-standalone-cpp\.scratch\legacy-app-20261129-030435\dsh-petNG.exe
[diff] DSH_HOME    : D:\dsh-pet-standalone-cpp\.scratch\legacy-app-20261129-030435\data
[diff] port        : 7451
[diff] /health ok  : {"name":"dsh-petNG","version":"1.0.2","port":7451,"uptimeSec":2}
PASS  health                    ...（27 条用例全部 PASS）
PASS  pet-display               POST /pet-display 单只宠物显示位置：400/404 分支与成品聚合
contract diff: 0 differences
[diff] residual processes: none

[diff] contract diff: 0 differences (exit code = difference count; 0 = pass)
```

稳定性：改完「静默期 + TTL 有界轮询」之后连续 8 次录制均为 `contract diff: 0 differences`；
两次相隔的录制产物逐字节相同（`diff -r` 无输出），说明夹具可重复。

`-Exe` 失败路径（M2 之前的骨架 exe，尚未起 HTTP）：

```text
$ powershell -ExecutionPolicy Bypass -File scripts/contract-diff.ps1 -Exe build/windows-x64/dsh-pet-ng.exe -ReadyTimeoutSec 6
[diff] target      : D:\dsh-pet-standalone-cpp\build\windows-x64\dsh-pet-ng.exe
[diff] DSH_HOME    : D:\dsh-pet-standalone-cpp\.scratch\contract-diff\run-20261129-025215
[diff] port        : 7451
[diff] harness failed: timeout after 6 s waiting for http://127.0.0.1:7451/health : 无法连接到远程服务器
[diff] residual processes: none
[diff] contract diff: 1 differences (exit code = difference count; 0 = pass)
```

## 10. 夹具卫生检查（无真实 key / 真实会话 id / memory 内容 / 用户目录）

命令与输出（在仓库根执行，扫描范围 = 夹具 + 用例 + 本文档）：

```bash
# 1) 真实 API Key：sk-... / Bearer <token> / "apiKey": "<值>"
grep -rInE 'sk-[A-Za-z0-9_-]{16,}|Bearer [A-Za-z0-9._-]{12,}|"apiKey"[[:space:]]*:[[:space:]]*"[^"]+"' tests/fixtures tests/contract docs/contract-normalization.md
# -> (none)

# 2) 真实 session id：UUID 或 session-xxxxxx
grep -rInE '[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}|session-[0-9a-zA-Z]{6,}' tests/fixtures tests/contract
# -> (none)

# 3) memory.json 内容：夹具里不许有对话消息
grep -rIn 'memory\.json' tests/fixtures tests/contract
# -> tests/contract/run-cases.mjs:198:  memory: 'memory.json',   （只是「允许读写的文件名映射」，没有任何内容）
grep -rIn '"messages":[[:space:]]*\[{' tests/fixtures
# -> (none)

# 4) 真实用户目录：C:/Users/<name> 或本机用户名
grep -rInE 'C:[\\/]+Users[\\/]+[A-Za-z0-9._-]+|liqumouse|/home/[a-z]+' tests/fixtures tests/contract docs/contract-normalization.md
# -> (none)
```

夹具里出现的会话 id 全部是固定假值：`sess-<档位>`、`prio-*`、`ttl-short`、`ttl-long`、`clear-a`、`clear-b`，
以及宿主自己的两个固定合成会话 `dsh-pet-ng-external`（旧客户端兼容会话）与 `dsh-pet-ng-local`（本地对话会话）；
绝对路径一律是 `<dsh-home>` / `<package-root>` / `<abs-path>` 占位符（`/config/meta` 4 处、409 的 `userFile` 1 处）。


