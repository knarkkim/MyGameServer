add_executable(GameServer
    main.cpp
    GameSession.cpp GameSession.h
    Player.cpp Player.h
    GameState.h
    Room.cpp Room.h
)
target_link_libraries(GameServer PRIVATE NetRuntime Logging GameShared)

if(MSVC)
    target_compile_options(GameServer PRIVATE /W4)
endif()
