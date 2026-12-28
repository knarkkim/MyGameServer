#pragma once

#include "FixedTickClock.h"
#include "GameRecord.h"
#include "GameRule.h"
#include "GameState.h"
#include "IProfiler.h"
#include "JobQueue.h"
#include "Player.h"
#include "PlayerInput.h"
#include "ServerConfig.h"
#include "TickStats.h"
#include "Types.h"
#include "User.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Common
{
class GlobalTimer;
}

namespace protocol
{
class PlayerSummary;
class PlayerState;
}

namespace GameServer
{
class RoomManager;
}

// 플레이어들이 모이는 공간이자 게임 한 판. JobQueue를 상속하므로 아래 멤버 함수는 DoAsync로 넣어서
// Job 워커에서 "한 번에 하나씩" 실행된다 -> _players, _state에 lock이 필요 없다.
//
//   room->DoAsync(&Room::Enter, user);
//
// 입장한 User마다 Room이 Player(방 안의 캐릭터)를 만들고, 팀 배정과 스폰(위치/능력치)을 정한다.
//
// 멤버 함수를 다른 스레드에서 직접 호출하면 안 된다.
namespace GameServer {
    // Room이 쓰는 계측 핸들 묶음. main에서 한 번 만들어 RoomManager를 거쳐 모든 Room에 복사해 준다.
    // Profiling 모드가 아니면 빈 핸들이라 PROFILE_SCOPE가 시계도 읽지 않는다.
    struct RoomInstruments
    {
        MetricsLib::ProfileSection update;       // Room::Update 한 번 (깨우기 한 번에 도는 스텝 전부 + 스냅샷)
        MetricsLib::ProfileSection simulateTick; // SimulateTick 한 번 (고정 스텝 하나). update 안에 포함된다

        // SimulateTick 단계별 (모두 simulateTick 안에 포함된다)
        MetricsLib::ProfileSection tickRespawn;        // 부활 처리 + NtfPlayerRespawn
        MetricsLib::ProfileSection tickMovement;       // 이동 적용
        MetricsLib::ProfileSection tickRecordPosition; // 랙 보상용 위치 기록
        MetricsLib::ProfileSection tickAttack;         // 공격 판정 (히트스캔, 피해, NtfPlayerAttack, 종료 처리)

        // Update에서 스텝들을 돈 뒤 한 번 (update 안, simulateTick 밖)
        MetricsLib::ProfileSection tickBroadcastSnapshot; // NtfWorldSnapshot 직렬화 + 전송

        // ---- Metrics (시간이 아닌 값) ----
        // 깨우기 한 번에 돈 SimulateTick 수. 0 = 일찍 깨어남, 1 = 정상, 2 이상 = 밀린 틱을 따라잡는 중
        // (Metrics 모드가 아니면 Null 구현이라 호출해도 아무 일도 하지 않는다. nullptr는 아니다)
        MetricsLib::HistogramRef stepsPerWake;
        // 틱 지연(초): 이번 깨우기에서 처리할 첫 틱이 시작됐어야 할 시각 -> 실제로 처리를 시작한 시각.
        // 타이머가 늦게 깨운 시간 + Job 큐에서 기다린 시간이 합쳐진 값. 커지면 게임이 실제 시간보다 늦게 흐른다
        MetricsLib::HistogramRef tickLag;
        // 따라잡기 상한(maxCatchUpSteps)을 넘어 버린 틱 수 누적. 0이 정상. 늘어나면 게임 시간이 실제 시간보다 늦어진다
        MetricsLib::CounterRef droppedTicks;
        // 타이머가 깨우려 했는데 이전 Update가 아직 Job 큐에서 실행되지 않아 건너뛴 횟수.
        // 늘어나면 Job 워커가 틱 주기(33ms)보다 밀려 있다는 뜻. 타이머 스레드에서 올린다 (atomic이라 안전)
        MetricsLib::CounterRef timerSkipped;

        // 상태별 방 수 (index = GameState). RoomManager가 Room의 보고를 받을 때 갱신한다 (Room은 쓰지 않는다)
        std::array<MetricsLib::GaugeRef, 4> roomsByState;
    };

    class Room : public Common::JobQueue
    {
    public:
        // 게임 틱 (고정 스텝)은 ServerConfig의 TickConfig로 받는다 (tickRate, maxCatchUpSteps).
        // Playing 동안 시뮬레이션은 항상 1/tickRate초 단위로만 진행하고,
        // 깨어나는 시각이 늦거나 이르면 한 번에 도는 스텝 수(0, 1, 2 ...)로 맞춘다.

        // 이동/전투 임시 규칙. TODO : 데이터 테이블 / 설정으로 이동
        static constexpr float ARENA_HALF_WIDTH = 30.0f;  // 맵: x [-30, 30]
        static constexpr float ARENA_HALF_HEIGHT = 20.0f; //     y [-20, 20]
        static constexpr int WEAPON_DAMAGE = 25;
        static constexpr auto FIRE_INTERVAL = std::chrono::milliseconds(200); // 연사 간격 (틱 수는 tickRate로 환산)
        static constexpr float WEAPON_RANGE = 50.0f;
        static constexpr float HIT_RADIUS = 0.5f;                           // 플레이어 판정 원 반지름
        static constexpr auto MAX_REWIND = std::chrono::milliseconds(200);    // 랙 보상 한도 (틱 수는 tickRate로 환산)
        static constexpr std::size_t MAX_PENDING_ATTACKS = 64;              // 틱 사이에 쌓이는 공격 요청 상한

        // RoomManager가 만든다. 입장 결과와 상태 변화를 manager에게 보고한다
        Room(std::uint64_t roomId, std::weak_ptr<RoomManager> manager, std::weak_ptr<Common::GlobalJobQueue> global,
            Common::GlobalTimer& timer, GameRuleConfig ruleConfig, TickConfig tickConfig, GameResultRecorderRef recorder,
            RoomInstruments instruments, ServerCore::ILoggerRef logger);

        // 생성 후 바뀌지 않으므로 어느 스레드에서 읽어도 된다
        std::uint64_t GetId() const { return _roomId; }
    
        // 입장 요청 처리. 결과(ResEnterRoom)는 이 안에서 요청한 사용자에게 보낸다
        void Enter(UserRef user);
        // userId = User::GetId() = Player::GetId()
        void Leave(std::uint64_t userId);
        void Broadcast(ServerCore::SendBufferRef buffer);
        void BroadcastImmediately(ServerCore::SendBufferRef buffer);
        // ---- 인게임 입력 (GameSession 핸들러가 DoAsync로 넣는다. Playing 중일 때만 반영) ----
        // 이동: 바로 위치를 바꾸지 않고 Player에 저장 -> 다음 SimulateTick부터 매 틱 적용
        void OnMoveInput(std::uint64_t userId, MoveInput input);
        // 공격: 모아 두었다가 다음 SimulateTick에서 판정
        void OnAttackInput(std::uint64_t userId, AttackInput input);
    
    private:
        // ---- 상태 머신 (Job 안에서만) ----
        bool ChangeState(GameState next);
        void OnEnterState(GameState state);
    
        // 타이머 -> Room Job으로 들어오는 콜백. serial이 다르면 이미 지난 상태의 예약이라 무시한다
        void ScheduleStateTimeout(std::chrono::steady_clock::duration delay);
        void OnStateTimeout(std::uint64_t serial);

        // 결과를 확정하고 Finished로 전이
        void Finish(const GameResult& result);

        // ---- 게임 틱 (Job 안에서만) ----
        void StartTick(); // Playing 진입 시
        void StopTick();  // Finished 진입 시
        // 타이머가 틱 주기(TickConfig::Interval)마다 DoAsync로 넣는다.
        // FixedTickClock이 알려 주는 만큼 SimulateTick을 0번 이상 돌린다
        void Update();
        // 고정 스텝 한 번. dt는 항상 _tickClock.DeltaSeconds(), tick은 이번에 시뮬레이션하는 틱 번호
        // 게임 진행(이동, 전투)은 여기서 한다
        void SimulateTick(std::uint64_t tick);

        // ---- SimulateTick 단계 (Job 안에서만) ----
        void ProcessRespawns(std::uint64_t tick);
        void ApplyMovement(Player& player, float dt);
        void ProcessAttack(Player& attacker, const AttackInput& input, std::uint64_t tick);
        // 공격자 현재 위치에서 yaw 방향으로 쏜 히트스캔. 적은 rewindTick 시점 위치로 판정 (랙 보상)
        Player* FindHitTarget(const Player& attacker, float yaw, std::uint64_t rewindTick);
        void BroadcastSnapshot();
        void FillPlayerState(const Player& player, protocol::PlayerState& out) const;

        // ---- RoomManager 보고 (Job 안에서만) ----
        void ReportEnterResult(std::uint64_t userId, bool accepted);
        void ReportStatus();

        // ---- 스폰 (Job 안에서만) ----
        // 팀 스폰 지점의 slot번째 자리에 세우고 능력치를 초기값으로 채운다
        void Spawn(Player& player, int slot);
        // 게임 시작 직전 전원을 팀별로 다시 배치 (대기 중 입장/퇴장으로 비어 있는 자리 정리)
        void SpawnAll();

        // ---- 패킷 송신 (Job 안에서만) ----
        void SendEnterResult(const User& user, std::int32_t returnCode);
        void BroadcastExcept(ServerCore::SendBufferRef buffer, std::uint64_t excludePlayerId);
        void BroadcastCountdown(bool started);
        void BroadcastGameStart();
        void BroadcastGameEnd();
        void FillPlayerSummary(const Player& player, protocol::PlayerSummary& out) const;
        void RecordResult(); // Finished에서 결과를 기록기로 넘긴다 (실제 저장은 기록기 스레드)

        // 경기 중 나간 플레이어 (NtfGameEnd 결과에 left_early로 남긴다)
        struct LeftPlayer
        {
            std::uint64_t playerId = 0;
            std::uint64_t accountId = 0;
            Team team = Team::None;
            int kills = 0;
            int deaths = 0;
        };
    
        const std::uint64_t _roomId;
        std::weak_ptr<RoomManager> _manager; // 방이 manager 수명을 붙잡지 않는다
        ServerCore::ILoggerRef _log;
        Common::GlobalTimer& _timer;
        GameResultRecorderRef _recorder; // null이면 기록하지 않는다
    
        std::unordered_map<std::uint64_t, PlayerRef> _players; // key: userId (= Player::GetId())
        GameRule _rule;                                         // 팀 배정, 점수, 승패 판정
        const TickConfig _tickConfig;
        const std::uint64_t _fireIntervalTicks; // FIRE_INTERVAL을 틱으로 환산
        const std::uint64_t _maxRewindTicks;    // MAX_REWIND를 틱으로 환산
        const RoomInstruments _instruments;
        std::optional<GameResult> _result;                    // Finished가 되면 채워진다
    
        GameState _state = GameState::Ready;
        std::uint64_t _stateSerial = 0; // 상태가 바뀔 때마다 증가

        // 이번 판 정보 (Playing 진입 시 초기화)
        std::uint64_t _gameId = 0;
        std::chrono::steady_clock::time_point _gameStartedAt{};
        std::int64_t _gameStartedAtUnixMs = 0; // 기록용 (벽시계)
        std::vector<LeftPlayer> _leftPlayers;

        // 다음 SimulateTick에서 판정할 공격 요청 (userId, 입력)
        std::vector<std::pair<std::uint64_t, AttackInput>> _pendingAttacks;

        // 게임 틱
        std::uint64_t _tickTimerId = 0;        // GlobalTimer 반복 예약 id (0 = 멈춤)
        std::atomic<bool> _updateQueued{false}; // 타이머 스레드와 Room Job이 함께 보는 값 (atomic)

        // 고정 스텝 시간축. CurrentTick() = 이 방의 게임 시간, 클라와 주고받는 인게임 패킷의 기준
        FixedTickClock _tickClock;
        // 틱 통계 (1초마다 Debug 로그). OnSkipped만 타이머 스레드에서 호출
        TickStats _tickStats;
    };
    
    using RoomRef = std::shared_ptr<Room>;
}
