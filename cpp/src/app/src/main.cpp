#include <windows.h>

#include <shellapi.h>
#include <string>
#include <utility>
#include <vector>

#include "dsh/app/app.h"
#include "dsh/app/args.h"
#include "dsh/common/utf8.h"

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argument_count = 0;
    LPWSTR* raw_arguments = ::CommandLineToArgvW(::GetCommandLineW(), &argument_count);
    std::vector<std::wstring> arguments;
    if (raw_arguments != nullptr) {
        arguments.reserve(static_cast<std::size_t>(argument_count > 0 ? argument_count - 1 : 0));
        for (int index = 1; index < argument_count; ++index) {
            arguments.emplace_back(raw_arguments[index]);
        }
        ::LocalFree(raw_arguments);
    }

    const dsh::app::AppOptions options = dsh::app::ParseCommandLine(arguments);
    if (options.showVersion) {
        dsh::app::PrintLineToConsole(dsh::app::FormatVersionText());
        return 0;
    }
    if (options.showHelp) {
        dsh::app::PrintLineToConsole(dsh::app::UsageText());
        return 0;
    }
    return dsh::app::Run(instance, options);
}
