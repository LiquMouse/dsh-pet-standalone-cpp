#include <windows.h>

#include <shellapi.h>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "dsh/system/toast.h"

using namespace dsh::system;

TEST_CASE("toast support starts at Windows 10 build 17763") {
    CHECK(IsToastBuildSupported(10, 0, 17763));
    CHECK(IsToastBuildSupported(10, 0, 19045));
    CHECK(IsToastBuildSupported(11, 0, 22000));
    CHECK_FALSE(IsToastBuildSupported(10, 0, 17762));
    CHECK_FALSE(IsToastBuildSupported(6, 3, 9600));
}

TEST_CASE("toast capability matches the real OS build") {
    const unsigned build = WindowsBuildNumber();
    REQUIRE(build > 0);

    const ToastCapability capability = DetectToastCapability();
    CHECK(capability.available == IsToastBuildSupported(10, 0, build));
    if (capability.available) {
        CHECK(capability.mechanism == "tray-balloon");
        CHECK_FALSE(capability.limitation.empty());
    } else {
        CHECK(capability.mechanism == "none");
    }

    std::string error;
    CHECK_FALSE(ShowTrayBubble(nullptr, 1, nullptr, L"t", L"x", NIIF_INFO, &error));
    CHECK_FALSE(error.empty());
}
