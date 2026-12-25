# vcpkg로 설치한 protobuf (CONFIG 모드: protobuf::libprotobuf, protobuf_generate 제공)
find_package(Protobuf CONFIG REQUIRED)

set(PACKET_SOURCES
    PacketSerializer.cpp PacketSerializer.h
    PacketParser.cpp     PacketParser.h
    PacketHandler.cpp    PacketHandler.h
    GameTypes.h
    ProtoConvert.h
    ReturnCode.h
    TimeUtil.h
)

add_library(GameShared STATIC
    game_protocol.proto
    ${PACKET_SOURCES}
)

# .proto -> .pb.h / .pb.cc 생성 후 GameShared target 소스에 추가
# 생성 파일은 build 폴더(CMAKE_CURRENT_BINARY_DIR)에 만들어진다
protobuf_generate(
    TARGET GameShared
    LANGUAGE cpp
    IMPORT_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
    PROTOC_OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}
    OUT_VAR GAME_PROTO_GENERATED   # 생성되는 .pb.h / .pb.cc 목록
)

# 생성 전용 target: protoc만 실행하고 컴파일은 하지 않는다.
# VS Code: Ctrl+Shift+P -> CMake: Build Target -> GenerateProto
# 터미널: cmake --build build --config Debug --target GenerateProto
# .proto가 늘어나도 protobuf_generate가 모두 GAME_PROTO_GENERATED에 넣으므로 여기는 그대로 둔다.
add_custom_target(GenerateProto DEPENDS ${GAME_PROTO_GENERATED})

# 사용하는 쪽에서 #include "game_protocol.pb.h"가 되도록 생성 폴더를 PUBLIC으로 노출
target_include_directories(GameShared PUBLIC
    ${CMAKE_CURRENT_BINARY_DIR}   # game_protocol.pb.h
    ${CMAKE_CURRENT_SOURCE_DIR}   # PacketSerializer.h 등
)
target_link_libraries(GameShared PUBLIC protobuf::libprotobuf CoreLib)

# 직접 작성한 코드에만 /W4 (생성 코드 .pb.cc 제외)
if(MSVC)
    set_source_files_properties(PacketSerializer.cpp PacketParser.cpp PacketHandler.cpp
        PROPERTIES COMPILE_OPTIONS /W4)
endif()
