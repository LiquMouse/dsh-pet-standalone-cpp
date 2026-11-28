# pet/anim 模块：动态 WebP 解码器 + 动画选择/播放状态机（M4b）。
# 只依赖 libwebp（demux + 核心）与 CRT；不碰 HWND / D3D / 配置解析——
# 合成与 Present 在 overlay/platform，配置合并由 host 负责，本模块只吃纯数据结构。
find_package(WebP CONFIG REQUIRED)

dsh_add_module(anim
  SOURCES
    src/anim_decoder.cpp
    src/anim_playlist.cpp
    src/anim_bench.cpp
  DEPENDS
    WebP::webpdemux
    WebP::webp)

# psapi（K32GetProcessMemoryInfo）用于基准的私有工作集采样。
if(WIN32)
  target_link_libraries(dsh_anim PRIVATE psapi)
endif()

# 开发期基准入口：scripts/bench-anim.ps1 可以直接拿它当 -Exe。
add_executable(dsh_anim_bench bench/anim_bench_main.cpp)
target_link_libraries(dsh_anim_bench PRIVATE dsh_anim)
dsh_apply_warnings(dsh_anim_bench)
set_target_properties(dsh_anim_bench PROPERTIES FOLDER "modules/anim")

if(DSH_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/anim/CMakeLists.txt")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/anim"
                   "${CMAKE_BINARY_DIR}/tests/anim")
endif()
