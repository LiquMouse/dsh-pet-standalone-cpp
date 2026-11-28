# M7 系统集成单测：自启命令行/注册表、更新检查（含本地回环 WinHTTP）、崩溃 dump 保留策略、
# 退出 hook 顺序、Toast 能力判定、唤醒路由。
if(NOT TARGET Catch2::Catch2WithMain)
    find_package(Catch2 CONFIG REQUIRED)
endif()

add_executable(dsh_system_tests
    autostart_test.cpp
    update_check_test.cpp
    crash_dump_test.cpp
    shutdown_hooks_test.cpp
    toast_test.cpp
    wake_test.cpp)

target_link_libraries(dsh_system_tests PRIVATE
    Catch2::Catch2WithMain
    dsh_system)

# 回环更新检查测试用 httplib 起一个本地 HTTP 服务。
if(TARGET httplib::httplib)
    target_link_libraries(dsh_system_tests PRIVATE httplib::httplib)
    target_compile_definitions(dsh_system_tests PRIVATE DSH_SYSTEM_HAVE_HTTPLIB=1)
endif()

dsh_apply_warnings(dsh_system_tests)
set_target_properties(dsh_system_tests PROPERTIES FOLDER "tests")

include(Catch)
catch_discover_tests(dsh_system_tests)

# 崩溃 dump 端到端：真的让一个测试进程崩一次，确认 dump 生成后再清理。
add_executable(dsh_crash_probe crash_probe.cpp)
target_link_libraries(dsh_crash_probe PRIVATE dsh_system)
dsh_apply_warnings(dsh_crash_probe)
set_target_properties(dsh_crash_probe PROPERTIES FOLDER "tests")

add_test(NAME "system/crash-dump-end-to-end"
         COMMAND ${CMAKE_COMMAND}
                 -DPROBE=$<TARGET_FILE:dsh_crash_probe>
                 -DDIR=${CMAKE_CURRENT_BINARY_DIR}/crash-e2e
                 -P "${CMAKE_CURRENT_SOURCE_DIR}/crash_dump_e2e.cmake")
set_tests_properties("system/crash-dump-end-to-end" PROPERTIES LABELS "system")
