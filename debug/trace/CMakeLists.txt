# 追踪库本体：钩子 + 符号表 + 树重建
# 对外只暴露 include/ 下的两个头

add_library(xy_trace STATIC
    src/trace.cpp
    src/trace_hooks.cpp
)

target_include_directories(xy_trace PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

# 铁律：钩子和打印逻辑不能自己被插桩，
# 否则钩子里的 printf 也被插桩 → 钩子 → printf → 钩子 → 栈溢出。
set_source_files_properties(src/trace.cpp src/trace_hooks.cpp
    PROPERTIES COMPILE_OPTIONS "-fno-instrument-functions")
