# pet/behavior 模块：宠物行为与物理（M5）——**纯逻辑**，不依赖 HWND / D3D / Win32。
# 移植来源：src/shared/physics.ts、displays.ts、motion.ts、drive-loops.ts、drive.ts
# 与 src/desktop/sprite.js / events.js 的睡眠-吵醒状态机；语义对照见 docs/behavior-port.md。

dsh_add_module(behavior
  SOURCES
    src/displays.cpp
    src/physics.cpp
    src/motion.cpp
    src/drive.cpp
    src/collision.cpp
    src/sleep.cpp)

# 单测：顶层只挂 tests/smoke 与各模块自己挂的 tests/<module>（与 host 模块同一约定）。
if(DSH_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/behavior/CMakeLists.txt")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/behavior"
                   "${CMAKE_BINARY_DIR}/tests/behavior")
endif()
