add_executable(GameServer
    main.cpp
    GameSession.cpp GameSession.h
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
target_link_libraries(GameServer PRIVATE NetRuntime Logging GameShared MetricsLib winmm) # winmm: timeBeginPeriod

if(MSVC)
    target_compile_options(GameServer PRIVATE /W4)
endif()
