#include "GameSession.h"
#include "Types.h"
#include "CoreMacro.h"

using namespace ServerCore;

namespace GameServer {
    GameSession::GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomRef room)
    : _log(std::move(logger)), _handler(std::move(handler)), _room(room)
    {
        SetLogger(_log);
    }
    void  GameSession::OnConnected()
    {
        SERVER_LOG_INFOF(_log, "connected    session={}", GetSessionId());

        // 연결마다 새 Player. 이번 연결의 번호를 Player가 기억한다
        _player = std::make_shared<Player>(GetSessionRef(), GetConnectionId());
        if (auto room = _room.lock())
            room->DoAsync(&Room::Enter, _player);
    }

    void GameSession::OnDisconnected()
    {
        SERVER_LOG_INFOF(_log, "disconnected session={}", GetSessionId());
        // Session은 재사용되므로 이번 연결의 Player를 여기서 떼어 낸다
        auto player = std::move(_player);
        _player.reset();
        if (player == nullptr)
            return;

        if (auto room = _room.lock())
            room->DoAsync(&Room::Leave, player->GetId());
    }

    void GameSession::OnRecv(const char* data, int len)
    {
        if (!_handler->Dispatch(GetSessionRef(), data, len))
        {
            SERVER_LOG_WARNF(_log, "invalid packet. session={}, len={}", GetSessionId(), len);
            Disconnect("invalid packet");
        }
    }
}
