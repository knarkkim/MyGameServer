add_executable(GameServer
    main.cpp
    GameSession.cpp GameSession.h
    LoginManager.cpp LoginManager.h
    User.cpp User.h
    Player.cpp Player.h
    GameRule.cpp GameRule.h
    ProtoEnumConvert.h
    GameState.h
    Room.cpp Room.h
    RoomManager.cpp RoomManager.h
)
target_link_libraries(GameServer PRIVATE NetRuntime Logging GameShared)

if(MSVC)
    target_compile_options(GameServer PRIVATE /W4)
endif()
