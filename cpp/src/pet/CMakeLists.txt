# pet 模块（M4b 动画管线 / M5 行为与物理 / 覆盖层几何）
# 顶层 cpp/CMakeLists.txt 只按 src/<module>/CMakeLists.txt 纳管模块；模块内部再按子目录纳管：
# 子目录里有自己的 CMakeLists.txt 就 add_subdirectory（并行开发时缺的目录不阻塞配置，
# 新增子目录（anim / overlay / …）不需要回来改这个文件）。

# 顶层直到文件末尾才 enable_testing()，而本目录在那之前就被 add_subdirectory 了——
# 于是本目录（及其下）不会生成 CTestTestfile.cmake，模块自带的 tests/ 就进不了 ctest 列表。
# 这里补一次（enable_testing 可重复调用，幂等），让 src/pet -> <子模块> -> tests/<name> 的
# 目录链被 CTest 遍历到。
if(DSH_BUILD_TESTS)
  enable_testing()
endif()

file(GLOB pet_subdirs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/*")
foreach(sub IN LISTS pet_subdirs)
  if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/${sub}"
     AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${sub}/CMakeLists.txt")
    add_subdirectory("${sub}")
  endif()
endforeach()
