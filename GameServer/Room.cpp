#include "Room.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"

using namespace ServerCore;

Room::Room(std::weak_ptr<Common::GlobalJobQueue> global, ILoggerRef logger)
    : JobQueue(std::move(global)), _log(std::move(logger))
{
}

void Room::Enter(PlayerRef player)
{
    if (player == nullptr)
        return;

    const auto playerId = player->GetId();
    _players[playerId] = std::move(player);

    SERVER_LOG_INFOF(_log, "Room enter. player={}, players={}", playerId, _players.size());
}

void Room::Leave(std::uint64_t playerId)
{
    // Player는 연결마다 새로 만들어지므로 id만으로 충분하다 (재사용된 Session과 섞이지 않는다)
    if (_players.erase(playerId) == 0)
        return;

    SERVER_LOG_INFOF(_log, "Room leave. player={}, players={}", playerId, _players.size());
}

void Room::Broadcast(SendBufferRef buffer)
{
    for (auto& [playerId, player] : _players)
        player->Send(buffer);
}
