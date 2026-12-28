#include "RoomManager.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "PacketSerializer.h"
#include "ReturnCode.h"

using namespace ServerCore;

namespace GameServer
{
    RoomManager::RoomManager(std::weak_ptr<Common::GlobalJobQueue> global, Common::GlobalTimer& timer,
        GameRuleConfig ruleConfig, TickConfig tickConfig, GameResultRecorderRef recorder, RoomInstruments instruments,
        ILoggerRef logger)
        : JobQueue(global), _log(std::move(logger)), _jobs(global), _timer(timer), _ruleConfig(ruleConfig),
          _tickConfig(tickConfig), _instruments(std::move(instruments)), _recorder(std::move(recorder))
    {
    }

    void RoomManager::RequestEnter(UserRef user, std::uint64_t roomId)
    {
        if (user == nullptr)
            return;

        const auto userId = user->GetId();

        if (_userRooms.contains(userId))
        {
            // 이미 어떤 방에 있다. TODO : 방 나가기(ReqLeaveRoom)가 생기면 먼저 나간 뒤 다시 요청
            SendEnterFailure(*user, roomId, ReturnCode::ALREADY_IN_ROOM);
            return;
        }

        RoomInfo* target = nullptr;
        if (roomId == AUTO_MATCH_ROOM_ID)
        {
            target = FindJoinableRoom();
            if (target == nullptr)
                target = &CreateRoom();
        }
        else
        {
            const auto it = _rooms.find(roomId);
            if (it == _rooms.end())
            {
                SendEnterFailure(*user, roomId, ReturnCode::ROOM_NOT_FOUND);
                return;
            }
            target = &it->second;
        }

        // 자리 예약 + 소속 기록은 보내는 시점에 한다.
        // 결과 보고 전에 연결이 끊겨도 Leave가 같은 방으로 전달되고,
        // Room은 Enter 다음에 Leave를 순서대로 처리한다 (같은 JobQueue, 같은 보낸 쪽).
        ++target->pendingCount;
        _userRooms[userId] = target->room->GetId();

        target->room->DoAsync(&Room::Enter, user);
    }

    void RoomManager::Leave(std::uint64_t userId)
    {
        const auto it = _userRooms.find(userId);
        if (it == _userRooms.end())
            return;

        const auto roomId = it->second;
        _userRooms.erase(it);

        if (const auto roomIt = _rooms.find(roomId); roomIt != _rooms.end())
            roomIt->second.room->DoAsync(&Room::Leave, userId);
    }

    void RoomManager::OnEnterResult(std::uint64_t roomId, std::uint64_t userId, bool accepted)
    {
        if (const auto it = _rooms.find(roomId); it != _rooms.end() && it->second.pendingCount > 0) {
            --it->second.pendingCount;

			if (accepted)
				++it->second.playerCount;
        }

        // 거절됐으면 소속 기록을 지운다 (그 사이 다른 방으로 바뀌었다면 그대로 둔다).
        // 받아들여진 경우는 요청 시점에 이미 기록했으므로 할 일이 없다.
        // (그 사이 끊겨서 Leave로 지워졌다면 다시 넣지 않는다)
        if (!accepted)
        {
            const auto it = _userRooms.find(userId);
            if (it != _userRooms.end() && it->second == roomId)
                _userRooms.erase(it);
        }
    }

    void RoomManager::OnRoomStatus(std::uint64_t roomId, GameState state, int playerCount)
    {
        const auto it = _rooms.find(roomId);
        if (it == _rooms.end())
            return;

        auto& info = it->second;
        if (info.state != state)
        {
            CountRoomState(info.state, -1.0);
            CountRoomState(state, +1.0);
        }
        info.state = state;
        info.playerCount = playerCount;

        // 끝난 방에 아무도 남지 않았으면 목록에서 뺀다 (Room 객체는 남은 Job/타이머가 끝나면 해제)
        if (state == GameState::Finished && playerCount == 0 && info.pendingCount == 0)
        {
            SERVER_LOG_INFOF(_log, "Room removed. room={}, rooms={}", roomId, _rooms.size() - 1);
            CountRoomState(state, -1.0);
            _rooms.erase(it);
        }
    }

    void RoomManager::CountRoomState(GameState state, double delta) const
    {
        const auto index = static_cast<std::size_t>(state);
        if (index < _instruments.roomsByState.size() && _instruments.roomsByState[index])
            _instruments.roomsByState[index]->Increment(delta);
    }

    bool RoomManager::IsJoinable(const RoomInfo& info) const
    {
        const bool waiting = info.state == GameState::Ready || info.state == GameState::Countdown;
        return waiting && info.playerCount + info.pendingCount < _ruleConfig.MaxPlayers();
    }

    RoomManager::RoomInfo* RoomManager::FindJoinableRoom()
    {
        // 빈자리가 있는 방 중 가장 많이 찬 방 -> 방을 빨리 채워 게임을 빨리 시작시킨다
        RoomInfo* best = nullptr;
        for (auto& [roomId, info] : _rooms)
        {
            if (!IsJoinable(info))
                continue;
            if (best == nullptr ||
                info.playerCount + info.pendingCount > best->playerCount + best->pendingCount)
            {
                best = &info;
            }
        }
        return best;
    }

    RoomManager::RoomInfo& RoomManager::CreateRoom()
    {
        const auto roomId = _nextRoomId++;
        auto self = std::static_pointer_cast<RoomManager>(shared_from_this());
        auto room = std::make_shared<Room>(roomId, self, _jobs, _timer, _ruleConfig, _tickConfig, _recorder, _instruments, _log);

        const auto it = _rooms.emplace(roomId, RoomInfo{room}).first;
        CountRoomState(GameState::Ready, +1.0); // 새 방은 Ready
        SERVER_LOG_INFOF(_log, "Room created. room={}, rooms={}", roomId, _rooms.size());
        return it->second;
    }

    void RoomManager::SendEnterFailure(const User& user, std::uint64_t roomId, std::int32_t returnCode)
    {
        protocol::ResEnterRoom res;
        res.set_return_code(returnCode);
        res.set_room_id(roomId);
        res.set_player_id(user.GetId());
        if (auto buffer = protocol::PacketSerializer::Serialize(protocol::RES_ENTER_ROOM, res))
            user.SendImmediately(buffer);
    }
}
