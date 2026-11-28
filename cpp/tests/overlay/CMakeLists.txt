# pet/overlay 的单测（Catch2）。测试名一律 ASCII（catch_discover_tests 在 CP936 argv 下会把中文名弄成乱码）。
# 纯逻辑用例（文本/气泡/菜单/提示/几何）不需要窗口与 GPU：D2D 软件渲染目标只在 frame_composer_test 里用。
if(NOT TARGET Catch2::Catch2WithMain)
  find_package(Catch2 CONFIG REQUIRED)
endif()

add_executable(dsh_overlay_tests
  overlay_metrics_test.cpp
  text_layout_test.cpp
  bubble_layout_test.cpp
  menu_layout_test.cpp
  tooltip_layout_test.cpp
  compose_geometry_test.cpp
  frame_composer_test.cpp)

target_link_libraries(dsh_overlay_tests PRIVATE
  Catch2::Catch2WithMain
  dsh_overlay)

dsh_apply_warnings(dsh_overlay_tests)
set_target_properties(dsh_overlay_tests PROPERTIES FOLDER "tests")

include(Catch)
catch_discover_tests(dsh_overlay_tests)
