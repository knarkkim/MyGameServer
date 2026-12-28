#include "CombatModule.h"

#include "BotContext.h"
#include "BotPacketRouter.h"
#include "CoreMacro.h"
#include "RoomModule.h"

#include <chrono>
#include <cmath>
#include <numbers>

using namespace ServerCore;

namespace Bot
{
namespace
{
using namespace std::chrono_literals;

// 행동 수치 (임시). TODO : Behavior 프로필 설정으로 분리
constexpr auto THINK_INTERVAL = 100ms;        // 판단 + 이동 입력 전송 주기 (10Hz)
constexpr auto ATTACK_INTERVAL = 250ms;       // 서버 연사 간격(200ms)보다 조금 길게
constexpr auto STRAFE_CHANGE_INTERVAL = 1s;   // 옆걸음 방향을 바꾸는 주기
constexpr float ATTACK_RANGE = 45.0f;         // 서버 사거리(50)보다 조금 짧게
constexpr float PREFERRED_RANGE_MAX = 15.0f;  // 이보다 멀면 다가간다
constexpr float PREFERRED_RANGE_MIN = 6.0f;   // 이보다 가까우면 물러난다

constexpr float RadToDeg(float radians) { return radians * 180.0f / std::numbers::pi_v<float>; }
} // namespace

void CombatModule::RegisterPackets(BotPacketRouter& router)
{
    // 스냅샷은 최신 하나만 의미가 있다: 봇이 밀리면 중간 것은 건너뛴다
    router.OnLatest(protocol::NTF_WORLD_SNAPSHOT, &CombatModule::OnNtfWorldSnapshot);
    // 공격 알림은 나와 관련된 것만 Job으로 (빗나감, 남끼리의 명중은 봇이 쓰지 않는다)
    router.On(protocol::NTF_PLAYER_ATTACK, &CombatModule::OnNtfPlayerAttack, &CombatModule::IsAttackAboutMe);
    router.On(protocol::NTF_PLAYER_RESPAWN, &CombatModule::OnNtfPlayerRespawn);
}

void CombatModule::OnDisconnected()
{
    Stop();
}

void CombatModule::Start(const protocol::NtfGameStart& packet)
{
    Stop(); // 혹시 남은 이전 게임 정리

    _combat = {};
    _combat.active = true;
    _combat.myId = Bot().Get<RoomModule>().GetPlayerId();
    _combat.myTeam = Bot().Get<RoomModule>().GetTeam();
    for (const auto& player : packet.players())
    {
        _combat.teams[player.player_id()] = player.team();
        if (player.player_id() == _combat.myId)
            _combat.wanderYaw = player.transform().yaw();
    }
    _combat.strafe = (_random() % 2 == 0) ? 1.0f : -1.0f;

    // 타이머 스레드에서는 Job만 넣는다. 봇이 사라졌거나 게임이 바뀌었으면(serial) 무시
    ++_serial;
    std::weak_ptr<BotContext> weak = std::static_pointer_cast<BotContext>(Bot().shared_from_this());
    _thinkTimerId = Bot().Timer().ScheduleRepeat(THINK_INTERVAL, [weak, serial = _serial] {
        if (auto self = weak.lock())
            self->DoAsync([self, serial] { self->Get<CombatModule>().Think(serial); });
    });
}

void CombatModule::Stop()
{
    CancelThinkTimer();
    if (!_combat.active)
        return;

    SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] combat stopped. moves={}, attacks={}, hits={}, kills={}, deaths={}",
        Bot().GetId(), _combat.movesSent, _combat.attacksSent, _combat.hits, _combat.kills, _combat.deaths);
    _combat = {};
}

void CombatModule::VerifyResult(const protocol::NtfGameEnd& packet) const
{
    if (!_combat.active)
        return;

    for (const auto& result : packet.results())
    {
        if (result.player_id() != _combat.myId)
            continue;

        // 처치는 전부 NtfPlayerAttack으로 방송되고 TCP라 유실이 없으므로 정확히 같아야 한다
        if (result.kills() != _combat.kills || result.deaths() != _combat.deaths)
        {
            SERVER_LOG_WARNF(Bot().Log(),
                "[Bot {}] result mismatch. server kills={} deaths={}, counted kills={} deaths={}", Bot().GetId(),
                result.kills(), result.deaths(), _combat.kills, _combat.deaths);
        }
        else
        {
            SERVER_LOG_DEBUGF(Bot().Log(), "[Bot {}] result verified. kills={}, deaths={}", Bot().GetId(), result.kills(),
                result.deaths());
        }
        return;
    }

    SERVER_LOG_WARNF(Bot().Log(), "[Bot {}] my result missing in NtfGameEnd. player={}, results={}", Bot().GetId(),
        _combat.myId, packet.results_size());
}

void CombatModule::CancelThinkTimer()
{
    ++_serial; // 이미 큐에 들어간 Think Job도 무효로
    if (_thinkTimerId == Common::GlobalTimer::INVALID_TIMER_ID)
        return;
    Bot().Timer().Cancel(_thinkTimerId);
    _thinkTimerId = Common::GlobalTimer::INVALID_TIMER_ID;
}

// ---------------------------------------------------------------------
// 서버 알림
// ---------------------------------------------------------------------

void CombatModule::OnNtfWorldSnapshot(const protocol::NtfWorldSnapshot& packet)
{
    if (!_combat.active)
        return;

    // UDP가 아니라 순서는 보장되지만, 방어적으로 오래된 스냅샷은 버린다
    if (_combat.hasSnapshot && packet.server_tick() < _combat.snapshotTick)
        return;

    _combat.snapshotTick = packet.server_tick();
    _combat.hasSnapshot = true;
    _combat.enemies.clear();

    for (const auto& state : packet.players())
    {
        const Unit unit{state.player_id(), state.transform().x(), state.transform().y(), state.alive()};
        if (unit.playerId == _combat.myId)
        {
            _combat.me = unit;
            continue;
        }

        // 게임 시작 후 들어온 플레이어는 없으므로 팀을 모르면 무시한다
        const auto team = _combat.teams.find(unit.playerId);
        if (team != _combat.teams.end() && team->second != _combat.myTeam)
            _combat.enemies.push_back(unit);
    }
}

bool CombatModule::IsAttackAboutMe(BotContext& bot, const protocol::NtfPlayerAttack& packet)
{
    if (packet.hit_player_id() == 0)
        return false; // 빗나감: OnNtfPlayerAttack도 무시한다

    const std::uint64_t me = bot.Get<RoomModule>().PublishedPlayerId();
    return me == 0 || packet.attacker_id() == me || packet.hit_player_id() == me;
}

void CombatModule::OnNtfPlayerAttack(const protocol::NtfPlayerAttack& packet)
{
    if (!_combat.active || packet.hit_player_id() == 0)
        return;

    if (packet.attacker_id() == _combat.myId)
    {
        ++_combat.hits;
        if (packet.killed())
            ++_combat.kills;
    }
    if (packet.hit_player_id() == _combat.myId && packet.killed())
    {
        ++_combat.deaths;
        _combat.me.alive = false; // 다음 스냅샷 전에 쏘지 않게
    }
}

void CombatModule::OnNtfPlayerRespawn(const protocol::NtfPlayerRespawn& packet)
{
    if (!_combat.active || packet.player_id() != _combat.myId)
        return;

    _combat.me.alive = true;
    _combat.me.x = packet.transform().x();
    _combat.me.y = packet.transform().y();
}

// ---------------------------------------------------------------------
// 판단
// ---------------------------------------------------------------------

void CombatModule::Think(std::uint64_t serial)
{
    if (serial != _serial || !_combat.active || Bot().GetState() != BotState::Playing)
        return;
    if (!_combat.hasSnapshot || !_combat.me.alive)
        return; // 첫 스냅샷 전이거나 죽어 있다 (서버도 죽은 플레이어의 입력은 무시한다)

    const auto now = Clock::now();
    if (now >= _combat.nextStrafeChangeAt)
    {
        _combat.strafe = -_combat.strafe;
        _combat.nextStrafeChangeAt = now + STRAFE_CHANGE_INTERVAL;
    }

    const Unit* target = FindNearestEnemy();
    if (target == nullptr)
    {
        // 살아 있는 적이 없다: 바라보던 방향으로 천천히 돌면서 걷는다
        _combat.wanderYaw += 15.0f;
        SendMove(1.0f, 0.0f, _combat.wanderYaw);
        return;
    }

    const float dx = target->x - _combat.me.x;
    const float dy = target->y - _combat.me.y;
    const float distance = std::sqrt(dx * dx + dy * dy);
    const float yaw = RadToDeg(std::atan2(dy, dx)); // 서버와 같은 규약: 0 = +x, 반시계

    // 적을 바라본 채 거리를 맞추고 옆걸음 (로컬 입력: forward / right)
    float forward = 0.0f;
    if (distance > PREFERRED_RANGE_MAX)
        forward = 1.0f;
    else if (distance < PREFERRED_RANGE_MIN)
        forward = -1.0f;
    SendMove(forward, _combat.strafe, yaw);

    if (distance <= ATTACK_RANGE && now >= _combat.nextAttackAt)
    {
        SendAttack(yaw);
        _combat.nextAttackAt = now + ATTACK_INTERVAL;
    }
}

const CombatModule::Unit* CombatModule::FindNearestEnemy() const
{
    const Unit* nearest = nullptr;
    float nearestSq = 0.0f;
    for (const auto& enemy : _combat.enemies)
    {
        if (!enemy.alive)
            continue;
        const float dx = enemy.x - _combat.me.x;
        const float dy = enemy.y - _combat.me.y;
        const float distSq = dx * dx + dy * dy;
        if (nearest == nullptr || distSq < nearestSq)
        {
            nearest = &enemy;
            nearestSq = distSq;
        }
    }
    return nearest;
}

void CombatModule::SendMove(float forward, float right, float yaw)
{
    protocol::ReqPlayerMove move;
    move.set_input_seq(_combat.nextInputSeq++);
    move.set_client_tick(_combat.snapshotTick); // TODO : RTT 기반 서버 틱 추정
    move.set_move_forward(forward);
    move.set_move_right(right);
    move.set_yaw(yaw);

    if (Bot().Connection().SendImmediately(protocol::REQ_PLAYER_MOVE, move))
        ++_combat.movesSent;
}

void CombatModule::SendAttack(float yaw)
{
    protocol::ReqPlayerAttack attack;
    attack.set_input_seq(_combat.nextInputSeq++);
    attack.set_client_tick(_combat.snapshotTick);
    attack.set_view_tick(_combat.snapshotTick); // 봇은 보간 없이 마지막 스냅샷을 "보고" 쏜다
    attack.set_yaw(yaw);

    if (Bot().Connection().SendImmediately(protocol::REQ_PLAYER_ATTACK, attack))
        ++_combat.attacksSent;
}
} // namespace Bot
