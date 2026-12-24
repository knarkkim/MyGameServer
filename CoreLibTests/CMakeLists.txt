
# GoogleTest
include(FetchContent)

# MSVC Runtime Library 설정 일치
if(MSVC)
    set(
        gtest_force_shared_crt
        ON
        CACHE BOOL
        "Use shared MSVC runtime library"
        FORCE
    )
endif()

# GoogleTest 설치 및 자체 테스트 비활성화
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(gtest_build_tests OFF CACHE BOOL "" FORCE)
set(gmock_build_tests OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.17.0
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(googletest)

# 테스트 소스 파일
set(TEST_UNIT_SOURCES
    Unit/RecvBufferTests.cpp
    Unit/SendBufferTests.cpp
    Unit/SendEventTests.cpp
    Unit/SessionPoolTests.cpp
    Unit/ThreadManagerTests.cpp
)

set(TEST_INTEGRATION_SOURCES
    Integration/ConnectionTests.cpp
    Integration/SendRecvTests.cpp
    Integration/LifecycleTests.cpp
    Integration/ShutdownTests.cpp
)

set(TEST_COMMON_HEADERS
    Common/TestSession.h
    Common/TestLogger.h
    Common/TestServer.h
)

# 테스트 실행 파일
add_executable(CoreLibTests
    ${TEST_UNIT_SOURCES}
    ${TEST_INTEGRATION_SOURCES}
    ${TEST_COMMON_HEADERS}
)

target_compile_features(CoreLibTests PRIVATE cxx_std_20)

target_include_directories(CoreLibTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(CoreLibTests PRIVATE
    CoreLib
    GTest::gtest_main
)

# MSVC 컴파일 옵션
if(MSVC)
    target_compile_options(CoreLibTests PRIVATE
        /W4
    )
endif()

# Visual Studio 프로젝트 파일 분류
source_group(
    TREE "${CMAKE_CURRENT_SOURCE_DIR}"
    FILES
        ${TEST_UNIT_SOURCES}
        ${TEST_INTEGRATION_SOURCES}
        ${TEST_COMMON_HEADERS}
)

# GoogleTest 테스트 케이스 자동 등록
include(GoogleTest)

gtest_discover_tests(CoreLibTests
    DISCOVERY_MODE PRE_TEST
    DISCOVERY_TIMEOUT 30
    PROPERTIES
        TIMEOUT 60
        RUN_SERIAL TRUE
)
