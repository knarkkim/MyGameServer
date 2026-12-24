add_executable(GameServer
    main.cpp
    GameTypes.h
    ProtoConvert.h
    Player.cpp Player.h
    Room.cpp Room.h
)
target_link_libraries(GameServer PRIVATE Common Logging Protocol)

if(MSVC)
    target_compile_options(GameServer PRIVATE /W4)
endif()
