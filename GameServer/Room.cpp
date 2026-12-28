#include "Room.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "GlobalTimer.h"
#include "PacketSerializer.h"
#include "ProtoConvert.h"
#include "ProtoEnumConvert.h"
#include "ReturnCode.h"
#include "RoomManager.h"
#include "TimeUtil.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

using namespace ServerCore;

namespace GameServer{
    namespace
    {
        // 임시 스폰 규칙. TODO : 맵 데이터(팀별 스폰 포인트)로 이동
        //   Blue는 x = -20 에서 +x 방향(yaw 0), Red는 x = +20 에서 -x 방향(yaw 180)
        //   같은 팀은 y축으로 2m 간격, 가운데 정렬
        constexpr float SPAWN_DISTANCE_X = 20.0f;
        constexpr float SPAWN_SPACING_Y = 2.0f;

        // 초기 능력치. TODO : 데이터 테이블에서 읽기
        constexpr Stat INITIAL_STAT{.hp = 100, .maxHp = 100, .speed = 5.0f};

        std::uint64_t GenerateGameId()
        {
            // 임시 id. TODO : 결과 저장소(DB)가 생기면 그쪽 키와 맞춘다
            static std::atomic<std::uint64_t> nextId{1};
            return nextId.fetch_add(1);
        }
    }

    Room::Room(std::uint64_t roomId, std::weak_ptr<RoomManager> manager, std::weak_ptr<Common::GlobalJobQueue> global,
        Common::GlobalTimer& timer, GameRuleConfig ruleConfig, TickConfig tickConfig, GameResultRecorderRef recorder,
        RoomInstruments instruments, ILoggerRef logger)
        : JobQueue(std::move(global)), _roomId(roomId), _manager(std::move(manager)), _log(std::move(logger)),
          _timer(timer), _recorder(std::move(recorder)), _rule(ruleConfig), _tickConfig(tickConfig),
          _fireIntervalTicks(tickConfig.TicksFor(FIRE_INTERVAL)), _maxRewindTicks(tickConfig.TicksFor(MAX_REWIND)),
          _instruments(std::move(instruments)), _tickClock(tickConfig.tickRate, tickConfig.maxCatchUpSteps)
    {
    }

    void Room::Enter(UserRef user)
    {
        if (user == nullptr)
            return;

        const auto playerId = user->GetId();

        if (_players.contains(playerId))
        {
            SendEnterResult(*user, ReturnCode::ALREADY_IN_ROOM);
            ReportEnterResult(playerId, false);
            return;
        }

        // 게임이 시작된 뒤에는 중간 입장 불가.
        if (_state == GameState::Playing || _state == GameState::Finished)
        {
            SERVER_LOG_INFOF(_log, "Room enter rejected. player={}, state={}", playerId, ToString(_state));
            SendEnterResult(*user, ReturnCode::GAME_IN_PROGRESS);
            ReportEnterResult(playerId, false);
            return;
        }

        const Team team = _rule.AddPlayer(playerId);
        if (team == Team::None)
        {
            SERVER_LOG_INFOF(_log, "Room enter rejected. player={}, reason=full ({}/{})", playerId,
                _rule.PlayerCount(), _rule.Config().MaxPlayers());
            SendEnterResult(*user, ReturnCode::ROOM_FULL);
            ReportEnterResult(playerId, false);
            return;
        }

        // 방 안의 캐릭터 생성 + 팀 스폰 지점에 배치
        auto player = std::make_shared<Player>(user, team);
        Spawn(*player, _rule.TeamPlayerCount(team) - 1);
        _players[playerId] = player;
        user->SetRoom(std::static_pointer_cast<Room>(shared_from_this())); // 인게임 패킷 라우팅용
        SERVER_LOG_INFOF(_log, "Room enter. room={}, player={}, team={}, players={} (Blue {} : Red {})", _roomId, playerId,
            ToString(team), _players.size(), _rule.TeamPlayerCount(Team::Blue), _rule.TeamPlayerCount(Team::Red));

        // 1) 들어온 본인에게: 결과 + 내 팀 + 현재 방 상태와 인원 목록
        SendEnterResult(*user, ReturnCode::OK);

        // 2) 먼저 있던 사람들에게: 새 플레이어 알림
        protocol::NtfPlayerEnterRoom ntf;
        FillPlayerSummary(*player, *ntf.mutable_player());
        BroadcastExcept(protocol::PacketSerializer::Serialize(protocol::NTF_PLAYER_ENTER, ntf), playerId);

        ReportEnterResult(playerId, true);

        if (_state == GameState::Ready && _rule.CanStart())
            ChangeState(GameState::Countdown); // 상태 보고는 ChangeState 안에서
        else
            ReportStatus();
    }

    void Room::Leave(std::uint64_t playerId)
    {
        // Player는 연결마다 새로 만들어지므로 id만으로 충분하다 (재사용된 Session과 섞이지 않는다)
        const auto it = _players.find(playerId);
        if (it == _players.end())
            return;

        const PlayerRef player = it->second;
        _players.erase(it);
        player->GetUser()->SetRoom({});

        const Team team = _rule.GetTeam(playerId);
        _rule.RemovePlayer(playerId);
        SERVER_LOG_INFOF(_log, "Room leave. room={}, player={}, team={}, players={}", _roomId, playerId, ToString(team),
            _players.size());

        if (_state == GameState::Playing)
            _leftPlayers.push_back(
                LeftPlayer{playerId, player->GetUser()->GetAccountId(), team, player->Kills(), player->Deaths()});

        protocol::NtfPlayerLeaveRoom ntf;
        ntf.set_player_id(playerId);
        BroadcastImmediately(protocol::PacketSerializer::Serialize(protocol::NTF_PLAYER_LEAVE, ntf));

        if (_state == GameState::Countdown && !_rule.CanStart())
        {
            ChangeState(GameState::Ready);
        }
        else if (_state == GameState::Playing)
        {
            if (auto result = _rule.CheckForfeit())
                Finish(*result);
        }

        ReportStatus(); // 인원 변화 (상태가 바뀌었다면 최신 상태로 한 번 더 보고)
    }

    void Room::Broadcast(SendBufferRef buffer)
    {
        if (buffer == nullptr)
            return;

        // 같은 SendBuffer를 모두에게 보낸다 (직렬화는 한 번만)
        for (auto& [playerId, player] : _players)
            player->Send(buffer);
    }

    void Room::BroadcastImmediately(SendBufferRef buffer)
    {
        if (buffer == nullptr)
            return;

        // 같은 SendBuffer를 모두에게 보낸다 (직렬화는 한 번만)
        for (auto& [playerId, player] : _players)
            player->SendImmediately(buffer);
    }

    void Room::BroadcastExcept(SendBufferRef buffer, std::uint64_t excludePlayerId)
    {
        if (buffer == nullptr)
            return;

        for (auto& [playerId, player] : _players)
        {
            if (playerId != excludePlayerId)
                player->SendImmediately(buffer);
        }
    }

    void Room::OnMoveInput(std::uint64_t userId, MoveInput input)
    {
        if (_state != GameState::Playing)
            return;

        // 라우팅 캐시는 사본이므로 정말 이 방에 있는지 다시 확인한다
        const auto it = _players.find(userId);
        if (it == _players.end())
            return;

        // NaN/무한대 같은 비정상 값은 버린다 (이동 계산을 오염시키지 않게)
        if (!std::isfinite(input.forward) || !std::isfinite(input.right) || !std::isfinite(input.yaw))
            return;

        it->second->AcceptMoveInput(input); // 오래된/중복 순번이면 무시된다
    }

    void Room::OnAttackInput(std::uint64_t userId, AttackInput input)
    {
        if (_state != GameState::Playing || !std::isfinite(input.yaw))
            return;
        if (!_players.contains(userId) || _pendingAttacks.size() >= MAX_PENDING_ATTACKS)
            return;

        _pendingAttacks.emplace_back(userId, input);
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

        SERVER_LOG_INFOF(_log, "Game state {} -> {} (room={}, players={})", ToString(_state), ToString(next), _roomId,
            _players.size());

        _state = next;
        ++_stateSerial; // 이전 상태에서 걸어 둔 타이머를 무효화
        OnEnterState(next);
        ReportStatus();
        return true;
    }

    void Room::OnEnterState(GameState state)
    {
        switch (state)
        {
        case GameState::Ready:
            // Ready로 들어오는 경우는 카운트다운 취소(인원 부족)뿐이다
            BroadcastCountdown(false);
            break;
        case GameState::Countdown:
            BroadcastCountdown(true);
            ScheduleStateTimeout(_rule.Config().countdownTime);
            break;
        case GameState::Playing:
            _gameId = GenerateGameId();
            _gameStartedAt = std::chrono::steady_clock::now();
            _gameStartedAtUnixMs = NowUnixMs();
            _leftPlayers.clear();
            _pendingAttacks.clear();
            _rule.ResetScore();
            SpawnAll();
            BroadcastGameStart();
            ScheduleStateTimeout(_rule.Config().matchTime);
            StartTick();
            break;
        case GameState::Finished:
            StopTick();
            if (!_result)
            {
                SERVER_LOG_ERRORF(_log, "Game finished without result. game_id={}", _gameId);
                break;
            }
            SERVER_LOG_INFOF(_log, "Game result. game_id={}, winner={}, reason={}, score Blue {} : Red {}", _gameId,
                _result->winner == Team::None ? "Draw" : ToString(_result->winner), ToString(_result->reason),
                _result->blueScore, _result->redScore);
            BroadcastGameEnd();
            RecordResult();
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

    // ---------------------------------------------------------------------
    // 게임 틱
    // ---------------------------------------------------------------------

    void Room::StartTick()
    {
        if (_tickTimerId != 0)
            return;

        const auto now = std::chrono::steady_clock::now();
        _tickClock.Start(now);
        _tickStats.Reset(now, _tickClock.CurrentTick(), _tickClock.TotalDroppedTicks());
        _updateQueued.store(false);

        // 타이머 콜백은 타이머 스레드에서 실행된다 -> Room 상태는 건드리지 않고 Update를 Job으로 넣기만 한다.
        // Room은 weak_ptr로 잡아 타이머가 Room 수명을 늘리지 않게 한다.
        auto weak = std::weak_ptr(std::static_pointer_cast<Room>(shared_from_this()));
        _tickTimerId = _timer.ScheduleRepeat(_tickConfig.Interval(), [weak] {
            auto room = weak.lock();
            if (room == nullptr)
                return;

            // 이전 Update가 아직 실행되지 않았으면 하나 더 넣지 않는다 (Update가 큐에 쌓이지 않게).
            // 건너뛴 시간은 다음 Update에서 FixedTickClock이 스텝을 더 돌려 따라잡는다.
            if (room->_updateQueued.exchange(true))
            {
                room->_tickStats.OnSkipped();
                room->_instruments.timerSkipped->Increment(); // gameserver_tick_timer_skipped_total
                return;
            }
            room->DoAsync(&Room::Update);
        });

        SERVER_LOG_INFOF(_log, "Tick started. room={}, rate={}Hz", _roomId, _tickConfig.tickRate);
    }

    void Room::StopTick()
    {
        if (_tickTimerId == 0)
            return;

        _timer.Cancel(_tickTimerId);
        _tickTimerId = 0;
        SERVER_LOG_INFOF(_log, "Tick stopped. room={}, ticks={}, dropped={}", _roomId, _tickClock.CurrentTick(),
            _tickClock.TotalDroppedTicks());
    }

    void Room::Update()
    {
        PROFILE_SCOPE(_instruments.update);

        // 다음 깨우기부터 다시 넣을 수 있게 먼저 내린다
        _updateQueued.store(false);

        // StopTick 직전에 넣어진 Update가 늦게 실행될 수 있다
        if (_state != GameState::Playing)
            return;

        const auto now = std::chrono::steady_clock::now();

        // 틱 지연: 다음 틱(이번에 처리할 첫 틱)이 시작됐어야 할 시각과 지금의 차이.
            // Advance가 틱을 버리면 epoch를 밀기 때문에 Advance 전에 계산한다
        const auto dueAt = _tickClock.TimeOf(_tickClock.CurrentTick() + 1);

        // 목표 틱까지 고정 dt로 진행. 늦게 깨어나면 여러 번, 일찍 깨어나면 0번
        const auto advance = _tickClock.Advance(now);

        _instruments.stepsPerWake->Observe(static_cast<double>(advance.steps));

        if (advance.steps > 0) { // 일찍 깨어나 처리할 틱이 없으면 지연도 없다
            _instruments.tickLag->Observe(std::chrono::duration<double>(now - dueAt).count());
        }

        for (int i = 0; i < advance.steps; ++i)
        {
            SimulateTick(advance.firstTick + static_cast<std::uint64_t>(i));
            if (_state != GameState::Playing)
                return; // 경기가 끝났다 (목표 킬, 기권). 남은 스텝은 돌리지 않는다
        }

        if (advance.droppedTicks > 0)
        {
            _instruments.droppedTicks->Increment(static_cast<double>(advance.droppedTicks));
            SERVER_LOG_WARNF(_log, "Tick overrun. room={}, dropped={} ticks, tick={}", _roomId, advance.droppedTicks,
                _tickClock.CurrentTick());
        }

        // 이번 깨우기에서 진행한 마지막 틱 기준으로 한 번 보낸다 (스텝을 여러 번 돌았어도 스냅샷은 하나)
        if (advance.steps > 0)
            BroadcastSnapshot();

        _tickStats.OnWake(now, advance.steps);
        if (const auto report = _tickStats.TryCollect(now, _tickClock.CurrentTick(), _tickClock.TotalDroppedTicks()))
        {
            // 목표: steps ≈ tickRate, max_steps 1~2, dropped 0.
            // wakes가 tickRate보다 적고 max_steps가 크면 깨우기가 늦거나(타이머 해상도) Job이 밀린 것
            SERVER_LOG_DEBUGF(_log,
                "Tick stats. room={}, tick={}, steps={}, wakes={}, max_steps={}, max_wake_interval={}us, dropped={}, skipped={}",
                _roomId, report->tick, report->steps, report->wakes, report->maxSteps,
                std::chrono::duration_cast<std::chrono::microseconds>(report->maxWakeInterval).count(), report->dropped,
                report->skipped);
        }
    }

    void Room::SimulateTick(std::uint64_t tick)
    {
        PROFILE_SCOPE(_instruments.simulateTick);

        const float dt = _tickClock.DeltaSeconds(); // 항상 같다 -> 결과가 깨어나는 시각과 무관

        // 단계마다 { } 블록으로 감싸 구간을 잰다 (블록이 끝날 때 기록)

        // 1) 부활 시간이 된 플레이어 부활 (NtfPlayerRespawn 전송 포함)
        {
            PROFILE_SCOPE(_instruments.tickRespawn);
            ProcessRespawns(tick);
        }

        // 2) 이동: 마지막으로 받은 이동 입력을 고정 dt로 적용 (서버가 위치를 계산)
        {
            PROFILE_SCOPE(_instruments.tickMovement);
            for (auto& [playerId, player] : _players)
            {
                if (player->IsAlive())
                    ApplyMovement(*player, dt);
            }
        }

        // 3) 이 틱의 위치 기록 (랙 보상 되감기용)
        {
            PROFILE_SCOPE(_instruments.tickRecordPosition);
            for (auto& [playerId, player] : _players)
                player->RecordPosition(tick);
        }

        // 4) 공격 판정. 판정 중 경기가 끝날 수 있다 (목표 킬 -> 종료 처리 / 결과 기록까지 이 구간에 포함)
        {
            PROFILE_SCOPE(_instruments.tickAttack);
            auto attacks = std::move(_pendingAttacks);
            _pendingAttacks.clear();
            for (const auto& [userId, input] : attacks)
            {
                if (_state != GameState::Playing)
                    break;
                const auto it = _players.find(userId);
                if (it != _players.end())
                    ProcessAttack(*it->second, input, tick);
            }
        }

        // TODO : 입력을 tick 단위로 버퍼링(client_tick 기준 적용), 충돌/지형
    }

    // ---------------------------------------------------------------------
    // 이동 / 전투
    // ---------------------------------------------------------------------

    void Room::ProcessRespawns(std::uint64_t tick)
    {
        for (auto& [playerId, player] : _players)
        {
            if (player->IsAlive() || tick < player->RespawnTick())
                continue;

            // 같은 팀끼리 겹치지 않게 id로 자리를 고른다 (임시)
            Spawn(*player, static_cast<int>(playerId % static_cast<std::uint64_t>(_rule.Config().teamSize)));
            player->Revive();

            protocol::NtfPlayerRespawn ntf;
            ntf.set_server_tick(static_cast<std::uint32_t>(tick));
            ntf.set_player_id(playerId);
            ::ToProto(player->GetTransform(), *ntf.mutable_transform());
            ntf.set_hp(player->GetStat().hp);
            Broadcast(protocol::PacketSerializer::Serialize(protocol::NTF_PLAYER_RESPAWN, ntf));
        }
    }

    void Room::ApplyMovement(Player& player, float dt)
    {
        const MoveInput& input = player.GetMoveInput();

        // 방향벡터 변환
        float forward = input.forward;
        float right = input.right;
        const float length = std::sqrt(forward * forward + right * right);
        if (length > 1.0f)
        {
            forward /= length;
            right /= length;
        }

        // 바라보는 방향으로 회전 -> 월드 이동 벡터.
        //    yaw 0 = 오른쪽, 반시계 증가 (FindHitTarget과 같은 규약). 앞 = (cos, sin), 오른쪽 = (sin, -cos)
        const float yaw = NormalizeYaw(input.yaw);
        const float radians = yaw * std::numbers::pi_v<float> / 180.0f;
        const float cosYaw = std::cos(radians);
        const float sinYaw = std::sin(radians);
        const float moveX = forward * cosYaw + right * sinYaw;
        const float moveY = forward * sinYaw - right * cosYaw;

        const float distance = player.GetStat().speed * dt; // 한 틱에 움직일 수 있는 최대 거리
        Transform& transform = player.MutableTransform();
        transform.position.x = std::clamp(transform.position.x + moveX * distance, -ARENA_HALF_WIDTH, ARENA_HALF_WIDTH);
        transform.position.y = std::clamp(transform.position.y + moveY * distance, -ARENA_HALF_HEIGHT, ARENA_HALF_HEIGHT);
        transform.yaw = yaw;
    }

    void Room::ProcessAttack(Player& attacker, const AttackInput& input, std::uint64_t tick)
    {
        if (!attacker.CanAttack(tick))
            return; // 죽었거나 연사 간격 전
        attacker.SetNextAttackTick(tick + _fireIntervalTicks);

        // 랙 보상: 쏜 사람이 보던 틱으로 적 위치를 되감는다.
        // 클라가 보낸 틱은 믿지 않고 [tick - _maxRewindTicks, tick] 범위로 자른다 (과거로 되감아 쏘기 방지)
        const std::uint64_t oldest = tick > _maxRewindTicks ? tick - _maxRewindTicks : 0;
        const std::uint64_t rewindTick = std::clamp(static_cast<std::uint64_t>(input.viewTick), oldest, tick);

        const float yaw = NormalizeYaw(input.yaw);
        Player* target = FindHitTarget(attacker, yaw, rewindTick);

        protocol::NtfPlayerAttack ntf;
        ntf.set_server_tick(static_cast<std::uint32_t>(tick));
        ntf.set_attacker_id(attacker.GetId());
        ntf.set_yaw(yaw);

        std::optional<GameResult> finished;
        if (target != nullptr)
        {
            Stat& stat = target->MutableStat();
            stat.hp = (std::max)(0, stat.hp - WEAPON_DAMAGE);
            const bool killed = stat.hp == 0;

            ntf.set_hit_player_id(target->GetId());
            ntf.set_damage(WEAPON_DAMAGE);
            ntf.set_target_hp(stat.hp);
            ntf.set_killed(killed);

            if (killed)
            {
                const auto respawnTicks = _tickConfig.TicksFor(_rule.Config().respawnDelay);
                target->Die(tick + respawnTicks);
                target->AddDeath();
                attacker.AddKill();
                finished = _rule.OnKill(attacker.GetId(), target->GetId()); // 팀 점수 +1, 목표 킬이면 결과

                SERVER_LOG_DEBUGF(_log, "Kill. room={}, tick={}, killer={}, victim={}, score Blue {} : Red {}", _roomId,
                    tick, attacker.GetId(), target->GetId(), _rule.Score(Team::Blue), _rule.Score(Team::Red));
            }
        }
        ntf.set_blue_score(_rule.Score(Team::Blue));
        ntf.set_red_score(_rule.Score(Team::Red));
        Broadcast(protocol::PacketSerializer::Serialize(protocol::NTF_PLAYER_ATTACK, ntf));

        if (finished)
            Finish(*finished);
    }

    Player* Room::FindHitTarget(const Player& attacker, float yaw, std::uint64_t rewindTick)
    {
        // 쏘는 위치는 서버의 현재 위치, 맞는 쪽은 되감은 위치 (일반적인 FPS 랙 보상)
        const Vec2 origin = attacker.GetTransform().position;
        const float radians = yaw * std::numbers::pi_v<float> / 180.0f;
        const float dirX = std::cos(radians);
        const float dirY = std::sin(radians);

        Player* nearest = nullptr;
        float nearestDistance = WEAPON_RANGE;

        for (auto& [playerId, candidate] : _players)
        {
            if (candidate->GetTeam() == attacker.GetTeam() || !candidate->IsAlive())
                continue;

            // 되감은 틱의 위치. 기록이 없으면(입장 직후 등) 현재 위치
            Vec2 position = candidate->GetTransform().position;
            if (const auto* sample = candidate->PositionAt(rewindTick))
            {
                if (!sample->alive)
                    continue; // 그 시점엔 죽어 있었다
                position = sample->position;
            }

            // 광선과 원의 교차: 광선 방향으로의 거리(along)와 광선에서 떨어진 거리(perpendicular)
            const float toX = position.x - origin.x;
            const float toY = position.y - origin.y;
            const float along = toX * dirX + toY * dirY;
            if (along < 0.0f || along > nearestDistance)
                continue; // 뒤쪽이거나, 이미 찾은 대상보다 멀다
            const float perpendicularSq = (toX * toX + toY * toY) - along * along;
            if (perpendicularSq > HIT_RADIUS * HIT_RADIUS)
                continue;

            nearest = candidate.get();
            nearestDistance = along;
        }
        return nearest;
    }

    void Room::BroadcastSnapshot()
    {
        PROFILE_SCOPE(_instruments.tickBroadcastSnapshot);
        protocol::NtfWorldSnapshot ntf;
        ntf.set_server_tick(static_cast<std::uint32_t>(_tickClock.CurrentTick()));
        for (const auto& [playerId, player] : _players)
            FillPlayerState(*player, *ntf.add_players());

        BroadcastImmediately(protocol::PacketSerializer::Serialize(protocol::NTF_WORLD_SNAPSHOT, ntf));
    }

    void Room::FillPlayerState(const Player& player, protocol::PlayerState& out) const
    {
        out.set_player_id(player.GetId());
        ::ToProto(player.GetTransform(), *out.mutable_transform());
        out.set_hp(player.GetStat().hp);
        out.set_alive(player.IsAlive());
        out.set_last_input_seq(player.LastMoveSeq());
    }

    // ---------------------------------------------------------------------
    // RoomManager 보고
    // ---------------------------------------------------------------------

    void Room::ReportEnterResult(std::uint64_t userId, bool accepted)
    {
        if (auto manager = _manager.lock())
            manager->DoAsync(&RoomManager::OnEnterResult, _roomId, userId, accepted);
    }

    void Room::ReportStatus()
    {
        if (auto manager = _manager.lock())
            manager->DoAsync(&RoomManager::OnRoomStatus, _roomId, _state, static_cast<int>(_players.size()));
    }

    // ---------------------------------------------------------------------
    // 스폰
    // ---------------------------------------------------------------------

    void Room::Spawn(Player& player, int slot)
    {
        const bool isBlue = player.GetTeam() == Team::Blue;
        const float centerOffset = (static_cast<float>(_rule.Config().teamSize) - 1.0f) / 2.0f;

        player.MutableTransform() = Transform{
            .position = {isBlue ? -SPAWN_DISTANCE_X : SPAWN_DISTANCE_X,
                (static_cast<float>(slot) - centerOffset) * SPAWN_SPACING_Y},
            .yaw = isBlue ? 0.0f : 180.0f,
        };
        player.MutableStat() = INITIAL_STAT;
    }

    void Room::SpawnAll()
    {
        int blueSlot = 0;
        int redSlot = 0;
        for (auto& [playerId, player] : _players)
            Spawn(*player, player->GetTeam() == Team::Blue ? blueSlot++ : redSlot++);
    }

    // ---------------------------------------------------------------------
    // 패킷 송신
    // ---------------------------------------------------------------------

    void Room::FillPlayerSummary(const Player& player, protocol::PlayerSummary& out) const
    {
        out.set_player_id(player.GetId());
        out.set_team(ToProto(player.GetTeam()));
        ::ToProto(player.GetTransform(), *out.mutable_transform());
        ::ToProto(player.GetStat(), *out.mutable_stat());
        out.mutable_stat()->set_player_id(player.GetId());
    }

    void Room::SendEnterResult(const User& user, std::int32_t returnCode)
    {
        protocol::ResEnterRoom res;
        res.set_return_code(returnCode);
        res.set_room_id(_roomId);
        res.set_player_id(user.GetId());

        if (returnCode == ReturnCode::OK)
        {
            res.set_team(ToProto(_rule.GetTeam(user.GetId())));
            res.set_room_state(ToProto(_state));
            for (const auto& [playerId, member] : _players)
                FillPlayerSummary(*member, *res.add_players());
        }

        if (auto buffer = protocol::PacketSerializer::Serialize(protocol::RES_ENTER_ROOM, res))
            user.SendImmediately(buffer);
    }

    void Room::BroadcastCountdown(bool started)
    {
        protocol::NtfCountdown ntf;
        ntf.set_started(started);
        ntf.set_server_time_ms(NowUnixMs());
        ntf.set_duration_ms(started ? ToMs32(_rule.Config().countdownTime) : 0);

        BroadcastImmediately(protocol::PacketSerializer::Serialize(protocol::NTF_COUNTDOWN, ntf));
    }

    void Room::BroadcastGameStart()
    {
        protocol::NtfGameStart ntf;
        ntf.set_game_id(_gameId);
        ntf.set_server_time_ms(NowUnixMs());
        ntf.set_match_time_ms(ToMs32(_rule.Config().matchTime));
        ntf.set_target_kills(_rule.Config().targetKills);
        for (const auto& [playerId, player] : _players)
            FillPlayerSummary(*player, *ntf.add_players());

        BroadcastImmediately(protocol::PacketSerializer::Serialize(protocol::NTF_GAME_START, ntf));
    }

    void Room::RecordResult()
    {
        if (_recorder == nullptr)
            return;

        // 값으로 만들어 넘긴다 -> 기록기 스레드가 Room/Player를 건드리지 않는다
        GameRecord record;
        record.gameId = _gameId;
        record.roomId = _roomId;
        record.startedAtUnixMs = _gameStartedAtUnixMs;
        record.endedAtUnixMs = NowUnixMs();
        record.playTimeMs = ToMs32(std::chrono::steady_clock::now() - _gameStartedAt);
        record.result = *_result;

        record.players.reserve(_players.size() + _leftPlayers.size());
        for (const auto& [playerId, player] : _players)
        {
            record.players.push_back(PlayerRecord{playerId, player->GetUser()->GetAccountId(), player->GetTeam(),
                player->Kills(), player->Deaths(), false});
        }
        for (const auto& left : _leftPlayers)
            record.players.push_back(PlayerRecord{left.playerId, left.accountId, left.team, left.kills, left.deaths, true});

        _recorder->Record(std::move(record));
    }

    void Room::BroadcastGameEnd()
    {
        protocol::NtfGameEnd ntf;
        ntf.set_game_id(_gameId);
        ntf.set_win_team(ToProto(_result->winner));
        ntf.set_reason(ToProto(_result->reason));
        ntf.set_blue_score(_result->blueScore);
        ntf.set_red_score(_result->redScore);
        ntf.set_play_time_ms(ToMs32(std::chrono::steady_clock::now() - _gameStartedAt));

        for (const auto& [playerId, player] : _players)
        {
            auto* result = ntf.add_results();
            result->set_player_id(playerId);
            result->set_team(ToProto(player->GetTeam()));
            result->set_kills(player->Kills());
            result->set_deaths(player->Deaths());
        }
        for (const auto& left : _leftPlayers)
        {
            auto* result = ntf.add_results();
            result->set_player_id(left.playerId);
            result->set_team(ToProto(left.team));
            result->set_kills(left.kills);
            result->set_deaths(left.deaths);
            result->set_left_early(true);
        }

        BroadcastImmediately(protocol::PacketSerializer::Serialize(protocol::NTF_GAME_END, ntf));
    }
}
