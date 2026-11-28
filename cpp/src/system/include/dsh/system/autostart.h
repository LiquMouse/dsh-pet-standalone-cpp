#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace dsh::system {

// 与 legacy Electron 版一致：HKCU 的 Run 项，值名 dsh-petNG，值是 `"<exe>" <args>`。
inline constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr wchar_t kAutoStartValueName[] = L"dsh-petNG";

struct AutoStartState {
    bool supported = true;
    bool enabled = false;
    std::wstring target;   // 人可读位置：HKEY_CURRENT_USER\...\Run
    std::wstring command;  // 当前注册的命令行（未启用时为空）
    std::wstring reason;   // supported=false 时的不支持原因
};

// Windows 命令行引用（CommandLineToArgvW 规则）。
// 需要时加引号；内部引号按 2n+1 个反斜杠转义，结尾反斜杠按 2n 转义。
// force_quote=true 时即使没有空格也加引号（自启值里的 exe 路径固定加引号）。
std::wstring QuoteWindowsArgument(std::wstring_view argument, bool force_quote = false);

// `"<exe>" <arg1> <arg2> ...`
std::wstring BuildAutoStartCommandLine(const std::filesystem::path& executable,
                                       const std::vector<std::wstring>& arguments);

// 注册表薄包装：允许单测注入内存实现，真实实现写 HKCU。
class RegistryBackend {
public:
    virtual ~RegistryBackend() = default;

    // found=false 且返回 true 表示“键/值不存在”，不是错误。
    virtual bool ReadString(std::wstring_view subkey, std::wstring_view value_name, std::wstring& value,
                            bool& found) = 0;
    virtual bool WriteString(std::wstring_view subkey, std::wstring_view value_name,
                             std::wstring_view value) = 0;
    virtual bool DeleteValue(std::wstring_view subkey, std::wstring_view value_name) = 0;
};

std::shared_ptr<RegistryBackend> MakeWin32RegistryBackend();

class AutoStart {
public:
    // executable 仅供测试注入；为空时用当前进程 exe（GetModuleFileNameW）。
    // value_name 默认 dsh-petNG；测试用独立值名，避免碰用户的真实自启项。
    explicit AutoStart(std::shared_ptr<RegistryBackend> backend,
                       std::wstring value_name = std::wstring(kAutoStartValueName),
                       std::filesystem::path executable = {});
    AutoStart();

    // 始终以系统注册表为准（不缓存偏好），这样用户在任务管理器里禁用后不会被谎报为开启。
    AutoStartState Query() const;

    // 写/删 Run 项，然后重新 Query 校验；无法达到期望状态时返回 false 并给出 error。
    bool SetEnabled(bool enabled, std::string* error);

    const std::wstring& value_name() const {
        return value_name_;
    }

private:
    std::filesystem::path ExecutablePath() const;

    std::shared_ptr<RegistryBackend> backend_;
    std::wstring value_name_;
    std::filesystem::path executable_;
};

}  // namespace dsh::system
