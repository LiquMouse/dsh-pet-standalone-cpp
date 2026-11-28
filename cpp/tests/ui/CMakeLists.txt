# ui 纯逻辑单测：配置 JSON <-> 控件值映射、字段校验、聊天历史截断、托盘菜单生成、主题度量。
# 测试名必须 ASCII（曾踩过 CP936 源码编码坑）。
if(NOT TARGET Catch2::Catch2WithMain)
    find_package(Catch2 CONFIG REQUIRED)
endif()

add_executable(dsh_ui_tests
    settings_model_test.cpp
    chat_history_test.cpp
    tray_menu_test.cpp
    theme_test.cpp)

target_link_libraries(dsh_ui_tests PRIVATE
    Catch2::Catch2WithMain
    dsh_ui)

dsh_apply_warnings(dsh_ui_tests)
set_target_properties(dsh_ui_tests PROPERTIES FOLDER "tests")

include(Catch)
catch_discover_tests(dsh_ui_tests)
