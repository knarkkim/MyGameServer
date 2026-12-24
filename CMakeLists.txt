cmake_minimum_required(VERSION 3.25)
project(IocpServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(IOCPSERVER_BUILD_TESTS "Build test projects" ON)

add_subdirectory(CoreLib)
add_subdirectory(Logging)
add_subdirectory(NetRuntime)
add_subdirectory(GameShared)
add_subdirectory(GameServer)
add_subdirectory(BotClient)

if(IOCPSERVER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(CoreLibTests)
endif()
