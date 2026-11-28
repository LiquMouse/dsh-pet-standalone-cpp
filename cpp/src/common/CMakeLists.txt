dsh_add_module(common
    SOURCES
        src/utf8.cpp
        src/paths.cpp
        src/log.cpp
        src/version.cpp
    DEPENDS
        spdlog::spdlog)

# 构建配置名（Debug/Release/...）在配置期只有 VS 生成器提供 $<CONFIG>。
target_compile_definitions(dsh_common PRIVATE DSH_PET_NG_CONFIG_NAME="$<CONFIG>")
