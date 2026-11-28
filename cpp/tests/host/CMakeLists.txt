# host 模块单测（Catch2）。测试名一律 ASCII：catch_discover_tests 在 CP936 argv 下会把中文名弄成乱码。
find_package(Catch2 CONFIG REQUIRED)

add_executable(dsh_host_tests
  test_state_store.cpp
  test_work_status.cpp
  test_config_store.cpp
  test_assets.cpp
  test_router.cpp
  test_memory_secret.cpp
  test_http_host.cpp
  test_host_app.cpp
)

target_link_libraries(dsh_host_tests PRIVATE dsh_host Catch2::Catch2WithMain)
if(MSVC)
  target_compile_options(dsh_host_tests PRIVATE /utf-8)
endif()
target_compile_definitions(dsh_host_tests PRIVATE
  DSH_HOST_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../..")

add_test(NAME dsh_host_tests COMMAND dsh_host_tests)
