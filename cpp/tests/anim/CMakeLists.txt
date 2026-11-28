# M4b 动画模块单测（Catch2）。显式列源文件，不用通配。
# 用例名一律 ASCII（catch_discover_tests 在 CP936 argv 下会把中文名变成乱码）。
if(NOT TARGET Catch2::Catch2WithMain)
  find_package(Catch2 CONFIG REQUIRED)
endif()
find_package(WebP CONFIG REQUIRED)

add_executable(dsh_anim_tests
  decoder_test.cpp
  playlist_test.cpp)

target_link_libraries(dsh_anim_tests PRIVATE
  Catch2::Catch2WithMain
  dsh_anim
  WebP::libwebpmux   # 夹具用 WebPAnimEncoder 现场生成动画
  WebP::webp)

# 真实素材抽检用：仓库里的 assets/webp（缺失时用例自动跳过）。
target_compile_definitions(dsh_anim_tests PRIVATE
  DSH_ANIM_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../../assets/webp")

dsh_apply_warnings(dsh_anim_tests)
set_target_properties(dsh_anim_tests PROPERTIES FOLDER "tests")

include(Catch)
catch_discover_tests(dsh_anim_tests)
