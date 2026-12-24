#pragma once

#include "Types.h"

#include <atomic>
#include <cstdint>
#include <memory>

// 게임 안의 플레이어. 연결(Session) 하나당 접속할 때 하나씩 만들어진다.
//
// Session은 풀에서 재사용되므로 Player는 "만들어질 때의 연결"을 기억한다:
//   - Session은 weak_ptr로만 잡는다 (Room -> Player -> Session 으로 Session을 붙잡지 않도록)
//   - 보낼 때는 TrySend(connectionId)로, 이미 끊기고 재사용된 연결이면 보내지 않는다
//
// 지금은 id 외에 상태가 없다. 상태(위치, 체력 등)가 생기면 그 Player가 속한 Room의 Job 안에서만 바꾼다.
class Player
{
public:
    Player(const ServerCore::SessionRef& session, std::uint64_t connectionId);

    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    std::uint64_t GetId() const { return _id; }

    // 이 플레이어의 연결로 전송. 연결이 끊겼거나 다른 연결로 재사용됐으면 false
    bool Send(ServerCore::SendBufferRef buffer) const;

private:
    static std::uint64_t GenerateId();

    const std::uint64_t _id;
    const std::weak_ptr<ServerCore::Session> _session;
    const std::uint64_t _connectionId;
};

using PlayerRef = std::shared_ptr<Player>;
