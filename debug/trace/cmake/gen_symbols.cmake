# 由 CMake POST_BUILD 调用：
#   cmake -DNM=<nm路径> -DEXE=<exe路径> -DOUT=<symbols.txt路径> -P gen_symbols.cmake
#
# 生成格式：地址 类型 名字（nm 默认格式，名字未 demangle，运行时再解）

execute_process(
    COMMAND "${NM}" --defined-only "${EXE}"
    OUTPUT_FILE "${OUT}"
    RESULT_VARIABLE result
    ERROR_VARIABLE error)

if(NOT result EQUAL 0)
    message(WARNING "nm 失败（${result}）：${error}")
endif()
