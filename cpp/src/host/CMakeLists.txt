# host 模块：HTTP 宿主与领域模型（M2）。
# 由顶层 cpp/CMakeLists.txt 按“存在即纳管”自动 add_subdirectory；用 dsh_add_module 建 dsh_host 并登记。

find_package(nlohmann_json CONFIG REQUIRED)
find_package(httplib CONFIG REQUIRED)

dsh_add_module(host
  SOURCES
    utf8.cpp
    paths.cpp
    jsonc.cpp
    state_store.cpp
    work_status.cpp
    work_status_publisher.cpp
    config_store.cpp
    memory_store.cpp
    secret_store.cpp
    assets.cpp
    app_settings.cpp
    balance_client.cpp
    pet_services.cpp
    router.cpp
    http_host.cpp
    host_app.cpp
  DEPENDS
    nlohmann_json::nlohmann_json
    httplib::httplib
)

target_include_directories(dsh_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(WIN32)
  target_link_libraries(dsh_host PUBLIC crypt32 advapi32 winhttp)
endif()

# 源文件是 UTF-8（含中文注释与文案）：不显式声明时 MSVC 按系统代码页（CP936）读，
# 会误判字符串边界（C1057）并丢字符（C4819）。PUBLIC 让测试与 app 两个目标一并继承。
if(MSVC)
  target_compile_options(dsh_host PUBLIC /utf-8)
endif()

if(DSH_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/host/CMakeLists.txt")
  add_subdirectory(../../tests/host ${CMAKE_BINARY_DIR}/tests/host)
endif()
