add_executable(GameServer
    main.cpp
    ServerConfig.cpp ServerConfig.h
    GameSession.cpp GameSession.h
    NetworkMetrics.cpp NetworkMetrics.h
    LoginManager.cpp LoginManager.h
    User.cpp User.h
    Player.cpp Player.h
    PlayerInput.h
    GameRule.cpp GameRule.h
    GameRecord.h
    FileGameResultRecorder.cpp FileGameResultRecorder.h
    ProtoEnumConvert.h
    GameState.h
    FixedTickClock.cpp FixedTickClock.h
    TickStats.cpp TickStats.h
    Room.cpp Room.h
    TimerResolution.h
    RoomManager.cpp RoomManager.h
)
target_link_libraries(GameServer PRIVATE NetRuntime Logging GameShared MetricsLib nlohmann_json::nlohmann_json winmm) # winmm: timeBeginPeriod

if(MSVC)
    target_compile_options(GameServer PRIVATE /W4)
endif()

# 상대 경로(config/, results/, logs/)는 작업 디렉터리 기준이다.
set_target_properties(GameServer PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
