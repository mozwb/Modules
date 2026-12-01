cmake_minimum_required(VERSION 3.20)
project(XYTrace LANGUAGES CXX)

# ╔══════════════════════════════════════════════════════════════════╗
# ║  一个通用的函数调用树追踪工具                                    ║
# ║                                                                  ║
# ║  自带示例：  ./bin/TraceExample                                  ║
# ║  加自己的测试：在 bench/ 里放 .cpp，然后用                        ║
# ║      xy_trace_add(目标名 bench/你的文件.cpp)                     ║
# ╚══════════════════════════════════════════════════════════════════╝

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin")

# 追踪构建必须关优化：-O2/-O3 会把小函数内联掉，树里看不到它们
set(XY_TRACE_OPT "-O0")

set(XY_TRACE_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/trace/cmake/gen_symbols.cmake")

# ── 找工具链（nm 生成符号表，addr2line 生成源码位置）────────────────
get_filename_component(XY_COMPILER_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)

find_program(XY_NM_EXECUTABLE nm HINTS "${XY_COMPILER_DIR}" NO_DEFAULT_PATH)
if(NOT XY_NM_EXECUTABLE)
    find_program(XY_NM_EXECUTABLE nm)
endif()

find_program(XY_ADDR2LINE_EXECUTABLE addr2line HINTS "${XY_COMPILER_DIR}" NO_DEFAULT_PATH)
if(NOT XY_ADDR2LINE_EXECUTABLE)
    find_program(XY_ADDR2LINE_EXECUTABLE addr2line)
endif()

# ── 内部：开插桩 ───────────────────────────────────────────────────
function(xy_trace_instrument target)
    set(_exclude "/include/c++/,/lib/gcc/")
    set(_sys_include "${XY_COMPILER_DIR}/../x86_64-w64-mingw32/include")
    if(EXISTS "${_sys_include}")
        string(APPEND _exclude ",${_sys_include}")
    endif()

    target_compile_options(${target} PRIVATE
        -finstrument-functions
        ${XY_TRACE_OPT}
        -g
        "-finstrument-functions-exclude-file-list=${_exclude}")

    if(XY_ADDR2LINE_EXECUTABLE)
        target_compile_definitions(${target} PRIVATE
            XY_TRACE_ADDR2LINE="${XY_ADDR2LINE_EXECUTABLE}")
    endif()
endfunction()

# ── 内部：生成符号表 ───────────────────────────────────────────────
function(xy_trace_symbols target)
    if(NOT XY_NM_EXECUTABLE)
        message(WARNING "找不到 nm，${target} 不会生成符号表")
        return()
    endif()

    target_compile_definitions(${target} PRIVATE
        XY_TRACE_SYMBOLS_FILE="${target}.symbols.txt")

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            -DNM=${XY_NM_EXECUTABLE}
            -DEXE=$<TARGET_FILE:${target}>
            -DOUT=$<TARGET_FILE_DIR:${target}>/${target}.symbols.txt
            -P "${XY_TRACE_SCRIPT}"
        COMMENT "生成 ${target} 的符号表")
endfunction()

# ── 对外只露这一个 ─────────────────────────────────────────────────
#   xy_trace_add(名字 源文件...)
#
# 想追踪别的代码，把源文件一起列进来（它们会在本目标里被插桩）：
#   xy_trace_add(MyTest bench/my_test.cpp ../src/foo.cpp ../src/bar.cpp)
# 需要的头文件用 target_include_directories(MyTest PRIVATE ...) 加。
function(xy_trace_add name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE xy_trace)
    xy_trace_instrument(${name})
    xy_trace_symbols(${name})
endfunction()

# ── 追踪库 ─────────────────────────────────────────────────────────
add_subdirectory(trace)

# ── 自带示例 ───────────────────────────────────────────────────────
xy_trace_add(TraceExample bench/example.cpp)
