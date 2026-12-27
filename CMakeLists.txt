cmake_minimum_required(VERSION 3.25)
project(IocpServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 소스 파일은 UTF-8(BOM 없음)로 저장한다. MSVC는 기본으로 시스템 코드 페이지(한국어 Windows = CP949)로 읽어서
# 한글 주석이 깨지거나(C4819), 줄 끝의 한글이 줄바꿈을 먹어 다음 줄이 주석이 되는 문제가 생긴다.
if(MSVC)
    add_compile_options(/utf-8)
endif()

option(IOCPSERVER_BUILD_TESTS "Build test projects" ON)

add_subdirectory(CoreLib)
add_subdirectory(Logging)
add_subdirectory(NetRuntime)
add_subdirectory(MetricsLib)
add_subdirectory(GameShared)
add_subdirectory(GameServer)
add_subdirectory(BotClient)

if(IOCPSERVER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(CoreLibTests)
endif()
