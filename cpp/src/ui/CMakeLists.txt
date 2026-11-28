# ui 模块：不透明原生控件界面（M6）——设置窗 / 聊天窗 / 托盘菜单。
#
# 只依赖 common（UTF-8 与版本信息）与 nlohmann_json（JSON 字符串进出），
# **不依赖 host**：与宿主之间只有 include/dsh/ui/backend.h 里的抽象类。
find_package(nlohmann_json CONFIG REQUIRED)

dsh_add_module(ui
    SOURCES
        src/model.cpp
        src/theme.cpp
        src/win_util.cpp
        src/null_backend.cpp
        src/settings_window.cpp
        src/chat_window.cpp
        src/tray_icon.cpp
        src/demo.cpp
    DEPENDS
        dsh_common
        nlohmann_json::nlohmann_json)

target_link_libraries(dsh_ui PUBLIC comctl32 uxtheme dwmapi imm32 shell32 shlwapi)

# 验收/开发用入口（产品构建默认不带）。DSH_BUILD_TOOLS 由本文件定义；顶层若已定义则沿用顶层的值。
option(DSH_BUILD_TOOLS "Build developer/acceptance tools (ui demo, ...)" OFF)
if(DSH_BUILD_TOOLS)
    add_executable(dsh-ui-demo WIN32 src/demo_main.cpp)
    target_link_libraries(dsh-ui-demo PRIVATE dsh_project dsh_ui)
    dsh_apply_warnings(dsh-ui-demo)
    set_target_properties(dsh-ui-demo PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
        PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        FOLDER "tools")
    message(STATUS "ui: dsh-ui-demo.exe enabled (DSH_BUILD_TOOLS=ON)")
endif()

if(DSH_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/ui/CMakeLists.txt")
    add_subdirectory(../../tests/ui ${CMAKE_BINARY_DIR}/tests/ui)
endif()
