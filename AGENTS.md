# Agent Instructions for dsh-pet-standalone-cpp – C++/Win32 桌宠重写

## Summary

本目录把 dsh-pet-ng 从 Electron 重写为 C++/Win32 原生应用：DirectComposition 承载逐像素透明的宠物层，原生控件承载设置与聊天，动态 WebP 播放动画，对外 HTTP 契约与 DSH bridge 保持不变。执行时用一个 goal 覆盖 EXECPLAN.md 的 M0–M9，用智能体团队并行推进，边做边更新计划。常规任务读 Summary 与 Must-follow rules 即可；触碰协议、窗口层、动画管线、数据目录或团队分工时必须读全文。

## Must-follow rules

以下规则是硬约束，偏离即视为错误。

- 以 EXECPLAN.md 的 M0–M9 为唯一目标，一次 goal 走到可发布，不逐步征求确认。
- 只有契约分歧、权限缺失或外部阻塞才停下，并把具体决策写进 Decision Log。
- 保持 /dsh-pet-ng-7340 的端点、8 档状态顺序、多会话 TTL（存活时间）语义不变。
- 协议改动先改契约、golden 夹具和差分测试，三者同批提交。
- 只监听 127.0.0.1，端口从 7340 起顺延，不新增监听端口。
- 保留 Host 与 Origin 校验，不发 CORS（跨域资源共享）头，素材路径必须防穿越。
- 宠物覆盖层只用 DComp 加逐像素 alpha，不把原生控件放进透明覆盖层。
- 设置、聊天、历史用独立的不透明窗口和原生控件；托盘用原生菜单。
- 透明像素逐点穿透，WM_NCHITTEST 返回 HTTRANSPARENT。
- 宠物窗用 WS_EX_NOACTIVATE 加 WS_EX_TOOLWINDOW，显示用 SW_SHOWNOACTIVATE。
- 动画统一用动态 WebP 加 libwebp，保留渐变 alpha，不用 GIF 或 APNG 做运行时。
- 解码器按需打开、播完释放，禁止同时持有全部动画解码器。
- 数据目录保持 $DSH_HOME/dsh-pet-ng 的结构与文件名不变。
- 密钥用 DPAPI（CryptProtectData）落盘，兼容 enc:v1: 前缀，解不开按未配置处理。
- 不把真实密钥、会话 id、memory.json 或私人路径写进夹具。
- 不修改 legacy 源码，它只作契约与素材来源。
- 多成员并行时每个写入范围必须互不重叠，并在共享任务板登记 write scopes。
- 共享任务先 claim 再动手，完成即 complete；先后关系用 blocked_by 表达。
- 允许本地提交与推送特性分支；不直接改 main，不 force push，不合入未过验收的改动。
- 提交前跑构建、单测、契约差分和格式检查，失败不合入。

## Must-read documents

按顺序阅读；涉及协议、数据目录或团队分工时全部必读。

- EXECPLAN.md – 里程碑、验收命令、决策记录与团队执行方式。
- PLANS.md – ExecPlan 的格式规范与维护要求。
- docs/legacy/AGENTS-electron-1.0.2.md – 旧版完整规格：协议、状态映射、多会话、素材、字体、切帧。
- API.md – 端点清单与三条使用约定。
- openapi.yaml – 机读契约，字段与示例的权威来源。
- bridge/README.md – DSH 侧桥接的安装与事件映射，重写不得破坏。
- assets/config.jsonc – 配置默认值、动画池名称与权重。

## Agent guidelines

先做最小可验证改动，再扩展。每个改动都要能用一条命令或一个可观察行为证明。

团队规模、成员角色与分工由执行者按任务自行决定，不要照搬固定模板。拆分依据是可独立验收的交付面，例如协议与宿主、窗口与合成、动画管线、原生 UI、打包与数据迁移、验收与差分。一名成员可以负责多个面，但同一文件同一时间只由一个成员写入。

协议优先。先让 C++ 服务与旧 Node 服务对同一批请求返回一致结果，再动窗口和 UI。golden 夹具是从旧服务录制的固定响应样本，差分测试只比较归一化后的语义字段。

集成由主执行者负责。合并前审查完整 diff，跑全量测试与契约差分。成员只报告自己范围内的证据，不要替别人担保，也不要把集成和最终验收外包出去。

窗口层改动附 spike 记录，至少覆盖 DPI、双屏、置顶、点击穿透和焦点。动画改动附帧率、CPU、首帧延迟和内存四项数据。

不确定契约时写 Decision Log，不要用兼容一下掩盖分歧。

## Context

旧应用是 Electron 43：透明置顶窗、DOM 渲染、video 标签播 VP9-alpha WebM、React 设置页、Node HTTP 服务。重写保留对外行为，替换运行时。

UI 采用混合方案。宠物、气泡、悬浮菜单和 tooltip 用 DComp 加 Direct2D/DirectWrite 自绘；设置、聊天、历史和托盘菜单用原生控件。根本原因是逐像素 alpha 与 HWND 控件模型冲突，原生控件无法在 UpdateLayeredWindow 或 DComp 透明窗里正常绘制。

动画从 WebM 改为动态 WebP。libwebp 的 WebPAnimDecoder 直接给 RGBA 帧和时间戳，省掉 alpha 平面合并与参考帧；内存约 8–14MiB 每只宠物，素材体积约为 WebM 的 1.5–3 倍。

DSH bridge 是 dsh-tui 里的 JavaScript 插件，不在本仓库。只要 HTTP 契约不变，它无需改动。

目标平台是 Windows 10 1809 及以上 x64，工具链为 C++20、MSVC、CMake 和 vcpkg，构建机已就绪。新代码放在 cpp/ 目录，legacy 源码保留在仓库根目录只读。

## References

- https://github.com/TechSpokes/agency-specifications-files-agents-md – 本文件的格式规范。
- https://github.com/openai/openai-agents-python/blob/main/PLANS.md – ExecPlan 格式与维护要求。
- https://learn.microsoft.com/windows/win32/directcomp/directcomposition-portal – DirectComposition 文档。
- https://developers.google.com/speed/webp/docs/container-api – WebP 动画解码 API。
