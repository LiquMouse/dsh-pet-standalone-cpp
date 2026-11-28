# 统一的编译告警等级。只作用于本项目 target，不碰第三方头文件所属的导入 target。
function(dsh_apply_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE
            /W4
            /permissive-
            /utf-8
            /EHsc
            /Zc:__cplusplus
            /Zc:preprocessor
            $<$<BOOL:${DSH_WARNINGS_AS_ERRORS}>:/WX>)
    endif()
endfunction()
