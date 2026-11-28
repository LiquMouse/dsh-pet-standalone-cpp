# M5 行为与物理单测（Catch2）。显式列源文件，不用通配：新增文件必须显式登记。
# 测试用例名一律 ASCII（catch_discover_tests 在 CP936 argv 下会把中文名变成乱码，
# ctest 报 “No test cases matched”）；中文说明写在注释里。
if(NOT TARGET Catch2::Catch2WithMain)
  find_package(Catch2 CONFIG REQUIRED)
endif()

add_executable(dsh_behavior_tests
  displays_test.cpp
  physics_test.cpp
  drive_test.cpp
  collision_test.cpp
  sleep_test.cpp
  parity_test.cpp)

target_link_libraries(dsh_behavior_tests PRIVATE
  Catch2::Catch2WithMain
  dsh_behavior)

dsh_apply_warnings(dsh_behavior_tests)
set_target_properties(dsh_behavior_tests PROPERTIES FOLDER "tests")

include(Catch)
catch_discover_tests(dsh_behavior_tests)
