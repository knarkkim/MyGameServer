#pragma once

#include "GameRecord.h"
#include "GameRule.h"
#include "GameState.h"
#include "JobQueue.h"
#include "Room.h"
#include "ServerConfig.h"
#include "Types.h"
#include "User.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

namespace Common
{
class GlobalTimer;
}

// 방 목록과 "어느 사용자가 어느 방에 있는가"를 관리한다.
//
// JobQueue를 상속하므로 아래 멤버 함수는 DoAsync로 넣어서 Job 안에서만 실행된다 -> lock 없음.
//   roomManager->DoAsync(&RoomManager::RequestEnter, user, roomId);
//
// 방의 실제 상태(인원, 게임 상태)는 각 Room이 가진다. RoomManager는 그 상태를 직접 읽지 않고
// Room이 보내 주는 보고(OnEnterResult, OnRoomStatus)로 만든 사본을 보고 방을 고른다.
namespace GameServer
{
    class RoomManager : public Common::JobQueue
    {
    public:
        // ReqEnterRoom.room_id에 이 값이 오면 빈자리가 있는 방을 자동으로 고른다
        static constexpr std::uint64_t AUTO_MATCH_ROOM_ID = 0;

        RoomManager(std::weak_ptr<Common::GlobalJobQueue> global, Common::GlobalTimer& timer, GameRuleConfig ruleConfig,
            TickConfig tickConfig, GameResultRecorderRef recorder, RoomInstruments instruments,
            ServerCore::ILoggerRef logger);

        // ---- GameSession에서 DoAsync로 호출 ----
        // roomId == AUTO_MATCH_ROOM_ID면 자동 배정(빈자리 있는 방 중 가장 많이 찬 방, 없으면 새로 만듦)
        void RequestEnter(UserRef user, std::uint64_t roomId);
        // 연결이 끊겼을 때. 그 사용자가 있던 방에 Leave를 전달한다
        void Leave(std::uint64_t userId);

        // ---- Room에서 DoAsync로 보고 ----
        void OnEnterResult(std::uint64_t roomId, std::uint64_t userId, bool accepted);
        void OnRoomStatus(std::uint64_t roomId, GameState state, int playerCount);

    private:
        struct RoomInfo
        {
            RoomRef room;
            // Room이 마지막으로 보고한 상태 (사본)
            GameState state = GameState::Ready;
            int playerCount = 0;
            // 보냈지만 아직 Room이 처리 결과를 보고하지 않은 입장 요청 수 (자리 예약)
            int pendingCount = 0;
        };

        RoomInfo* FindJoinableRoom();
        RoomInfo& CreateRoom();
        bool IsJoinable(const RoomInfo& info) const;
        // 상태별 방 수 게이지 (gameserver_rooms{state}) 증감
        void CountRoomState(GameState state, double delta) const;
        void SendEnterFailure(const User& user, std::uint64_t roomId, std::int32_t returnCode);

        ServerCore::ILoggerRef _log;
        std::weak_ptr<Common::GlobalJobQueue> _jobs; // 새로 만드는 Room에 넘긴다
        Common::GlobalTimer& _timer;
        const GameRuleConfig _ruleConfig;
        const TickConfig _tickConfig; // 새로 만드는 Room에 넘긴다
        const RoomInstruments _instruments; // 새로 만드는 Room에 넘긴다 (계측 핸들)
        const GameResultRecorderRef _recorder; // 새로 만드는 Room에 넘긴다 (null이면 기록 안 함)

        std::unordered_map<std::uint64_t, RoomInfo> _rooms;          // key: roomId
        std::unordered_map<std::uint64_t, std::uint64_t> _userRooms; // userId -> roomId (입장 요청을 보낸 시점부터)
        std::uint64_t _nextRoomId = 1;
    };

    using RoomManagerRef = std::shared_ptr<RoomManager>;
}
