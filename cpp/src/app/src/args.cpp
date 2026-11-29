#include "dsh/app/args.h"

#include <cerrno>
#include <cwchar>
#include <limits>
#include <string_view>

#include "dsh/common/utf8.h"
#include "dsh/common/version.h"

namespace dsh::app {
namespace {

bool StartsWith(const std::wstring& text, std::wstring_view prefix) {
    return text.size() >= prefix.size() && std::wstring_view(text).compare(0, prefix.size(), prefix) == 0;
}

bool ParsePort(const std::wstring& text, std::uint16_t& port) {
    if (text.empty()) {
        return false;
    }
    wchar_t* end = nullptr;
    errno = 0;
    const unsigned long value = std::wcstoul(text.c_str(), &end, 10);
    if (errno != 0 || end == text.c_str() || *end != L'\0') {
        return false;
    }
    if (value == 0 || value > std::numeric_limits<std::uint16_t>::max()) {
        return false;
    }
    port = static_cast<std::uint16_t>(value);
    return true;
}

std::string OptionValueMissing(const wchar_t* name) {
    std::string message = "option ";
    message.append(dsh::common::Utf8FromWide(name));
    message.append(" requires a value; ignored");
    return message;
}

std::string InvalidPort(const std::wstring& value) {
    return "--port expects an integer between 1 and 65535, got \"" + dsh::common::Utf8FromWide(value) +
           "\"; using default port " + std::to_string(kDefaultPort);
}

}  // namespace

AppOptions ParseCommandLine(const std::vector<std::wstring>& arguments) {
    AppOptions options;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const std::wstring& argument = arguments[index];

        if (argument == L"--version" || argument == L"-V") {
            options.showVersion = true;
            continue;
        }
        if (argument == L"--help" || argument == L"-h" || argument == L"-?") {
            options.showHelp = true;
            continue;
        }
        if (argument == L"--no-host") {
            options.noHost = true;
            continue;
        }
        if (argument == L"--open-settings") {
            options.openSettings = true;
            continue;
        }
        if (argument == L"--open-chat") {
            options.openChat = true;
            continue;
        }
        if (StartsWith(argument, L"--verify-clips")) {
            std::wstring value;
            if (StartsWith(argument, L"--verify-clips=")) {
                value = argument.substr(15);
            } else if (argument == L"--verify-clips") {
                if (index + 1 >= arguments.size()) {
                    options.warnings.push_back(OptionValueMissing(L"--verify-clips"));
                    continue;
                }
                value = arguments[++index];
            } else {
                options.warnings.push_back("unknown option ignored: " +
                                           dsh::common::Utf8FromWide(argument));
                continue;
            }
            if (!value.empty()) options.verifyClipsDir = dsh::common::Utf8FromWide(value);
            continue;
        }
        if (StartsWith(argument, L"--capture-frame")) {
            std::wstring value;
            if (StartsWith(argument, L"--capture-frame=")) {
                value = argument.substr(16);
            } else if (argument == L"--capture-frame") {
                if (index + 1 >= arguments.size()) {
                    options.warnings.push_back(OptionValueMissing(L"--capture-frame"));
                    continue;
                }
                value = arguments[++index];
            } else {
                options.warnings.push_back("unknown option ignored: " +
                                           dsh::common::Utf8FromWide(argument));
                continue;
            }
            if (!value.empty()) options.captureFrameDir = dsh::common::Utf8FromWide(value);
            continue;
        }
        if (argument == L"--demo-menu") {
            options.demoMenu = true;
            continue;
        }
        if (StartsWith(argument, L"--perf-probe")) {
            std::wstring value;
            if (StartsWith(argument, L"--perf-probe=")) {
                value = argument.substr(13);
            } else if (argument == L"--perf-probe") {
                if (index + 1 >= arguments.size()) {
                    options.warnings.push_back(OptionValueMissing(L"--perf-probe"));
                    continue;
                }
                value = arguments[++index];
            } else {
                options.warnings.push_back("unknown option ignored: " +
                                           dsh::common::Utf8FromWide(argument));
                continue;
            }
            try {
                const double seconds = std::stod(value);
                if (seconds > 0.0 && seconds <= 3600.0) {
                    options.perfProbeSeconds = seconds;
                } else {
                    options.warnings.push_back("--perf-probe expects 0 < seconds <= 3600; ignored");
                }
            } catch (const std::exception&) {
                options.warnings.push_back("--perf-probe expects a number; ignored");
            }
            continue;
        }
        if (argument == L"--test-pattern") {
            options.testPattern = true;
            continue;
        }

        if (StartsWith(argument, L"--port")) {
            std::wstring value;
            if (StartsWith(argument, L"--port=")) {
                value = argument.substr(7);
            } else if (argument == L"--port") {
                if (index + 1 >= arguments.size()) {
                    options.warnings.push_back(OptionValueMissing(L"--port"));
                    continue;
                }
                value = arguments[++index];
            } else {
                options.warnings.push_back("unknown option ignored: " + dsh::common::Utf8FromWide(argument));
                continue;
            }
            std::uint16_t port = kDefaultPort;
            if (ParsePort(value, port)) {
                options.port = port;
            } else {
                options.warnings.push_back(InvalidPort(value));
            }
            continue;
        }

        if (StartsWith(argument, L"--data-dir")) {
            std::wstring value;
            if (StartsWith(argument, L"--data-dir=")) {
                value = argument.substr(11);
            } else if (argument == L"--data-dir") {
                if (index + 1 >= arguments.size()) {
                    options.warnings.push_back(OptionValueMissing(L"--data-dir"));
                    continue;
                }
                value = arguments[++index];
            } else {
                options.warnings.push_back("unknown option ignored: " + dsh::common::Utf8FromWide(argument));
                continue;
            }
            if (value.empty()) {
                options.warnings.push_back(OptionValueMissing(L"--data-dir"));
                continue;
            }
            options.dataRoot = std::filesystem::path(value);
            continue;
        }

        if (StartsWith(argument, L"--")) {
            options.warnings.push_back("unknown option ignored: " + dsh::common::Utf8FromWide(argument));
            continue;
        }
        options.warnings.push_back("ignored positional argument: " + dsh::common::Utf8FromWide(argument));
    }
    return options;
}

std::string FormatVersionText() {
    return dsh::common::FormatVersionLine() + "\n";
}

std::string UsageText() {
    std::string text;
    text.append(dsh::common::kProductName)
        .append(" ")
        .append(dsh::common::kVersionString)
        .append(" - native Win32 desktop pet\n\n");
    text.append("Usage: dsh-pet-ng.exe [options]\n\n");
    text.append("Options:\n");
    text.append("  --port <1-65535>   Preferred local HTTP port (default ")
        .append(std::to_string(kDefaultPort))
        .append("; falls forward when busy).\n");
    text.append("  --data-dir <path>  Override the DSH_HOME data root; pet data is stored in\n");
    text.append("                     <path>\\dsh-pet-ng\\ (same layout as the legacy app).\n");
    text.append("  --no-host          Do not start the local HTTP service (window self-checks).\n");
    text.append("  --open-settings    Open the settings window right after startup (screenshots).\n");
    text.append("  --open-chat        Open the chat window right after startup (screenshots).\n");
    text.append("  --verify-clips <dir>   Open every .webp in <dir>, decode one frame, print a summary.\n");
    text.append("  --capture-frame <dir>  Write the first composited canvas as raw BGRA (pixel checks).\n");
    text.append("  --demo-menu        Open the pet action menu after startup (screenshots).\n");
    text.append("  --perf-probe <sec> Run for <sec> seconds, print a perf summary, then exit.\n");
    text.append("  --test-pattern     Draw a soft-edged disc in each pet window (alpha/hit-test checks).\n");
    text.append("  --version, -V      Print version information and exit.\n");
    text.append("  --help, -h         Print this help and exit.\n\n");
    text.append("Environment:\n");
    text.append("  DSH_HOME           User data root (default: %USERPROFILE%\\.dsh).\n");
    text.append("\nData root resolution: --data-dir > DSH_HOME > <exe dir>\\data >\n");
    text.append("%APPDATA%\\dsh-petNG > %USERPROFILE%\\.dsh.\n");
    return text;
}

}  // namespace dsh::app
