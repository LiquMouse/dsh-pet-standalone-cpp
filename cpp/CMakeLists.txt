cmake_minimum_required(VERSION 3.28)

project(dsh-pet-ng VERSION 2.0.0 LANGUAGES CXX)

# 目标平台固定：Windows 10 1809+ x64 / MSVC / C++20。
# 这里只允许 MSVC；clang-cl 与 MinGW 未经验证，宁可明确失败也不要产出半成品。
if(NOT MSVC)
    message(FATAL_ERROR
        "dsh-pet-ng 2.x 只支持 MSVC（Visual Studio 2022）。"
        "当前编译器：${CMAKE_CXX_COMPILER_ID}。"
        "请使用 cpp/CMakePresets.json 的 windows-x64 preset 配置。")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# UTF-8 源文件、Windows 宽字符 API 与 NOMINMAX 是全局约定：
# 所有模块都用 wchar_t 调 Win32，再在边界处转 UTF-8。
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(DshModule)
include(CompilerWarnings)

option(DSH_BUILD_TESTS "Build the C++ unit tests (requires Catch2 from the vcpkg manifest)" ON)
option(DSH_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# enable_testing() 必须在任何 add_subdirectory 之前：src/app、src/host 会在自己的目录里
# add_subdirectory(tests/...) 给 catch_discover_tests 用；如果 enable_testing 晚于这些目录，
# 它们的测试不会生成 CTestTestfile（表现为 ctest -N 看不到 app/host 用例）。
if(DSH_BUILD_TESTS)
    enable_testing()
endif()

# ---------------------------------------------------------------------------
# 编译期版本信息
# ---------------------------------------------------------------------------
# 版本号只有一个来源：上面的 project(... VERSION ...)。它被注入到生成的
# <dsh/common/version_generated.h>，再由 dsh/common/version.cpp 暴露成 API。
set(DSH_PET_NG_GIT_REV "unknown")
find_package(Git QUIET)
if(Git_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}/.." rev-parse --short HEAD
        RESULT_VARIABLE DSH_GIT_RESULT
        OUTPUT_VARIABLE DSH_GIT_OUTPUT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(DSH_GIT_RESULT EQUAL 0 AND DSH_GIT_OUTPUT)
        set(DSH_PET_NG_GIT_REV "${DSH_GIT_OUTPUT}")
    endif()
endif()
message(STATUS "dsh-pet-ng version: ${PROJECT_VERSION} (git ${DSH_PET_NG_GIT_REV})")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/dsh-pet-ng-version.h.in"
    "${CMAKE_BINARY_DIR}/generated/dsh/common/version_generated.h"
    @ONLY)

# 所有模块共享的编译设置（生成头所在的 include 根 + C++20）。
add_library(dsh_project INTERFACE)
target_include_directories(dsh_project INTERFACE "${CMAKE_BINARY_DIR}/generated")
target_compile_features(dsh_project INTERFACE cxx_std_20)

# ---------------------------------------------------------------------------
# 第三方依赖（vcpkg manifest：cpp/vcpkg.json）
# ---------------------------------------------------------------------------
# M1 只硬依赖 spdlog（日志）；其余库属于后续里程碑，缺失时只报告状态，
# 不阻塞骨架构建。测试依赖 Catch2，只在 DSH_BUILD_TESTS=ON 时要求。
find_package(spdlog CONFIG QUIET)
if(NOT spdlog_FOUND)
    message(FATAL_ERROR
        "找不到 spdlog。dsh-pet-ng 通过 vcpkg manifest 提供依赖：\n"
        "  1) 用 preset 配置：cmake --preset windows-x64（需要 VCPKG_ROOT）\n"
        "  2) 或设置 VCPKG_ROOT 并传入 -DCMAKE_TOOLCHAIN_FILE=$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake\n"
        "详见 docs/build.md。")
endif()

find_package(WebP CONFIG QUIET)
find_package(nlohmann_json CONFIG QUIET)
find_package(httplib CONFIG QUIET)

foreach(dep spdlog WebP nlohmann_json httplib)
    if(${dep}_FOUND)
        message(STATUS "third-party: ${dep} found")
    else()
        message(STATUS "third-party: ${dep} not found (only needed by later milestones)")
    endif()
endforeach()

if(DSH_BUILD_TESTS)
    find_package(Catch2 CONFIG QUIET)
    if(NOT Catch2_FOUND)
        message(FATAL_ERROR
            "DSH_BUILD_TESTS=ON 但找不到 Catch2。\n"
            "用 vcpkg manifest 配置（见 docs/build.md），或加 -DDSH_BUILD_TESTS=OFF 只构建应用。")
    endif()
endif()

# ---------------------------------------------------------------------------
# 模块纳管：src/<module>/CMakeLists.txt 存在即纳入
# ---------------------------------------------------------------------------
# 模块顺序固定；app 最后加入，这样 DSH_MODULE_TARGETS 已经收集齐所有静态库。
set(DSH_MODULE_NAMES common app host platform pet ui system)
set(DSH_MODULE_DIRS "")
set(DSH_SKIPPED_MODULES "")

# 并行开发时某个模块可能还没写完（configure 会失败）。这里允许显式跳过：
#   cmake --preset windows-x64 -DDSH_SKIP_MODULES="host;platform"
# 或 set DSH_SKIP_MODULES=host 后跑 scripts/win-build.bat（脚本会自动透传）。
set(DSH_SKIP_MODULES "" CACHE STRING
    "Semicolon-separated module names to skip even when src/<name>/CMakeLists.txt exists")
if("app" IN_LIST DSH_SKIP_MODULES)
    message(FATAL_ERROR "app 模块是应用入口，不能跳过（DSH_SKIP_MODULES 里去掉 app）。")
endif()

foreach(module IN LISTS DSH_MODULE_NAMES)
    if((EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${module}/CMakeLists.txt")
       AND (NOT module STREQUAL "app"))
        if(module IN_LIST DSH_SKIP_MODULES)
            list(APPEND DSH_SKIPPED_MODULES "${module}")
        else()
            list(APPEND DSH_MODULE_DIRS "${module}")
        endif()
    endif()
endforeach()

foreach(module IN LISTS DSH_MODULE_DIRS)
    if(NOT module STREQUAL "app")
        add_subdirectory("src/${module}")
    endif()
endforeach()

get_property(DSH_MODULE_TARGETS GLOBAL PROPERTY DSH_MODULE_TARGETS)
list(LENGTH DSH_MODULE_DIRS DSH_MODULE_DIR_COUNT)
if(DSH_MODULE_DIR_COUNT EQUAL 0)
    message(FATAL_ERROR "src/ 下没有任何模块 CMakeLists.txt，工程骨架不完整。")
endif()
message(STATUS "dsh-pet-ng modules: ${DSH_MODULE_TARGETS}")
if(DSH_SKIPPED_MODULES)
    message(STATUS "dsh-pet-ng skipped modules (DSH_SKIP_MODULES): ${DSH_SKIPPED_MODULES}")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/CMakeLists.txt")
    add_subdirectory("src/app")
else()
    message(FATAL_ERROR "缺少 src/app/CMakeLists.txt：应用入口是骨架的必需部分。")
endif()

if(DSH_BUILD_TESTS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke/CMakeLists.txt")
        add_subdirectory("tests/smoke")
    else()
        message(FATAL_ERROR "DSH_BUILD_TESTS=ON 但 tests/smoke/CMakeLists.txt 不存在。")
    endif()

    # 模块自带的测试目录也在这里纳管。注意 tests/host 由 src/host/CMakeLists.txt
    # 自己 add_subdirectory（M2 约定），顶层不要重复加入，否则同名 target/add_subdirectory 会冲突。
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/platform/CMakeLists.txt")
        add_subdirectory("tests/platform")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/system/CMakeLists.txt")
        add_subdirectory("tests/system")
    endif()
endif()
