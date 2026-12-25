#pragma once

#include "LoginManager.h"
#include "PacketHandler.h"
#include "User.h"
#include "RoomManager.h"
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
        GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomManagerRef roomManager, LoginManagerRef loginManager);

        // ---- 패킷 핸들러에서 호출 (OnRecv와 같은 흐름) ----
        void HandleReqLogIn(const protocol::ReqLogIn& packet);
        void HandleReqEnterRoom(const protocol::ReqEnterRoom& packet);
        void HandleReqPlayerMove(const protocol::ReqPlayerMove& packet);
        void HandleReqPlayerAttack(const protocol::ReqPlayerAttack& packet);
    
    protected:
        void OnConnected() override;
        void OnDisconnected() override;
        void OnRecv(const char* data, int len) override;
    
    private:
        void SendLogInResult(std::int32_t returnCode);

        ILoggerRef _log;
        PacketHandlerRef _handler;
        // 어느 방에 있는지는 RoomManager가 안다. Session은 방을 직접 들고 있지 않는다
        RoomManagerRef _roomManager;
        LoginManagerRef _loginManager;
        // 로그인에 성공하면 만들고(HandleReqLogIn) OnDisconnected에서 떼어 낸다. nullptr이면 로그인 전.
        // 방 안의 캐릭터(Player)는 Room이 따로 만든다.
        // 둘 다 이 Session의 IOCP 콜백 흐름이고, CoreLib이 OnRecv -> OnDisconnected 순서를 보장한다
        // (OnDisconnected는 모든 I/O가 끝난 뒤 호출) -> 다른 패킷 콜백과 겹치지 않는다
        UserRef _user;
    };
}