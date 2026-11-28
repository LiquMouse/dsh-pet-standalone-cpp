#include "dsh/system/wake.h"

#include <string>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::system;

TEST_CASE("wake router forwards to the installed handler") {
    WakeRouter router;
    CHECK_FALSE(router.HasHandler());

    int calls = 0;
    router.RequestWake();  // 没有 handler 时安全忽略
    CHECK(calls == 0);

    router.SetHandler([&calls]() { ++calls; });
    CHECK(router.HasHandler());
    router.RequestWake();
    CHECK(calls == 1);

    router.SetHandler([&calls]() { calls += 10; });
    router.RequestWake();
    CHECK(calls == 11);
}
