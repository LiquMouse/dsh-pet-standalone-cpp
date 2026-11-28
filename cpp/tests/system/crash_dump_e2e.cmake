# 运行 dsh_crash_probe（预期崩溃），确认 crash-*.dmp 生成且能被清理。
if(NOT DEFINED PROBE OR NOT DEFINED DIR)
    message(FATAL_ERROR "crash_dump_e2e.cmake needs -DPROBE=<exe> -DDIR=<dir>")
endif()

file(REMOVE_RECURSE "${DIR}")
file(MAKE_DIRECTORY "${DIR}")

execute_process(COMMAND "${PROBE}" "${DIR}" RESULT_VARIABLE probe_result)
message(STATUS "probe exit: ${probe_result} (a crash exit code is expected)")

file(GLOB dumps "${DIR}/crash-*.dmp")
list(LENGTH dumps dump_count)
if(dump_count LESS 1)
    message(FATAL_ERROR "crash handler produced no dump in ${DIR}")
endif()
if(dump_count GREATER 1)
    message(FATAL_ERROR "expected exactly one dump, got ${dump_count}: ${dumps}")
endif()

list(GET dumps 0 dump_file)
file(SIZE "${dump_file}" dump_size)
if(dump_size LESS 1)
    message(FATAL_ERROR "crash dump is empty: ${dump_file}")
endif()

file(REMOVE_RECURSE "${DIR}")
if(EXISTS "${DIR}")
    message(FATAL_ERROR "failed to clean crash dump directory ${DIR}")
endif()

message(STATUS "crash dump OK: ${dump_file} (${dump_size} bytes), cleaned up")
