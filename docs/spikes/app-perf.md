# 全链路性能实测（app：解码 → 合成 → Present）

测量工具：`dsh-pet-ng.exe --perf-probe <秒>`（Release x64）。它统计每拍的 produce+compose+Present 耗时、
首帧延迟、进程 CPU（GetProcessTimes 差值 / 墙钟）、工作集与私有提交；私有工作集另用
`Get-Counter '\Process(dsh-pet-ng)\Working Set - Private'` 采样（与验收口径一致）。

## 环境

    OS      Windows 11 26200
    显示器  双屏 1920x1080@96 / 2560x1600@144（宠物落在 96 DPI 屏右上角）
    宠物    main，size=462，默认动画池
    命令    dsh-pet-ng.exe --port 748x --data-dir <隔离目录> --perf-probe N（DSH_PET_SKIP_MIGRATION=1）

## 结果（2026-11-29，连续多次运行）

| 配置 | 时长 | 首帧 ms | 最差帧 ms | 平均帧 ms | 工作集 MiB | 私有提交 MiB | 私有工作集 MiB | CPU % |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 宠（Release，16ms 循环） | 20s | 15 | 47 | 6.29 | 282.9 | 80.4 | 33.2（另一次采样） | 9.06 |
| 1 宠（Release，8ms 循环） | 30s | 16 | 94 | 5.07 | 283.1 | 78.2 | 33.2 | 8.96 |
| 1 宠（120s 长跑） | 120s | 15 | 16 | 5.15 | 70.7 | 78.1 | — | 8.65 |
| 1 宠 test-pattern（每拍都 Present） | 10s | 0 | 16 | 7.34 | 59.1 | 68.6 | — | 55.6 |

## 判定（对照 EXECPLAN 验收）

- 首帧延迟 ≤ 50ms：**通过**（15–16ms）。
- 最差帧时间 ≤ 50ms：**多数通过**（16–47ms），但 8ms 循环那轮出现 94ms 尖峰；120s 长跑最差 16ms。
- 单宠私有工作集 ≤ 60MiB：**通过**（Get-Counter 私有工作集 33.2MiB；私有提交 78MiB 不作口径）。
- 四宠 ≤ 100MiB：**未测**（下一轮用 4 宠配置补测）。
- 空闲 CPU ≤ 1%：**未通过**（实测 8.6–9.1%）。已排除 Present 频率因素（把循环从 8ms 放到 16ms、
  Present 次数从 353 降到 234，CPU 仍 ~9%），说明开销不在合成/呈现，而在“每拍固定成本”或进程内其它线程；
  下一轮用 ETW/暂停组件的对照实验定位（候选：host 状态轮询两次/250ms、DComp/DWM 交互、计时器精度 timeBeginPeriod(1)）。

## 已知口径说明

- `frames` 只统计真正 Present 了新帧的拍：素材经 libwebp 去重后是 62 帧/5.29s ≈ 11.7fps（帧时长变长、内容时间线不变），
  所以 avg_fps≈11.7 不是丢帧，而是“内容帧率”；播放时序按容器 ANMF 时长推进。
- `private_mib` 是私有提交（PROCESS_MEMORY_COUNTERS_EX.PrivateUsage），不等于验收说的“私有工作集”；
  两者差 ~30–45MiB 属正常（提交里含已分页/未触达部分）。

## 复现

    cat > perf.bat <<EOF
    @echo off
    set "DSH_PET_SKIP_MIGRATION=1"
    D:\dsh-pet-standalone-cpp\build\windows-x64\dsh-pet-ng.exe --port 7481 --data-dir D:\...\perf --perf-probe 20
    EOF
    cmd /c perf.bat
    powershell -Command "(Get-Counter '\Process(dsh-pet-ng)\Working Set - Private').CounterSamples[0].CookedValue / 1MB"
