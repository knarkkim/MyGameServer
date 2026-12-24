#pragma once

#include "JobQueue.h"
#include "Player.h"
#include "Types.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

// 플레이어들이 모이는 공간. JobQueue를 상속하므로 아래 멤버 함수는 DoAsync로 넣어서
// Job 워커에서 "한 번에 하나씩" 실행된다 -> _players에 lock이 필요 없다.
//
//   room->DoAsync(&Room::Enter, player);
//
// 멤버 함수를 다른 스레드에서 직접 호출하면 안 된다.
class Room : public Common::JobQueue
{
public:
    Room(std::weak_ptr<Common::GlobalJobQueue> global, ServerCore::ILoggerRef logger);

    void Enter(PlayerRef player);
    void Leave(std::uint64_t playerId);
    void Broadcast(ServerCore::SendBufferRef buffer);

private:
    ServerCore::ILoggerRef _log;
    std::unordered_map<std::uint64_t, PlayerRef> _players; // key: playerId
};

using RoomRef = std::shared_ptr<Room>;
