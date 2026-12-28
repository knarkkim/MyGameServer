#pragma once

#include "LoginManager.h"
#include "NetworkMetrics.h"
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
        GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomManagerRef roomManager, LoginManagerRef loginManager,
            SessionInstruments instruments);

        // 이 세션으로 패킷을 보낸다 (보낸 패킷 수 / 바이트를 센다). 세션에서 직접 보낼 때는 Send 대신 이것을 쓴다
        void SendPacket(ServerCore::SendBufferRef buffer);

        // ---- 패킷 핸들러에서 호출 (OnRecv와 같은 흐름) ----
        void HandleReqLogIn(const protocol::ReqLogIn& packet);
        void HandleReqEnterRoom(const protocol::ReqEnterRoom& packet);
        void HandleReqPlayerMove(const protocol::ReqPlayerMove& packet);
        void HandleReqPlayerAttack(const protocol::ReqPlayerAttack& packet);
    
    protected:
        void OnConnected() override;
        void OnDisconnected() override;
		void OnSend(int numOfBytes) override;
        void OnRecv(const char* data, int len) override;
    
    private:
        void SendLogInResult(std::int32_t returnCode);

        ILoggerRef _log;
        PacketHandlerRef _handler;
        // 어느 방에 있는지는 RoomManager가 안다. Session은 방을 직접 들고 있지 않는다
        RoomManagerRef _roomManager;
        LoginManagerRef _loginManager;
        const SessionInstruments _instruments;
        // OnConnected가 불린 연결인지. 연결되지 못한 채 정리되는 세션(Accept 대기 중 종료 등)도 OnDisconnected는 불리므로
        // 세션 수 게이지를 짝이 맞게 줄이려고 둔다. 이 Session의 IOCP 콜백 흐름에서만 읽고 쓴다
        bool _connected = false;
        // 로그인에 성공하면 만들고(HandleReqLogIn) OnDisconnected에서 떼어 낸다. nullptr이면 로그인 전.
        // 방 안의 캐릭터(Player)는 Room이 따로 만든다.
        // 둘 다 이 Session의 IOCP 콜백 흐름이고, CoreLib이 OnRecv -> OnDisconnected 순서를 보장한다
        // (OnDisconnected는 모든 I/O가 끝난 뒤 호출) -> 다른 패킷 콜백과 겹치지 않는다
        UserRef _user;
    };
}