add_library(NetRuntime STATIC
    IocpRuntime.cpp IocpRuntime.h
    GlobalTimer.cpp GlobalTimer.h
    Job.h
    JobQueue.cpp JobQueue.h
    GlobalJobQueue.cpp GlobalJobQueue.h
)

target_include_directories(NetRuntime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(NetRuntime PUBLIC CoreLib)

if(MSVC)
    target_compile_options(NetRuntime PRIVATE /W4)
endif()
