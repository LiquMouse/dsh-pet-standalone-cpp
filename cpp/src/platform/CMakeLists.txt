# platform 模块：Win32 窗口层 + DirectComposition + D3D11/D2D + DPI 与命中测试的纯逻辑。
#
# 交付面（EXECPLAN M3）：
#   dpi_geometry    多屏/DPI 换算的纯逻辑（无 Win32，可单测）
#   hit_tester      逐像素命中判定的纯逻辑（无 Win32，可单测）
#   topmost_watchdog 置顶看门狗判定（纯逻辑，可单测）
#   overlay_window  透明宠物窗（WS_EX_NOREDIRECTIONBITMAP + DComp + 预乘 alpha + WM_NCHITTEST）
dsh_add_module(platform
    SOURCES
        src/dpi_geometry.cpp
        src/hit_tester.cpp
        src/topmost_watchdog.cpp
        src/overlay_window.cpp
    DEPENDS
        d3d11
        dxgi
        dcomp
        d2d1
        windowscodecs
        shcore
        user32
        gdi32
        ole32
        uuid)

# M3 的实测工装（spike）。默认不构建，避免把验收工装打进产品构建：
#   cmake --preset windows-x64 -DDSH_BUILD_SPIKE=ON
option(DSH_BUILD_SPIKE "Build the M3 DirectComposition spike harness" OFF)
if(DSH_BUILD_SPIKE)
    # 只有 spike 工装需要 libwebp（用真实 assets/webp 首帧验命中/穿透），platform 模块本身不依赖解码器。
    find_package(WebP CONFIG REQUIRED)
    add_executable(dsh-pet-dcomp-spike spike/spike_main.cpp)
    target_link_libraries(dsh-pet-dcomp-spike PRIVATE dsh_project dsh_platform WebP::webp
        WebP::webpdemux)
    dsh_apply_warnings(dsh-pet-dcomp-spike)
    set_target_properties(dsh-pet-dcomp-spike PROPERTIES
        FOLDER "spike"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
        PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
