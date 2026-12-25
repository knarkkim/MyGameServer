#pragma once

#include "LoginManager.h"
#include "PacketHandler.h"
#include "User.h"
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
        GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomRef room, LoginManagerRef loginManager);

        // ---- 패킷 핸들러에서 호출 (OnRecv와 같은 흐름) ----
        void HandleReqLogIn(const protocol::ReqLogIn& packet);
        void HandleReqEnterRoom(const protocol::ReqEnterRoom& packet);
    
    protected:
        void OnConnected() override;
        void OnDisconnected() override;
        void OnRecv(const char* data, int len) override;
    
    private:
        void SendLogInResult(std::int32_t returnCode);

        ILoggerRef _log;
        PacketHandlerRef _handler;
        // Session은 방의 수명을 붙잡지 않는다 (방이 먼저 정리돼도 Session은 그대로 재사용될 수 있게)
        std::weak_ptr<Room> _room;
        LoginManagerRef _loginManager;
        // 로그인에 성공하면 만들고(HandleReqLogIn) OnDisconnected에서 떼어 낸다. nullptr이면 로그인 전.
        // 방 안의 캐릭터(Player)는 Room이 따로 만든다.
        // 둘 다 이 Session의 IOCP 콜백 흐름이고, CoreLib이 OnRecv -> OnDisconnected 순서를 보장한다
        // (OnDisconnected는 모든 I/O가 끝난 뒤 호출) -> 다른 패킷 콜백과 겹치지 않는다
        UserRef _user;
    };
}