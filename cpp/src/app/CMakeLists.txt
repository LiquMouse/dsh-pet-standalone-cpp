# 应用入口：win32 GUI 子系统（wWinMain）。M1 只做参数、数据目录、日志、单实例与生命周期骨架。
# 可单测的纯逻辑（窗口几何/布局）单独成库：exe 与 tests/app 都链接它，测试不需要拉起整个应用。
add_library(dsh_app_core STATIC
    src/pet_layout.cpp
    src/data_migration.cpp)

# 运动胶水依赖 behavior 纯物理层（dsh_behavior 由 pet 模块自动纳管）。
target_link_libraries(dsh_app_core PUBLIC dsh_behavior)
target_include_directories(dsh_app_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(dsh_app_core PUBLIC dsh_project dsh_platform)
dsh_apply_warnings(dsh_app_core)

add_executable(dsh-pet-ng WIN32
    src/main.cpp
    src/app.cpp
    src/args.cpp
    src/single_instance.cpp
    src/pet_runtime.cpp
    src/pet_animation.cpp
    src/pet_motion.cpp
    src/ui_backend.cpp)

if(NOT DSH_MODULE_TARGETS)
    message(FATAL_ERROR "DSH_MODULE_TARGETS 为空：app 没有可链接的模块库。")
endif()

target_link_libraries(dsh-pet-ng PRIVATE
    dsh_project
    dsh_app_core
    ${DSH_MODULE_TARGETS}
    shell32   # CommandLineToArgvW
    shcore    # GetDpiForMonitor（宠物窗口按屏缩放定位）
    psapi     # GetProcessMemoryInfo（--perf-probe 的资源读数）
    winmm     # timeBeginPeriod（perf probe 的 1ms 计时精度）
    user32
)

# app 的公开头在 include/ 下（<dsh/app/...>），target 自己也要能找到。
target_include_directories(dsh-pet-ng PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")

dsh_apply_warnings(dsh-pet-ng)

# host 模块由 protocol 成员实现，它的可启动入口 host_app.hpp 是集成开关：
# 头文件出现之前 app 仍能单独构建（M1 行为），出现后自动接线（M2 集成），
# 这样两名成员不会因为“谁先提交”互相卡住。
# 顶层 enable_testing() 在文件末尾，本目录在那之前被纳管；补一次（幂等）让 tests/app 进 ctest。
if(DSH_BUILD_TESTS)
    enable_testing()
endif()

if(DSH_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/app/CMakeLists.txt")
    add_subdirectory(../../tests/app ${CMAKE_BINARY_DIR}/tests/app)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../host/host_app.hpp")
    target_compile_definitions(dsh-pet-ng PRIVATE DSH_HAVE_HOST=1)
    message(STATUS "app: host integration enabled (host_app.hpp found)")
else()
    message(STATUS "app: host integration disabled (host_app.hpp not written yet)")
endif()

# VS 多配置生成器默认把 exe 放到 <binaryDir>/<Config>/；验收与脚本约定
# build/windows-x64/dsh-pet-ng.exe，所以显式压平到 binaryDir（Debug/Release 共用，
# 后构建的配置覆盖前一个，开发机上足够；发布产物由 M8 打包流程另存）。
set_target_properties(dsh-pet-ng PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/..")
