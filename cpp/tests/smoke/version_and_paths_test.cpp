#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dsh/common/paths.h"
#include "dsh/common/utf8.h"
#include "dsh/common/version.h"

namespace {

namespace fs = std::filesystem;
using namespace dsh::common;

fs::path Path(const wchar_t* text) {
    return fs::path(text);
}

}  // namespace

TEST_CASE("version header carries the project version", "[version]") {
    const VersionInfo& info = GetVersionInfo();
    CHECK(info.version == "2.0.0");
    CHECK(DSH_PET_NG_VERSION_MAJOR == 2);
    CHECK(DSH_PET_NG_VERSION_MINOR == 0);
    CHECK(DSH_PET_NG_VERSION_PATCH == 0);
    CHECK_FALSE(info.gitRevision.empty());
    CHECK(FormatVersionLine().rfind("dsh-pet-ng 2.0.0", 0) == 0);
}

TEST_CASE("ResolveDshHome prefers DSH_HOME and falls back to ~/.dsh", "[paths]") {
    const fs::path profile = Path(L"C:/Users/example");

    CHECK(ResolveDshHome(std::nullopt, profile).generic_wstring() == L"C:/Users/example/.dsh");
    CHECK(ResolveDshHome(std::optional<std::string>("D:/dsh-home"), profile).generic_wstring() ==
          L"D:/dsh-home");
    // 空值等同未设置（环境变量设成空串时不应得到空数据根）。
    CHECK(ResolveDshHome(std::optional<std::string>(""), profile).generic_wstring() ==
          L"C:/Users/example/.dsh");

    const fs::path relative = ResolveDshHome(std::optional<std::string>("relative-home"), profile);
    CHECK(relative.is_absolute());
    CHECK(relative.filename() == L"relative-home");
}

TEST_CASE("ResolveDataRoot honours explicit --data-dir above everything", "[paths]") {
    DataRootRequest request;
    request.userProfile = Path(L"C:/Users/example");
    request.executableDirectory = Path(L"D:/apps/dsh-pet-ng");
    request.appDataDirectory = Path(L"C:/Users/example/AppData/Roaming");
    request.dshHomeEnv = std::string("E:/env-home");
    request.explicitRoot = Path(L"F:/custom-data");
    request.ensureWritableDirectory = [](const fs::path&) { return true; };

    const DataRoot root = ResolveDataRoot(request);
    CHECK(root.kind == DataRootKind::kExplicit);
    CHECK(root.dshHome.generic_wstring() == L"F:/custom-data");
    CHECK(root.petDataDirectory.generic_wstring() == L"F:/custom-data/dsh-pet-ng");
}

TEST_CASE("ResolveDataRoot gives DSH_HOME priority over exe-dir data", "[paths]") {
    DataRootRequest request;
    request.userProfile = Path(L"C:/Users/example");
    request.executableDirectory = Path(L"D:/apps/dsh-pet-ng");
    request.appDataDirectory = Path(L"C:/Users/example/AppData/Roaming");
    request.dshHomeEnv = std::string("E:/isolated-home");
    std::vector<fs::path> probed;
    request.ensureWritableDirectory = [&probed](const fs::path& path) {
        probed.push_back(path);
        return true;
    };

    const DataRoot root = ResolveDataRoot(request);
    CHECK(root.kind == DataRootKind::kEnvironment);
    CHECK(root.dshHome.generic_wstring() == L"E:/isolated-home");
    CHECK(root.petDataDirectory.generic_wstring() == L"E:/isolated-home/dsh-pet-ng");
    CHECK(probed.empty());
}

TEST_CASE("ResolveDataRoot uses <exe>/data when writable", "[paths]") {
    DataRootRequest request;
    request.userProfile = Path(L"C:/Users/example");
    request.executableDirectory = Path(L"D:/apps/dsh-pet-ng");
    request.appDataDirectory = Path(L"C:/Users/example/AppData/Roaming");
    std::vector<fs::path> probed;
    request.ensureWritableDirectory = [&probed](const fs::path& path) {
        probed.push_back(path);
        return path.generic_wstring() == L"D:/apps/dsh-pet-ng/data";
    };

    const DataRoot root = ResolveDataRoot(request);
    CHECK(root.kind == DataRootKind::kExecutableData);
    CHECK(root.dshHome.generic_wstring() == L"D:/apps/dsh-pet-ng/data");
    CHECK(root.petDataDirectory.generic_wstring() == L"D:/apps/dsh-pet-ng/data/dsh-pet-ng");
    REQUIRE(probed.size() == 1);
    CHECK(probed.front().generic_wstring() == L"D:/apps/dsh-pet-ng/data");
}

TEST_CASE("ResolveDataRoot falls back to %APPDATA%/dsh-petNG", "[paths]") {
    DataRootRequest request;
    request.userProfile = Path(L"C:/Users/example");
    request.executableDirectory = Path(L"C:/Program Files/dsh-pet-ng");
    request.appDataDirectory = Path(L"C:/Users/example/AppData/Roaming");
    request.ensureWritableDirectory = [](const fs::path& path) {
        return path.generic_wstring() == L"C:/Users/example/AppData/Roaming/dsh-petNG";
    };

    const DataRoot root = ResolveDataRoot(request);
    CHECK(root.kind == DataRootKind::kAppData);
    CHECK(root.dshHome.generic_wstring() == L"C:/Users/example/AppData/Roaming/dsh-petNG");
    CHECK(root.petDataDirectory.generic_wstring() ==
          L"C:/Users/example/AppData/Roaming/dsh-petNG/dsh-pet-ng");
}

TEST_CASE("ResolveDataRoot ends at ~/.dsh when nothing else is writable", "[paths]") {
    DataRootRequest request;
    request.userProfile = Path(L"C:/Users/example");
    request.executableDirectory = Path(L"C:/Program Files/dsh-pet-ng");
    request.appDataDirectory = Path(L"C:/Users/example/AppData/Roaming");
    request.ensureWritableDirectory = [](const fs::path&) { return false; };

    const DataRoot root = ResolveDataRoot(request);
    CHECK(root.kind == DataRootKind::kUserHome);
    CHECK(root.dshHome.generic_wstring() == L"C:/Users/example/.dsh");
    CHECK(root.petDataDirectory.generic_wstring() == L"C:/Users/example/.dsh/dsh-pet-ng");
}

TEST_CASE("UTF-8 conversion round-trips non-ASCII text", "[utf8]") {
    const std::string utf8 = "鲸娘-待机";
    const std::wstring wide = WideFromUtf8(utf8);
    CHECK(wide == L"鲸娘-待机");
    CHECK(Utf8FromWide(wide) == utf8);

    std::wstring parsed;
    CHECK_FALSE(TryWideFromUtf8("\xFF", parsed));
    CHECK_THROWS(WideFromUtf8("\xFF"));
}
