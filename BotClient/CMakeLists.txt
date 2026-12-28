add_executable(BotClient
    main.cpp
    BotState.h
    BotConfig.cpp BotConfig.h
    BotResult.cpp BotResult.h
    BotContext.cpp BotContext.h
    LatestPacketSlots.h
    BotFlow.cpp BotFlow.h
    BotModule.h
    BotModules.cpp BotModules.h
    BotPacketRouter.cpp BotPacketRouter.h
    BotSession.cpp BotSession.h
    BotManager.cpp BotManager.h
    GameConnection.cpp GameConnection.h

    # 기능 모듈. 새 모듈은 여기와 BotModules.cpp에 추가한다
    Modules/PingModule.cpp Modules/PingModule.h
    Modules/LoginModule.cpp Modules/LoginModule.h
    Modules/RoomModule.cpp Modules/RoomModule.h
    Modules/GameModule.cpp Modules/GameModule.h
    Modules/CombatModule.cpp Modules/CombatModule.h
)
target_include_directories(BotClient PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(BotClient PRIVATE NetRuntime Logging GameShared MetricsLib)

if(MSVC)
    target_compile_options(BotClient PRIVATE /W4)
endif()

# 상대 경로(config/, results/, logs/)는 작업 디렉터리 기준이다.
set_target_properties(BotClient PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
