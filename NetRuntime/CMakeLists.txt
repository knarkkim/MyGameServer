add_library(NetRuntime STATIC
    IocpRuntime.cpp IocpRuntime.h
    GlobalTimer.cpp GlobalTimer.h
    Job.h
    JobQueue.cpp JobQueue.h
    GlobalJobQueue.cpp GlobalJobQueue.h
)

target_include_directories(NetRuntime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# MetricsLib: 계측 인터페이스(IMetrics)만 쓴다. 핸들은 사용하는 쪽(main)이 만들어 넘긴다
target_link_libraries(NetRuntime PUBLIC CoreLib MetricsLib)

if(MSVC)
    target_compile_options(NetRuntime PRIVATE /W4)
endif()
