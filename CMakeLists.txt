cmake_minimum_required(VERSION 3.20)
project(X_Y LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)





if(WIN32)
add_compile_definitions(
    XY_PLATFORM_WINDOWS
)
endif()

include(CTest)

include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
set(XY_LOCAL_BOOST_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/build/_deps/xy_boost-src")
if(NOT FETCHCONTENT_SOURCE_DIR_XY_BOOST)
    if(EXISTS "${XY_LOCAL_BOOST_SOURCE}/boost/version.hpp")
        file(STRINGS "${XY_LOCAL_BOOST_SOURCE}/boost/version.hpp"
            XY_LOCAL_BOOST_VERSION_LINE
            REGEX "^#define BOOST_VERSION [0-9]+$")
        if(XY_LOCAL_BOOST_VERSION_LINE STREQUAL "#define BOOST_VERSION 108700")
            set(FETCHCONTENT_SOURCE_DIR_XY_BOOST "${XY_LOCAL_BOOST_SOURCE}")
            message(STATUS "Using local Boost 1.87 source: ${XY_LOCAL_BOOST_SOURCE}")
        else()
            message(STATUS "Local Boost 1.87 not found; FetchContent will download it.")
        endif()
    else()
        message(STATUS "Local Boost 1.87 not found; FetchContent will download it.")
    endif()
endif()
FetchContent_Declare(
    xy_boost
    URL https://archives.boost.io/release/1.87.0/source/boost_1_87_0.tar.bz2
    URL_HASH SHA256=af57be25cb4c4f4b413ed692fe378affb4352ea50fbe294a11ef548f4d527d89
)
FetchContent_GetProperties(xy_boost)
if(NOT xy_boost_POPULATED)
    if(POLICY CMP0169)
        cmake_policy(PUSH)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_Populate(xy_boost)
    if(POLICY CMP0169)
        cmake_policy(POP)
    endif()
endif()


file(GLOB XY_CORE_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/Core/*.cpp")
add_library(Core STATIC ${XY_CORE_SRC})
target_include_directories(Core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)


file(GLOB XY_MEMORY_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Memory/*.cpp"
)
list(REMOVE_ITEM XY_MEMORY_SRC  
"${CMAKE_CURRENT_SOURCE_DIR}/src/Memory/XMemGlobalNew.cpp"
)
add_library(Memory SHARED ${XY_MEMORY_SRC})
target_include_directories(Memory PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)





file(GLOB XY_IO_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/IO/*.cpp"
)
add_library(IO STATIC ${XY_IO_SRC})
target_include_directories(IO PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(IO PUBLIC Memory)





file(GLOB XY_THREAD_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Thread/*.cpp"
)
add_library(Thread STATIC ${XY_THREAD_SRC})
target_include_directories(Thread PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)





file(GLOB XY_TIMER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/Timer/*.cpp")
add_library(Timer STATIC ${XY_TIMER_SRC})
target_include_directories(Timer PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)



set(XY_NETWORK_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/Endpoints.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/IoContext.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/NetworkError.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/SocketAddr.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/Socks5.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/http.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/LocalAddresses.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/Relay.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/spider.cpp"
)
if(WIN32)
    list(APPEND XY_NETWORK_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/Windows/SocketHandleWindows.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/Windows/WsapollPoller.cpp"
    )
else()
    list(APPEND XY_NETWORK_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/Linux/SocketHandleLinux.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Network/Linux/EpollReactorPoller.cpp"
    )
endif()
add_library(Network STATIC ${XY_NETWORK_SOURCES})
target_include_directories(Network PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_include_directories(Network PRIVATE "${xy_boost_SOURCE_DIR}")
target_link_libraries(Network PUBLIC Memory Thread Core)
if(WIN32)
    target_link_libraries(Network PUBLIC ws2_32 iphlpapi)
endif()









file(GLOB XY_LUA_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/lua/*.c")
list(FILTER XY_LUA_SOURCES EXCLUDE REGEX "/(lua|ltests|onelua)\\.c$")
add_library(lua54 SHARED ${XY_LUA_SOURCES})
target_include_directories(lua54 PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/lua"
)
if(WIN32)
    # Lua 的 luaconf.h 用这个宏区分导出端（LUA_CORE/LUA_LIB）和导入端。
    target_compile_definitions(lua54 PUBLIC LUA_BUILD_AS_DLL)
endif()
if(UNIX)
    target_link_libraries(lua54 PUBLIC m ${CMAKE_DL_LIBS})
endif()

add_library(Lua STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Lua/LuaVM.cpp"
)
target_include_directories(Lua PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/sol2/include"
)
target_link_libraries(Lua PUBLIC lua54)

# 给 Lua 模块 DLL 复用的最小接口：sol2 头文件 + 共享的 lua54。
add_library(LuaModuleSdk INTERFACE)
target_include_directories(LuaModuleSdk INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/sol2/include"
)
target_link_libraries(LuaModuleSdk INTERFACE lua54)

# 现有的文件 / 流 / 缓冲 Lua 绑定，编译成一个模块 DLL。
add_library(LuaIO MODULE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Lua/bags/LIO.cpp"
)
target_link_libraries(LuaIO PRIVATE LuaModuleSdk IO Memory)
if(MINGW)
    # sol2 的 usertype 模板在 Debug 下会生成大量 COFF section，MinGW 需要大对象格式。
    target_compile_options(LuaIO PRIVATE -Wa,-mbig-obj)
endif()
set_target_properties(LuaIO PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/lua_modules"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/lua_modules"
)





add_library(Process STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Terminal/Process.cpp"
)
if(WIN32)
    target_sources(Process PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Terminal/Win32/ProcessWin32.cpp"
    )
else()
    target_sources(Process PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Terminal/Posix/ProcessPosix.cpp"
    )
endif()
target_include_directories(Process PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

















if(BUILD_TESTING)
    add_executable(NetworkHttpTests tests/NetworkHttpTests.cpp)
    target_link_libraries(NetworkHttpTests PRIVATE Network)
    if(MSVC)
        target_compile_options(NetworkHttpTests PRIVATE /EHsc)
    endif()
    add_test(NAME NetworkHttpTests COMMAND NetworkHttpTests)

    add_executable(NetworkRelayTests tests/NetworkRelayTests.cpp)
    target_link_libraries(NetworkRelayTests PRIVATE Network)
    if(MSVC)
        target_compile_options(NetworkRelayTests PRIVATE /EHsc)
    endif()
    add_test(NAME NetworkRelayTests COMMAND NetworkRelayTests)

    add_executable(NetworkProxyProtocolTests tests/NetworkProxyProtocolTests.cpp)
    target_link_libraries(NetworkProxyProtocolTests PRIVATE Network)
    if(MSVC)
        target_compile_options(NetworkProxyProtocolTests PRIVATE /EHsc)
    endif()
    add_test(NAME NetworkProxyProtocolTests COMMAND NetworkProxyProtocolTests)

    add_executable(LuaTests tests/LuaTests.cpp)
    target_link_libraries(LuaTests PRIVATE Lua)
    if(MSVC)
        target_compile_options(LuaTests PRIVATE /EHsc)
    endif()
    add_test(NAME LuaTests COMMAND LuaTests)
endif()
