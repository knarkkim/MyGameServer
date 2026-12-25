#pragma once

#include "GameRule.h"
#include "GameState.h"
#include "JobQueue.h"
#include "Player.h"
#include "Types.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>

namespace Common
{
class GlobalTimer;
}

// 플레이어들이 모이는 공간이자 게임 한 판. JobQueue를 상속하므로 아래 멤버 함수는 DoAsync로 넣어서
// Job 워커에서 "한 번에 하나씩" 실행된다 -> _players, _state에 lock이 필요 없다.
//
//   room->DoAsync(&Room::Enter, player);
//
// 멤버 함수를 다른 스레드에서 직접 호출하면 안 된다.
namespace GameServer {
    class Room : public Common::JobQueue
    {
    public:
        Room(std::weak_ptr<Common::GlobalJobQueue> global, Common::GlobalTimer& timer, GameRuleConfig ruleConfig,
            ServerCore::ILoggerRef logger);
    
        void Enter(PlayerRef player);
        void Leave(std::uint64_t playerId);
        void Broadcast(ServerCore::SendBufferRef buffer);
        // 처치 발생 (전투 구현 시 호출). Playing 중일 때만 반영
        void OnKill(std::uint64_t killerId, std::uint64_t victimId);
    
    private:
        // ---- 상태 머신 (Job 안에서만) ----
        bool ChangeState(GameState next);
        void OnEnterState(GameState state);
    
        // 타이머 -> Room Job으로 들어오는 콜백. serial이 다르면 이미 지난 상태의 예약이라 무시한다
        void ScheduleStateTimeout(std::chrono::steady_clock::duration delay);
        void OnStateTimeout(std::uint64_t serial);

        // 결과를 확정하고 Finished로 전이
        void Finish(const GameResult& result);
    
        ServerCore::ILoggerRef _log;
        Common::GlobalTimer& _timer;
    
        std::unordered_map<std::uint64_t, PlayerRef> _players; // key: playerId
        GameRule _rule;                                         // 팀 배정, 점수, 승패 판정
        std::optional<GameResult> _result;                    // Finished가 되면 채워진다
    
        GameState _state = GameState::Ready;
        std::uint64_t _stateSerial = 0; // 상태가 바뀔 때마다 증가
    };
    
    using RoomRef = std::shared_ptr<Room>;
}
