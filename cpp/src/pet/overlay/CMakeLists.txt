# pet/overlay 模块（M5b/M6b）：宠物帧缩放 + 气泡 + 浮动菜单 + 悬浮提示 → 窗口等大的预乘 BGRA 画布。
#
# 依赖关系：只依赖 platform 的纯类型（Rect/Point）与 Win32 的 D2D/DWrite/WIC；
# 不依赖 anim（帧由外部按指针传入）也不依赖 app（几何由调用方算好传入）。
dsh_add_module(overlay
    SOURCES
        src/overlay_metrics.cpp
        src/text_layout.cpp
        src/bubble_layout.cpp
        src/menu_layout.cpp
        src/tooltip_layout.cpp
        src/compose_geometry.cpp
        src/frame_composer.cpp
    DEPENDS
        dsh_platform
        d2d1
        dwrite
        windowscodecs
        ole32
        uuid
        user32)

# 单测挂在自己目录下（与 pet/behavior 同一约定：顶层只挂 smoke + 各模块自挂的 tests/<module>）。
if(DSH_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/overlay/CMakeLists.txt")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/overlay"
                   "${CMAKE_BINARY_DIR}/tests/overlay")
endif()

# 验收工装（默认关闭）：真实 OverlayWindow 上合成「宠物帧 + 气泡 + 菜单」并截图。
# 只在人工验收时打开：cmake --preset windows-x64 -DDSH_BUILD_OVERLAY_DEMO=ON
option(DSH_BUILD_OVERLAY_DEMO "Build the overlay composition demo harness" OFF)
if(DSH_BUILD_OVERLAY_DEMO)
    add_executable(dsh-pet-overlay-demo demo/overlay_demo.cpp)
    target_link_libraries(dsh-pet-overlay-demo PRIVATE dsh_project dsh_overlay dsh_platform)
    find_package(WebP CONFIG REQUIRED)
    if(TARGET WebP::webpdemux)
        target_link_libraries(dsh-pet-overlay-demo PRIVATE WebP::webpdemux WebP::webp)
        target_compile_definitions(dsh-pet-overlay-demo PRIVATE DSH_OVERLAY_DEMO_WEBP=1)
    endif()
    dsh_apply_warnings(dsh-pet-overlay-demo)
    set_target_properties(dsh-pet-overlay-demo PROPERTIES
        FOLDER "spike"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
        PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
