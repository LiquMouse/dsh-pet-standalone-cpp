#include "dsh/system/shutdown_hooks.h"

#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace dsh::system;

TEST_CASE("shutdown hooks run in reverse registration order exactly once") {
    ShutdownHooks hooks;
    std::vector<int> order;
    hooks.Register("first", [&order]() { order.push_back(1); });
    hooks.Register("second", [&order]() { order.push_back(2); });
    hooks.Register("third", [&order]() { order.push_back(3); });
    CHECK(hooks.size() == 3);

    hooks.RunAll();
    CHECK(order == std::vector<int>{3, 2, 1});
    CHECK(hooks.HasRun());
    CHECK(hooks.size() == 0);

    hooks.RunAll();
    CHECK(order == std::vector<int>{3, 2, 1});
}

TEST_CASE("shutdown hooks can be unregistered and tolerate exceptions") {
    ShutdownHooks hooks;
    std::vector<std::string> order;
    const auto keep = hooks.Register("keep", [&order]() { order.push_back("keep"); });
    hooks.Register("boom", []() { throw std::runtime_error("boom"); });
    const auto drop = hooks.Register("drop", [&order]() { order.push_back("drop"); });
    CHECK(hooks.Unregister(drop));
    CHECK_FALSE(hooks.Unregister(drop));
    CHECK(keep != 0);

    hooks.RunAll();
    CHECK(order == std::vector<std::string>{"keep"});
}

TEST_CASE("scoped shutdown hook removes itself on destruction") {
    ShutdownHooks hooks;
    {
        ScopedShutdownHook scoped(hooks, "scoped", []() {});
        CHECK(hooks.size() == 1);
    }
    CHECK(hooks.size() == 0);

    hooks.Register("kept", []() {});
    hooks.Clear();
    CHECK(hooks.size() == 0);
}
