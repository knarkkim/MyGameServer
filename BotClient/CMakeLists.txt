add_executable(BotClient main.cpp)
target_link_libraries(BotClient PRIVATE Common Logging Protocol)

if(MSVC)
    target_compile_options(BotClient PRIVATE /W4)
endif()
