# Metrics / Profiling 라이브러리. GameServer, BotClient가 함께 쓴다.
# prometheus-cpp는 .cpp 안에서만 쓰므로 PRIVATE -> 사용하는 쪽은 prometheus 헤더를 몰라도 된다 (Logging과 같은 방식)
find_package(prometheus-cpp CONFIG REQUIRED)

add_library(MetricsLib STATIC
    IMetrics.h
    IProfiler.h
    MetricsRuntime.cpp MetricsRuntime.h
    NullMetrics.cpp NullMetrics.h
    PrometheusMetrics.cpp PrometheusMetrics.h # 내부 헤더
)

target_include_directories(MetricsLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(MetricsLib PRIVATE prometheus-cpp::core prometheus-cpp::pull)

# ON이면 PROFILE_SCOPE 매크로가 빈 문장이 된다 (프로파일링 코드를 바이너리에서 완전히 제거)
option(METRICSLIB_DISABLE_PROFILING "Compile out PROFILE_SCOPE" OFF)
if(METRICSLIB_DISABLE_PROFILING)
    target_compile_definitions(MetricsLib PUBLIC METRICSLIB_DISABLE_PROFILING)
endif()

if(MSVC)
    target_compile_options(MetricsLib PRIVATE /W4)
endif()
