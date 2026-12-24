add_executable(GameServer main.cpp)
target_link_libraries(GameServer PRIVATE Common Logging Protocol)

if(MSVC)
    target_compile_options(GameServer PRIVATE /W4)
endif()
