# vcpkg로 설치한 protobuf (CONFIG 모드: protobuf::libprotobuf, protobuf_generate 제공)
find_package(Protobuf CONFIG REQUIRED)

set(PACKET_SOURCES
    PacketSerializer.cpp PacketSerializer.h
    PacketParser.cpp     PacketParser.h
    PacketHandler.cpp    PacketHandler.h
    GameTypes.h
    ProtoConvert.h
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
)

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
