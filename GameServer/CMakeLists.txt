add_executable(GameServer main.cpp)
target_link_libraries(GameServer PRIVATE CoreLib Logging)

if(MSVC)
    target_compile_options(GameServer PRIVATE /W4)
endif()
