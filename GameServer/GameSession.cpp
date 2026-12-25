#include "GameSession.h"
#include "Types.h"
#include "CoreMacro.h"
#include "PacketSerializer.h"
#include "ReturnCode.h"

using namespace ServerCore;

namespace GameServer {
    GameSession::GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomRef room, LoginManagerRef loginManager)
    : _log(std::move(logger)), _handler(std::move(handler)), _room(room), _loginManager(std::move(loginManager))
    {
        SetLogger(_log);
    }
    void  GameSession::OnConnected()
    {
        SERVER_LOG_INFOF(_log, "connected    session={}", GetSessionId());

        // User는 로그인(ReqLogIn)에 성공했을 때 만든다
    }

    void GameSession::OnDisconnected()
    {
        SERVER_LOG_INFOF(_log, "disconnected session={}", GetSessionId());
        // Session은 재사용되므로 이번 연결의 User를 여기서 떼어 낸다
        auto user = std::move(_user);
        _user.reset();
        if (user == nullptr)
            return; // 로그인 전에 끊김

        // 중복 로그인으로 이미 새 연결이 그 계정을 차지했다면 Unregister는 아무것도 지우지 않는다
        _loginManager->Unregister(user->GetAccountId(), user->GetId());

        if (auto room = _room.lock())
            room->DoAsync(&Room::Leave, user->GetId());
    }

    void GameSession::HandleReqLogIn(const protocol::ReqLogIn& packet)
    {
        const auto accountId = packet.account_id();
        SERVER_LOG_INFOF(_log, "ReqLogIn session={}, account={}", GetSessionId(), accountId);

        if (accountId == 0)
        {
            SendLogInResult(ReturnCode::INVALID_ACCOUNT);
            return;
        }

        if (_user != nullptr)
        {
            SendLogInResult(ReturnCode::ALREADY_LOGGED_IN);
            return;
        }

        auto user = std::make_shared<User>(GetSessionRef(), GetConnectionId(), accountId);

        // 중복 로그인 및 서버 허용인원 체크
        std::optional<LoginManager::PreviousLogin> previous;
        const auto result = _loginManager->Register(accountId, user->GetId(), GetSessionRef(), GetConnectionId(), previous);
        
        if (result == LoginManager::RegisterResult::ServerFull)
        {
            SERVER_LOG_WARNF(_log, "Login rejected. account={}, reason=server full", accountId);
            SendLogInResult(ReturnCode::SERVER_FULL);
            return;
        }

        _user = std::move(user);
        SERVER_LOG_INFOF(_log, "Login. session={}, account={}, user={}", GetSessionId(), accountId, _user->GetId());

        // 응답 내용이 받은 패킷과 이 Session만으로 정해지므로 IOCP 스레드에서 바로 보낸다
        SendLogInResult(ReturnCode::OK);

        // 중복 로그인: 기존 연결은 lock 밖에서 끊는다.
        // TryDisconnect는 연결 번호가 다르면(이미 끊기고 재사용됨) 아무것도 하지 않는다.
        if (previous)
        {
            SERVER_LOG_WARNF(_log, "Duplicate login. account={}, kick user={}", accountId, previous->userId);
            if (auto oldSession = previous->session.lock())
                oldSession->TryDisconnect(previous->connectionId, "duplicate login");
        }
    }

    void GameSession::SendLogInResult(std::int32_t returnCode)
    {
        protocol::ResLogIn res;
        res.set_return_code(returnCode);
        if (auto buffer = protocol::PacketSerializer::Serialize(protocol::RES_LOG_IN, res))
            Send(buffer);
    }

    void GameSession::HandleReqEnterRoom(const protocol::ReqEnterRoom& packet)
    {
        SERVER_LOG_INFOF(_log, "ReqEnterRoom session={}, room_id={}", GetSessionId(), packet.room_id());

        if (_user == nullptr)
        {
            protocol::ResEnterRoom res;
            res.set_return_code(ReturnCode::NOT_LOGGED_IN);
            res.set_room_id(packet.room_id());
            if (auto buffer = protocol::PacketSerializer::Serialize(protocol::RES_ENTER_ROOM, res))
                Send(buffer);
            return;
        }

        // TODO : RoomManager가 생기면 room_id로 방을 찾는다. 지금은 방이 하나뿐이라 무시
        auto room = _room.lock();
        if (room == nullptr)
        {
            protocol::ResEnterRoom res;
            res.set_return_code(ReturnCode::ROOM_NOT_FOUND);
            res.set_room_id(packet.room_id());
            if (auto buffer = protocol::PacketSerializer::Serialize(protocol::RES_ENTER_ROOM, res))
                Send(buffer);
            return;
        }

        // 결과(ResEnterRoom)는 Room Job 안에서 보낸다 (팀 배정, 인원 목록이 Room 상태이므로)
        room->DoAsync(&Room::Enter, _user);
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
