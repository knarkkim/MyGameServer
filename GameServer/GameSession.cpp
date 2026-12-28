#include "GameSession.h"
#include "Types.h"
#include "CoreMacro.h"
#include "PacketSerializer.h"
#include "ReturnCode.h"

#include <utility>

using namespace ServerCore;

namespace GameServer {
    GameSession::GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomManagerRef roomManager, LoginManagerRef loginManager,
        SessionInstruments instruments)
    : _log(std::move(logger)), _handler(std::move(handler)), _roomManager(std::move(roomManager)),
      _loginManager(std::move(loginManager)), _instruments(std::move(instruments))
    {
        SetLogger(_log);
    }
    void GameSession::SendPacket(SendBufferRef buffer)
    {
        if (buffer == nullptr)
            return;

        if (_instruments.send)
            _instruments.send->Count(*buffer);

        SendImmediately(std::move(buffer));
    }

    void  GameSession::OnConnected()
    {
        SERVER_LOG_INFOF(_log, "connected    session={}", GetSessionId());
        _connected = true;
        if (_instruments.sessions)
            _instruments.sessions->Increment(); // gameserver_sessions
    }

	void GameSession::OnSend(int)
	{
		if (_instruments.sendCompletions)
			_instruments.sendCompletions->Increment(); // gameserver_send_completions_total
	}

    void GameSession::OnDisconnected()
    {
        SERVER_LOG_INFOF(_log, "disconnected session={}", GetSessionId());
        if (std::exchange(_connected, false) && _instruments.sessions)
            _instruments.sessions->Decrement();
        // Session은 재사용되므로 이번 연결의 User를 여기서 떼어 낸다
        auto user = std::move(_user);
        _user.reset();
        if (user == nullptr)
            return; // 로그인 전에 끊김

        // 중복 로그인으로 이미 새 연결이 그 계정을 차지했다면 Unregister는 아무것도 지우지 않는다
        _loginManager->Unregister(user->GetAccountId(), user->GetId());

        // 어느 방에 있었는지는 RoomManager가 알고 그 방에 Leave를 전달한다 (방 밖이었으면 아무 일 없음)
        _roomManager->DoAsync(&RoomManager::Leave, user->GetId());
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

        auto user = std::make_shared<User>(GetSessionRef(), GetConnectionId(), accountId, _instruments.send);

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
            SendPacket(buffer);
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
                SendPacket(buffer);
            return;
        }

        // 방 고르기는 RoomManager Job, 입장 처리와 결과(ResEnterRoom)는 그 Room의 Job에서 한다
        // room_id == 0 이면 자동 배정
        _roomManager->DoAsync(&RoomManager::RequestEnter, _user, packet.room_id());
    }

    void GameSession::HandleReqPlayerMove(const protocol::ReqPlayerMove& packet)
    {
        // 인게임 패킷은 매 틱 단위로 많이 오므로 RoomManager를 거치지 않고 User의 방 캐시로 바로 보낸다.
        // 방 밖이거나 로그인 전이면 조용히 무시 (연결을 끊을 정도의 오류는 아니다)
        if (_user == nullptr)
            return;
        auto room = _user->GetRoom().lock();
        if (room == nullptr)
            return;

        const MoveInput input{packet.input_seq(), packet.client_tick(), packet.move_forward(), packet.move_right(), packet.yaw()};
        room->DoAsync(&Room::OnMoveInput, _user->GetId(), input);
    }

    void GameSession::HandleReqPlayerAttack(const protocol::ReqPlayerAttack& packet)
    {
        if (_user == nullptr)
            return;
        auto room = _user->GetRoom().lock();
        if (room == nullptr)
            return;

        const AttackInput input{packet.input_seq(), packet.client_tick(), packet.view_tick(), packet.yaw()};
        room->DoAsync(&Room::OnAttackInput, _user->GetId(), input);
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
