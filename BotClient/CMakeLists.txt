add_executable(BotClient main.cpp)
target_link_libraries(BotClient PRIVATE CoreLib)

if(MSVC)
    target_compile_options(BotClient PRIVATE /W4)
endif()
