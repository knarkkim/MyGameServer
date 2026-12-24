include(FetchContent)

FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.17.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(spdlog)

add_library(Logging STATIC SpdlogLogger.cpp SpdlogLogger.h)

target_include_directories(Logging PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# CoreLib(ILogger)는 헤더에 노출되므로 PUBLIC,
# spdlog는 .cpp 안에서만 쓰므로 PRIVATE -> 사용하는 쪽은 spdlog를 몰라도 된다
target_link_libraries(Logging
    PUBLIC  CoreLib
    PRIVATE spdlog::spdlog
)

if(MSVC)
    target_compile_options(Logging PRIVATE /W4)
endif()
