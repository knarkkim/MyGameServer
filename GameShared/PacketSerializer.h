#pragma once

#include "Types.h"
#include "game_protocol.pb.h"

namespace protocol
{
// protobuf 메시지 -> [PacketHeader(size, id)][payload] 형태의 SendBuffer
class PacketSerializer
{
public:
    // 실패(payload가 MAX_PAYLOAD_SIZE 초과, 직렬화 실패) 시 nullptr
    static ServerCore::SendBufferRef Serialize(PacketId id, const google::protobuf::MessageLite& message);
};
} // namespace protocol
