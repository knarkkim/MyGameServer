#include "Room.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "GlobalTimer.h"

using namespace ServerCore;

namespace GameServer{
    Room::Room(std::weak_ptr<Common::GlobalJobQueue> global, Common::GlobalTimer& timer, GameRuleConfig ruleConfig,
        ILoggerRef logger)
        : JobQueue(std::move(global)), _log(std::move(logger)), _timer(timer), _rule(ruleConfig)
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

        const Team team = _rule.AddPlayer(playerId);
        if (team == Team::None)
        {
            SERVER_LOG_INFOF(_log, "Room enter rejected. player={}, reason=full ({}/{})", playerId,
                _rule.PlayerCount(), _rule.Config().MaxPlayers());
            return;
        }

        _players[playerId] = std::move(player);
        SERVER_LOG_INFOF(_log, "Room enter. player={}, team={}, players={} (Blue {} : Red {})", playerId,
            ToString(team), _players.size(), _rule.TeamPlayerCount(Team::Blue), _rule.TeamPlayerCount(Team::Red));

        if (_state == GameState::Ready && _rule.CanStart())
            ChangeState(GameState::Countdown);
    }

    void Room::Leave(std::uint64_t playerId)
    {
        // Player는 연결마다 새로 만들어지므로 id만으로 충분하다 (재사용된 Session과 섞이지 않는다)
        if (_players.erase(playerId) == 0)
            return;

        const Team team = _rule.GetTeam(playerId);
        _rule.RemovePlayer(playerId);
        SERVER_LOG_INFOF(_log, "Room leave. player={}, team={}, players={}", playerId, ToString(team), _players.size());

        if (_state == GameState::Countdown && !_rule.CanStart())
        {
            ChangeState(GameState::Ready);
        }
        else if (_state == GameState::Playing)
        {
            if (auto result = _rule.CheckForfeit())
                Finish(*result);
        }
    }

    void Room::Broadcast(SendBufferRef buffer)
    {
        for (auto& [playerId, player] : _players)
            player->Send(buffer);
    }

    void Room::OnKill(std::uint64_t killerId, std::uint64_t victimId)
    {
        if (_state != GameState::Playing)
            return;

        auto killResult = _rule.OnKill(killerId, victimId);
        SERVER_LOG_DEBUGF(_log, "Kill. killer={}, victim={}, score Blue {} : Red {}", killerId, victimId,
            _rule.Score(Team::Blue), _rule.Score(Team::Red));

        if (killResult)
            Finish(*killResult);
    }

    void Room::Finish(const GameResult& result)
    {
        _result = result;
        ChangeState(GameState::Finished);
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
            ScheduleStateTimeout(_rule.Config().countdownTime);
            break;
        case GameState::Playing:
            // TODO : S_GameStart 브로드캐스트
            _rule.ResetScore();
            ScheduleStateTimeout(_rule.Config().matchTime);
            break;
        case GameState::Finished:
            // TODO : S_GameEnd 브로드캐스트, GameResult 기록
            if (!_result)
            {
                SERVER_LOG_ERRORF(_log, "Game result. winner={}, reason={}, score Blue {} : Red {}",
                    _result->winner == Team::None ? "Draw" : ToString(_result->winner), ToString(_result->reason),
                    _result->blueScore, _result->redScore);
            }
            else
            {
                SERVER_LOG_INFOF(_log, "Game result. winner={}, reason={}, score Blue {} : Red {}",
                    _result->winner == Team::None ? "Draw" : ToString(_result->winner), ToString(_result->reason),
                    _result->blueScore, _result->redScore);
            }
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
            Finish(_rule.OnTimeUp()); // 경기 시간 종료 -> 점수 비교
            break;
        default:
            break;
        }
    }
}

