# platform 纯逻辑单测：命中测试、DPI/多屏几何换算、置顶看门狗判定。
# 这三块都不碰 Win32，所以可以在任意机器上跑（不需要桌面会话）。
if(NOT TARGET Catch2::Catch2WithMain)
    find_package(Catch2 CONFIG REQUIRED)
endif()

add_executable(dsh_platform_tests
    hit_tester_test.cpp
    dpi_geometry_test.cpp
    topmost_watchdog_test.cpp)

target_link_libraries(dsh_platform_tests PRIVATE
    Catch2::Catch2WithMain
    dsh_platform)

dsh_apply_warnings(dsh_platform_tests)
set_target_properties(dsh_platform_tests PROPERTIES FOLDER "tests")

include(Catch)
catch_discover_tests(dsh_platform_tests)
