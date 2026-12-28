#pragma once

#include "Types.h"
#include "game_protocol.pb.h"

#include <cstdint>
#include <memory>

namespace Bot
{
// 봇 하나의 게임 서버(소켓) 연결. 보내기, 끊기, "이번 연결" 판별을 맡는다.
// BotContext의 Job 안에서만 사용한다.
//
// Session은 풀에서 재사용되므로 weak_ptr + 연결 번호로 이번 연결에만 보내고 끊는다.
// 연결 번호는 지난 연결의 패킷 / 끊김 알림을 걸러내는 데도 쓴다.
class GameConnection
{
public:
    void Attach(ServerCore::SessionRef session, std::uint64_t connectionId);
    void Detach();

    std::uint64_t GetId() const { return _connectionId; } // 0 = 연결 없음
    bool IsCurrent(std::uint64_t connectionId) const { return connectionId != 0 && connectionId == _connectionId; }

    // 직렬화해서 보낸다. 연결이 없거나 보내기 실패면 false
    bool SendImmediately(protocol::PacketId id, const google::protobuf::MessageLite& message);

    void Disconnect(const char* cause);

private:
    std::weak_ptr<ServerCore::Session> _session;
    std::uint64_t _connectionId = 0;
};
} // namespace Bot
