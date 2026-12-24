add_executable(BotClient main.cpp)
target_link_libraries(BotClient PRIVATE CoreLib Logging)

if(MSVC)
    target_compile_options(BotClient PRIVATE /W4)
endif()
