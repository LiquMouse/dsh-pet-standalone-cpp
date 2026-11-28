#pragma once

#include <windows.h>

#include <string_view>

#include "dsh/app/args.h"

namespace dsh::app {

// 生命周期编排：数据目录 -> 日志 -> 单实例 -> 消息循环 -> 退出清理。
// M1 不启动 HTTP、不建窗口、不建托盘；后续里程碑在对应位置接入。
int Run(HINSTANCE instance, const AppOptions& options);

// 把一行 UTF-8 文本写到控制台（没有控制台时写调试输出）。
// GUI 子系统进程没有自动的控制台，--version/--help 需要显式处理。
void PrintLineToConsole(std::string_view utf8);

}  // namespace dsh::app
