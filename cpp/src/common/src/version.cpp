#include "dsh/common/version.h"

#include <string>

#define DSH_STRINGIZE_IMPL(value) #value
#define DSH_STRINGIZE(value) DSH_STRINGIZE_IMPL(value)

namespace dsh::common {
namespace {

#if defined(_MSC_VER)
inline constexpr char kCompiler[] = "MSVC " DSH_STRINGIZE(_MSC_FULL_VER);
#elif defined(__clang__)
inline constexpr char kCompiler[] = "Clang " DSH_STRINGIZE(__clang_major__);
#else
inline constexpr char kCompiler[] = "unknown compiler";
#endif

#if defined(DSH_PET_NG_CONFIG_NAME)
inline constexpr char kBuildConfiguration[] = DSH_PET_NG_CONFIG_NAME;
#else
inline constexpr char kBuildConfiguration[] = DSH_PET_NG_BUILD_TYPE;
#endif

}  // namespace

const VersionInfo& GetVersionInfo() {
    static const VersionInfo info{
        kVersionString,
        DSH_PET_NG_GIT_REV,
        kCompiler,
        kBuildConfiguration,
    };
    return info;
}

std::string FormatVersionLine() {
    const auto& info = GetVersionInfo();
    std::string line;
    line.reserve(96);
    line.append(kProductName).append(" ").append(info.version).append(" (");
    if (!info.buildConfiguration.empty()) {
        line.append(info.buildConfiguration).append(", ");
    }
    line.append("rev ").append(info.gitRevision).append(", ").append(info.compiler).append(")");
    return line;
}

}  // namespace dsh::common
