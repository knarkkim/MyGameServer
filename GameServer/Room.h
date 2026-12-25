#pragma once

#include "GameState.h"
#include "JobQueue.h"
#include "Player.h"
#include "Types.h"

#include <chrono>
#include <cstdint>
#include <memory>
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
        // 임시 설정값. TODO : ServerConfig로 이동
        static constexpr std::size_t MIN_PLAYERS = 2;
        static constexpr auto COUNTDOWN_TIME = std::chrono::seconds(3);
        static constexpr auto PLAY_TIME = std::chrono::seconds(10);
    
        Room(std::weak_ptr<Common::GlobalJobQueue> global, Common::GlobalTimer& timer, ServerCore::ILoggerRef logger);
    
        void Enter(PlayerRef player);
        void Leave(std::uint64_t playerId);
        void Broadcast(ServerCore::SendBufferRef buffer);
    
    private:
        // ---- 상태 머신 (Job 안에서만) ----
        bool ChangeState(GameState next);
        void OnEnterState(GameState state);
    
        // 타이머 -> Room Job으로 들어오는 콜백. serial이 다르면 이미 지난 상태의 예약이라 무시한다
        void ScheduleStateTimeout(std::chrono::steady_clock::duration delay);
        void OnStateTimeout(std::uint64_t serial);
    
        ServerCore::ILoggerRef _log;
        Common::GlobalTimer& _timer;
    
        std::unordered_map<std::uint64_t, PlayerRef> _players; // key: playerId
    
        GameState _state = GameState::Ready;
        std::uint64_t _stateSerial = 0; // 상태가 바뀔 때마다 증가
    };
    
    using RoomRef = std::shared_ptr<Room>;
}
