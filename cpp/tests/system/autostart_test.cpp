#include <windows.h>

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "dsh/system/autostart.h"

using namespace dsh::system;

namespace {

class FakeRegistryBackend final : public RegistryBackend {
public:
    static std::wstring Key(std::wstring_view subkey, std::wstring_view value_name) {
        return std::wstring(subkey) + L"|" + std::wstring(value_name);
    }

    bool ReadString(std::wstring_view subkey, std::wstring_view value_name, std::wstring& value,
                    bool& found) override {
        if (fail_read) {
            return false;
        }
        const auto it = values.find(Key(subkey, value_name));
        if (it == values.end()) {
            found = false;
            value.clear();
            return true;
        }
        found = true;
        value = it->second;
        return true;
    }

    bool WriteString(std::wstring_view subkey, std::wstring_view value_name,
                     std::wstring_view value) override {
        if (fail_write) {
            return false;
        }
        values[Key(subkey, value_name)] = std::wstring(value);
        return true;
    }

    bool DeleteValue(std::wstring_view subkey, std::wstring_view value_name) override {
        if (fail_delete) {
            return false;
        }
        values.erase(Key(subkey, value_name));
        return true;
    }

    std::map<std::wstring, std::wstring> values;
    bool fail_read = false;
    bool fail_write = false;
    bool fail_delete = false;
};

struct RegistryCleanup {
    std::shared_ptr<RegistryBackend> backend;
    std::wstring name;
    ~RegistryCleanup() {
        if (backend) {
            backend->DeleteValue(kRunKeyPath, name);
        }
    }
};

}  // namespace

TEST_CASE("autostart quotes arguments like CommandLineToArgvW") {
    CHECK(QuoteWindowsArgument(L"") == L"\"\"");
    CHECK(QuoteWindowsArgument(L"plain") == L"plain");
    CHECK(QuoteWindowsArgument(L"C:/Program Files/app.exe") == L"\"C:/Program Files/app.exe\"");
    CHECK(QuoteWindowsArgument(L"C:/dir/", true) == L"\"C:/dir/\"");
    CHECK(QuoteWindowsArgument(L"say \"hi\"") == L"\"say \\\"hi\\\"\"");

    const std::wstring simple =
        BuildAutoStartCommandLine(std::filesystem::path(L"C:/app/dsh-pet-ng.exe"), {});
    CHECK(simple == L"\"C:/app/dsh-pet-ng.exe\"");

    const std::wstring with_args =
        BuildAutoStartCommandLine(std::filesystem::path(L"C:/app/dsh-pet-ng.exe"), {L"--port", L"7340"});
    CHECK(with_args == L"\"C:/app/dsh-pet-ng.exe\" --port 7340");

    const std::wstring quoted_arg = BuildAutoStartCommandLine(std::filesystem::path(L"C:/app/dsh-pet-ng.exe"),
                                                              {L"--data-dir", L"C:/Program Files/dsh data"});
    CHECK(quoted_arg == L"\"C:/app/dsh-pet-ng.exe\" --data-dir \"C:/Program Files/dsh data\"");
}

TEST_CASE("autostart enable/disable/query goes through the registry backend") {
    auto backend = std::make_shared<FakeRegistryBackend>();
    AutoStart autostart(backend, L"dsh-petNG-unit-test", std::filesystem::path(L"C:/app/dsh-pet-ng.exe"));

    AutoStartState state = autostart.Query();
    CHECK_FALSE(state.enabled);
    CHECK(state.supported);
    CHECK(state.target.find(L"CurrentVersion") != std::wstring::npos);

    std::string error;
    CHECK(autostart.SetEnabled(true, &error));
    CHECK(error.empty());

    state = autostart.Query();
    CHECK(state.enabled);
    CHECK(state.command == L"\"C:/app/dsh-pet-ng.exe\"");

    CHECK(autostart.SetEnabled(false, &error));
    state = autostart.Query();
    CHECK_FALSE(state.enabled);
    CHECK(state.command.empty());
}

TEST_CASE("autostart reports failures instead of pretending success") {
    auto backend = std::make_shared<FakeRegistryBackend>();
    AutoStart autostart(backend, L"dsh-petNG-unit-test", std::filesystem::path(L"C:/app/dsh-pet-ng.exe"));
    backend->fail_write = true;
    std::string error;
    CHECK_FALSE(autostart.SetEnabled(true, &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(autostart.Query().enabled);
}

TEST_CASE("autostart writes and removes a real HKCU Run value") {
    auto backend = MakeWin32RegistryBackend();
    const std::wstring value_name = L"dsh-petNG-selftest-" + std::to_wstring(::GetCurrentProcessId());
    RegistryCleanup cleanup{backend, value_name};

    AutoStart autostart(backend, value_name, std::filesystem::path(L"C:/selftest/dsh-pet-ng.exe"));
    std::string error;
    const bool enabled = autostart.SetEnabled(true, &error);
    INFO("registry error: " << error);
    REQUIRE(enabled);

    AutoStartState state = autostart.Query();
    CHECK(state.enabled);
    CHECK(state.command.find(L"selftest") != std::wstring::npos);

    CHECK(autostart.SetEnabled(false, &error));
    state = autostart.Query();
    CHECK_FALSE(state.enabled);
    CHECK(state.command.empty());
}
