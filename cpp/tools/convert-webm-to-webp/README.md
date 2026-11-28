# convert-webm-to-webp

把 `assets/webm/` 下的 128 段 VP9-alpha WebM 批量转成同尺寸、同帧率、带逐像素渐变 alpha 的
动态 WebP，输出到 `assets/webp/`，文件名除扩展名外与源文件完全一致。

这是**开发期素材工具**，不随产品打包，也不参与运行时；产品依赖只有 libwebp 解码。工具链只用
Node（无 npm 依赖）驱动 ffmpeg，不使用 Python。

## 依赖

- Windows + ffmpeg（需要 `libvpx-vp9` 解码器与 `libwebp_anim` 编码器；已验证 ffmpeg 8.1.1 gyan build）
- Node 18 以上（已验证 Windows Node 24.14.1），无需 `npm install`
- 工具默认找 `D:/ffmpeg/bin/ffmpeg.exe`，可用环境变量 `FFMPEG` / `FFPROBE` 覆盖（指向目录或 exe 均可）

## 用法

从 WSL 经 cmd.exe 调用（路径按需替换）：

```
cd /mnt/d/dsh-pet-standalone-cpp
/mnt/c/Windows/System32/cmd.exe /c "cpp\\tools\\convert-webm-to-webp\\convert-webm-to-webp.bat --force"
```

从 PowerShell 直接调用：

```powershell
node cpp/tools/convert-webm-to-webp/convert-webm-to-webp.mjs --quality 75
```

## 参数

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `--quality N` | `75` | libwebp 有损质量（0-100）。基线取值 q75，见 `docs/spikes/anim-assets.md` 的参数对比 |
| `--lossless` | 关 | 无损模式，体积约为 WebM 的 28-40 倍，只用于画质上限研究 |
| `--force` | 关 | 忽略增量判断，全部重转 |
| `--jobs N` | `4` | 并发 ffmpeg 进程数 |
| `--input DIR` | `assets/webm` | 源目录 |
| `--output DIR` | `assets/webp` | 输出目录 |
| `--report FILE` | `.scratch/anim/convert-report.json` | 逐段统计 JSON（体积、耗时、校验结果） |
| `--only a,b` | 全部 | 只处理指定素材名（不含扩展名） |
| `--limit N` | 0（不限制） | 只处理前 N 段，冒烟用 |
| `--dry-run` | 关 | 只打印将要做什么 |

## 可重入性

- 增量：目标文件存在、非空且 mtime 不早于源文件时跳过（打印 `skip (up to date)`）。
- `--force` 强制重转；文件先写目标再校验，失败会把该段记进 report 的 `failures` 并以退出码 1 结束。

## 内建校验

每段转换完立刻解析输出容器（`inspect-webp.mjs` 的 RIFF 解析器）并检查：

1. canvas 宽高 == 源素材宽高；
2. 动画总时长与源时长差 ≤ 42ms（一帧，WebP 帧时长是整数毫秒）；
3. 至少一帧带 alpha（有损帧的 `ALPH` 块，或无损帧的 `VP8L` 位流）。

任一项不满足即判定该段失败，退出码 1。帧数允许比源少：libwebp 会把**连续完全相同**的帧合并并累加
时长，播放时序不变。

## inspect-webp.mjs

验证/排障用的辅助工具。ffmpeg 8.1 的原生 `webp` 解码器**不支持动画**（`skipping unsupported chunk:
ANIM/ANMF`、`image data not found`），所以 `ffprobe` 读不出动态 WebP 的尺寸/帧数/时长；这个工具直接解析
RIFF 容器，并能把任意 ANMF 帧重建成可被 ffmpeg 解码的静帧，用于 alpha 与画质比对。

```
node cpp/tools/convert-webm-to-webp/inspect-webp.mjs probe assets/webp/鲸娘-待机眨眼.webp
node cpp/tools/convert-webm-to-webp/inspect-webp.mjs frames assets/webp/鲸娘-待机眨眼.webp
node cpp/tools/convert-webm-to-webp/inspect-webp.mjs extract assets/webp/鲸娘-待机眨眼.webp --frames 0,mid,last --out .scratch/anim/frames
node cpp/tools/convert-webm-to-webp/inspect-webp.mjs compare assets/webp/鲸娘-待机眨眼.webp --source assets/webm/鲸娘-待机眨眼.webm --frames 0
```

- `probe`：canvas / 帧数 / 总时长 / 循环次数 / 是否带 alpha / 文件体积，一行一个 JSON。
- `frames`：逐帧矩形、时长、blend/dispose 标志、子块大小。
- `extract`：抽帧重建为独立静帧 `.webp` 并解码成 `.png`，同时打印 alpha 直方图与边缘亮度统计。
- `compare`：与源 WebM 的对应帧比对 alpha（逐像素差）与 premultiplied RGB PSNR。合成只覆盖该帧矩形，
  因此对首帧（整只宠物）结果最严格；中间帧用于抽检尺寸/alpha 是否异常。

`compare` 里的 PSNR 必须按 **premultiplied** RGB 计算：完全透明像素的 RGB 在 WebP 里没有意义（libwebp 存
的是预乘值，解码得到黑色），直接比较会把分数拉到个位数。

## 已知限制

- ffmpeg 的 `-cr_threshold`（条件补充）能把体积压到约一半，但会丢掉首帧的 alpha 平面，实测解出来整帧
  不透明，**不能用**；详见 `docs/spikes/anim-assets.md`。
- 编码只能用 ffmpeg 暴露的参数（`-quality` / `-lossless` / `-preset` / `-cr_threshold`），没有 `cwebp`
  的 `-m 6` 级别压缩尝试；体积比 VP9-alpha 高是格式本身（帧内编码）决定的。
