# vcpkg로 설치한 protobuf (CONFIG 모드: protobuf::libprotobuf, protobuf_generate 제공)
find_package(Protobuf CONFIG REQUIRED)

add_library(Protocol STATIC
    game_protocol.proto
)

# .proto -> .pb.h / .pb.cc 생성 후 Protocol target 소스에 추가
# 생성 파일은 build 폴더(CMAKE_CURRENT_BINARY_DIR)에 만들어진다
protobuf_generate(
    TARGET Protocol
    LANGUAGE cpp
    IMPORT_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
    PROTOC_OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}
)

# 사용하는 쪽에서 #include "game_protocol.pb.h"가 되도록 생성 폴더를 PUBLIC으로 노출
target_include_directories(Protocol PUBLIC ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(Protocol PUBLIC protobuf::libprotobuf)
