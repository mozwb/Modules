cmake_minimum_required(VERSION 3.20)
project(X_Y LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)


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
target_link_libraries(Network PUBLIC Memory Thread Core)
if(WIN32)
    target_link_libraries(Network PUBLIC ws2_32 iphlpapi)
endif()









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
endif()
