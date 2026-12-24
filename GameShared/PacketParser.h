#pragma once

#include "game_protocol.pb.h"

namespace protocol
{
// 헤더를 떼어 낸 패킷 하나. payload는 원본 버퍼(RecvBuffer)를 가리키므로 OnRecv 안에서만 유효하다.
struct PacketView
{
    PacketId id = PACKET_ID_NONE;
    const char* payload = nullptr;
    int payloadSize = 0;
};

class PacketParser
{
public:
    // OnRecv로 받은 패킷 하나(헤더 포함)를 헤더/payload로 나눈다.
    // CoreLib가 size 검증을 마친 뒤 호출되지만, 헤더와 길이가 맞는지 한 번 더 확인한다.
    static bool Split(const char* data, int len, PacketView& out);

    // payload -> protobuf 메시지
    static bool Parse(const PacketView& packet, google::protobuf::MessageLite& out);
};
} // namespace protocol
