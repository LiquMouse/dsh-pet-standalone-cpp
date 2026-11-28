# M1 smoke 测试：版本头、数据目录解析、UTF-8 转换。
# 额外挂一个真正跑 exe 的 CTest：--version 的输出与退出码必须对。
if(NOT TARGET Catch2::Catch2WithMain)
    find_package(Catch2 CONFIG REQUIRED)
endif()

add_executable(dsh_smoke_tests
    version_and_paths_test.cpp)

target_link_libraries(dsh_smoke_tests PRIVATE
    Catch2::Catch2WithMain
    dsh_common)

dsh_apply_warnings(dsh_smoke_tests)
set_target_properties(dsh_smoke_tests PROPERTIES FOLDER "tests")

include(Catch)
catch_discover_tests(dsh_smoke_tests)

if(TARGET dsh-pet-ng)
    add_test(NAME "cli/version" COMMAND $<TARGET_FILE:dsh-pet-ng> --version)
    set_tests_properties("cli/version" PROPERTIES
        PASS_REGULAR_EXPRESSION "dsh-pet-ng 2\\.0\\.0"
        FAIL_REGULAR_EXPRESSION "error")

    add_test(NAME "cli/help" COMMAND $<TARGET_FILE:dsh-pet-ng> --help)
    set_tests_properties("cli/help" PROPERTIES
        PASS_REGULAR_EXPRESSION "--data-dir"
        FAIL_REGULAR_EXPRESSION "error")
endif()
