# app 模块的纯逻辑单测（几何/布局）。测试名必须 ASCII：catch_discover_tests 在 CP936 下会把中文名乱码。
add_executable(dsh_app_tests pet_layout_test.cpp data_migration_test.cpp)
target_link_libraries(dsh_app_tests PRIVATE dsh_project dsh_app_core Catch2::Catch2WithMain)
dsh_apply_warnings(dsh_app_tests)
include(Catch)
catch_discover_tests(dsh_app_tests)