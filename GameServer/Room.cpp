#include "Room.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "GlobalTimer.h"

using namespace ServerCore;

namespace GameServer{
    Room::Room(std::weak_ptr<Common::GlobalJobQueue> global, Common::GlobalTimer& timer, ILoggerRef logger)
        : JobQueue(std::move(global)), _log(std::move(logger)), _timer(timer)
    {
    }

    void Room::Enter(PlayerRef player)
    {
        if (player == nullptr)
            return;

        const auto playerId = player->GetId();

        // 게임이 시작된 뒤에는 중간 입장 불가.
        if (_state == GameState::Playing || _state == GameState::Finished)
        {
            SERVER_LOG_INFOF(_log, "Room enter rejected. player={}, state={}", playerId, ToString(_state));
            return;
        }

        _players[playerId] = std::move(player);
        SERVER_LOG_INFOF(_log, "Room enter. player={}, players={}", playerId, _players.size());

        if (_state == GameState::Ready && _players.size() >= MIN_PLAYERS)
            ChangeState(GameState::Countdown);
    }

    void Room::Leave(std::uint64_t playerId)
    {
        // Player는 연결마다 새로 만들어지므로 id만으로 충분하다 (재사용된 Session과 섞이지 않는다)
        if (_players.erase(playerId) == 0)
            return;

        SERVER_LOG_INFOF(_log, "Room leave. player={}, players={}", playerId, _players.size());

        if (_state == GameState::Countdown && _players.size() < MIN_PLAYERS)
            ChangeState(GameState::Ready);
        else if (_state == GameState::Playing && _players.empty())
            ChangeState(GameState::Finished);
    }

    void Room::Broadcast(SendBufferRef buffer)
    {
        for (auto& [playerId, player] : _players)
            player->Send(buffer);
    }

    bool Room::ChangeState(GameState next)
    {
        if (!IsValidTransition(_state, next))
        {
            SERVER_LOG_ERRORF(_log, "Invalid game state transition. {} -> {}", ToString(_state), ToString(next));
            return false;
        }

        SERVER_LOG_INFOF(_log, "Game state {} -> {} (players={})", ToString(_state), ToString(next), _players.size());

        _state = next;
        ++_stateSerial; // 이전 상태에서 걸어 둔 타이머를 무효화
        OnEnterState(next);
        return true;
    }

    void Room::OnEnterState(GameState state)
    {
        switch (state)
        {
        case GameState::Ready:
            break;
        case GameState::Countdown:
            ScheduleStateTimeout(COUNTDOWN_TIME);
            break;
        case GameState::Playing:
            // TODO : S_GameStart 브로드캐스트
            ScheduleStateTimeout(PLAY_TIME);
            break;
        case GameState::Finished:
            // TODO : S_GameEnd 브로드캐스트, GameResult 기록
            break;
        }
    }

    void Room::ScheduleStateTimeout(std::chrono::steady_clock::duration delay)
    {
        // 타이머 콜백은 타이머 스레드에서 실행된다 -> 직접 상태를 바꾸지 않고 Room Job으로 넘긴다.
        // Room은 weak_ptr로 잡아 타이머가 Room 수명을 늘리지 않게 한다.
        auto weak = std::weak_ptr(std::static_pointer_cast<Room>(shared_from_this()));
        const auto serial = _stateSerial;

        _timer.Schedule(delay, [weak, serial] {
            if (auto room = weak.lock())
                room->DoAsync(&Room::OnStateTimeout, serial);
        });
    }

    void Room::OnStateTimeout(std::uint64_t serial)
    {
        if (serial != _stateSerial)
            return; // 그 사이 상태가 바뀌었다 (예: 카운트다운 중 인원 이탈)

        switch (_state)
        {
        case GameState::Countdown:
            ChangeState(GameState::Playing);
            break;
        case GameState::Playing:
            ChangeState(GameState::Finished); // 제한 시간 종료
            break;
        default:
            break;
        }
    }
}

