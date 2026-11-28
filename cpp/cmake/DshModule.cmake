# 模块静态库约定。
#
# 每个模块（common/host/platform/pet/ui/system）在自己的 CMakeLists.txt 里调用：
#
#     dsh_add_module(<name> SOURCES <files...> [DEPENDS <targets...>])
#
# 函数创建 STATIC 库 dsh_<name>，公开 include/<模块根>、C++20 与 dsh_project，
# 并把 target 追加到全局属性 DSH_MODULE_TARGETS，顶层收集后交给 app 链接。
function(dsh_add_module name)
    cmake_parse_arguments(DSH "" "" "SOURCES;DEPENDS" ${ARGN})

    if(NOT DSH_SOURCES)
        message(FATAL_ERROR "dsh_add_module(${name}): 必须提供 SOURCES")
    endif()
    if(TARGET dsh_${name})
        message(FATAL_ERROR "dsh_add_module(${name}): target dsh_${name} 已存在")
    endif()

    add_library(dsh_${name} STATIC ${DSH_SOURCES})
    add_library(dsh::${name} ALIAS dsh_${name})

    target_link_libraries(dsh_${name} PUBLIC dsh_project ${DSH_DEPENDS})
    target_include_directories(dsh_${name} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(dsh_${name} PUBLIC cxx_std_20)
    dsh_apply_warnings(dsh_${name})

    set_target_properties(dsh_${name} PROPERTIES
        FOLDER "modules/${name}"
        PROJECT_LABEL "dsh ${name}")

    set_property(GLOBAL APPEND PROPERTY DSH_MODULE_TARGETS dsh_${name})
endfunction()
