# 应用入口：win32 GUI 子系统（wWinMain）。M1 只做参数、数据目录、日志、单实例与生命周期骨架。
add_executable(dsh-pet-ng WIN32
    src/main.cpp
    src/app.cpp
    src/args.cpp
    src/single_instance.cpp)

if(NOT DSH_MODULE_TARGETS)
    message(FATAL_ERROR "DSH_MODULE_TARGETS 为空：app 没有可链接的模块库。")
endif()

target_link_libraries(dsh-pet-ng PRIVATE
    dsh_project
    ${DSH_MODULE_TARGETS}
    shell32   # CommandLineToArgvW
)

# app 的公开头在 include/ 下（<dsh/app/...>），target 自己也要能找到。
target_include_directories(dsh-pet-ng PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")

dsh_apply_warnings(dsh-pet-ng)

# VS 多配置生成器默认把 exe 放到 <binaryDir>/<Config>/；验收与脚本约定
# build/windows-x64/dsh-pet-ng.exe，所以显式压平到 binaryDir（Debug/Release 共用，
# 后构建的配置覆盖前一个，开发机上足够；发布产物由 M8 打包流程另存）。
set_target_properties(dsh-pet-ng PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/..")
