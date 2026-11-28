#pragma once

#include <string>
#include <string_view>

#include "dsh/common/version_generated.h"

namespace dsh::common {

inline constexpr std::string_view kProductName = "dsh-pet-ng";
inline constexpr std::string_view kVersionString = DSH_PET_NG_VERSION_STRING;

struct VersionInfo {
    std::string_view version;             // "2.0.0"
    std::string_view gitRevision;         // 短 hash 或 "unknown"
    std::string_view compiler;            // "MSVC 19.44.35207"
    std::string_view buildConfiguration;  // "Debug" / "Release" / ""
};

const VersionInfo& GetVersionInfo();

// "dsh-pet-ng 2.0.0 (Debug, rev 439c789, MSVC 19.44.35207)"
std::string FormatVersionLine();

}  // namespace dsh::common
