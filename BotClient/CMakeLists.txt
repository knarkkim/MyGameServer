add_executable(BotClient
    main.cpp
    BotState.h
    BotEvent.h
    BotConfig.cpp BotConfig.h
    BotResult.cpp BotResult.h
    BotContext.cpp BotContext.h
    BotSession.cpp BotSession.h
    BotManager.cpp BotManager.h
)
target_link_libraries(BotClient PRIVATE NetRuntime Logging GameShared)

if(MSVC)
    target_compile_options(BotClient PRIVATE /W4)
endif()
