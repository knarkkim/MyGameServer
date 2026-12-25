#pragma once

#include "PacketHandler.h"
#include "Player.h"
#include "Room.h"
#include "Session.h"
#include "Types.h"

#include <memory>

using ServerCore::Session;
using ServerCore::ILoggerRef;


using PacketHandlerRef = std::shared_ptr<const protocol::PacketHandler>;
namespace GameServer {
        class GameSession : public Session
        {
        public:
            GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomRef room);
        
        protected:
            void OnConnected() override;
            void OnDisconnected() override;
            void OnRecv(const char* data, int len) override;
        
        private:
            ILoggerRef _log;
            PacketHandlerRef _handler;
            // Session은 방의 수명을 붙잡지 않는다 (방이 먼저 정리돼도 Session은 그대로 재사용될 수 있게)
            std::weak_ptr<Room> _room;
            // OnConnected에서 만들고 OnDisconnected에서 떼어 낸다. CoreLib이 두 콜백의 순서를 보장한다
            // (OnDisconnected는 모든 I/O가 끝난 뒤 호출) -> 다른 패킷 콜백과 겹치지 않는다
            PlayerRef _player;
        };
}