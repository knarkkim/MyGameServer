add_library(Common STATIC
    IocpRuntime.cpp IocpRuntime.h
    GlobalTimer.cpp GlobalTimer.h
    Job.h
    JobQueue.cpp JobQueue.h
    GlobalJobQueue.cpp GlobalJobQueue.h
)

target_include_directories(Common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(Common PUBLIC CoreLib)

if(MSVC)
    target_compile_options(Common PRIVATE /W4)
endif()
