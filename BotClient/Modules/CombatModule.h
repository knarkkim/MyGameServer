#pragma once

#include "BotModule.h"
#include "GlobalTimer.h"
#include "JobQueue.h"
#include "game_protocol.pb.h"

#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

namespace Bot
{
// 게임 중 행동: 가장 가까운 적을 향해 움직이며 사거리 안이면 쏜다.
// BotFlow가 게임 시작 때 Start, 종료 때 Stop을 부른다. 연결이 끊겨도 멈춘다.
//
// - 판단은 THINK_INTERVAL마다 (GlobalTimer 반복 -> 봇 Job). 타이머 스레드에서는 Job만 넣는다.
// - 월드 상태는 서버의 NtfWorldSnapshot만 믿는다 (봇은 예측 이동을 하지 않는다).
class CombatModule : public BotModule
{
public:
    using BotModule::BotModule;

    static void RegisterPackets(BotPacketRouter& router);

    void OnDisconnected() override;

    void Start(const protocol::NtfGameStart& packet);
    void Stop();
    // 게임 종료 결과의 내 kills/deaths를 봇이 NtfPlayerAttack으로 센 값과 비교한다 (다르면 경고). Stop 전에 부른다
    void VerifyResult(const protocol::NtfGameEnd& packet) const;

    void OnNtfWorldSnapshot(const protocol::NtfWorldSnapshot& packet);
    void OnNtfPlayerAttack(const protocol::NtfPlayerAttack& packet);
    void OnNtfPlayerRespawn(const protocol::NtfPlayerRespawn& packet);

    // IOCP 워커에서 불리는 필터: 봇이 세는 공격 알림(내가 맞혔거나 내가 맞음)만 Job으로 넘긴다.
    // 방 12명 기준 약 1/6만 남는다. 내 id를 아직 모르면 걸러내지 않는다
    static bool IsAttackAboutMe(BotContext& bot, const protocol::NtfPlayerAttack& packet);

private:
    using Clock = Common::JobQueue::Clock;

    struct Unit
    {
        std::uint64_t playerId = 0;
        float x = 0.0f;
        float y = 0.0f;
        bool alive = true;
    };

    // 이번 게임 동안의 상태. Start에서 새로 채우고 Stop / 끊김에서 지운다
    struct CombatState
    {
        bool active = false;
        std::uint64_t myId = 0;
        protocol::Team myTeam = protocol::TEAM_NONE;
        std::unordered_map<std::uint64_t, protocol::Team> teams; // NtfGameStart의 참가자 팀

        std::uint32_t snapshotTick = 0; // 마지막으로 받은 스냅샷 틱 (view_tick으로 보낸다)
        bool hasSnapshot = false;
        Unit me;
        std::vector<Unit> enemies;

        std::uint32_t nextInputSeq = 1;
        Clock::time_point nextAttackAt{};
        Clock::time_point nextStrafeChangeAt{};
        float strafe = 1.0f;     // 옆걸음 방향 (+1 오른쪽 / -1 왼쪽)
        float wanderYaw = 0.0f;  // 적이 안 보일 때 걷는 방향

        // 로그용
        int movesSent = 0;
        int attacksSent = 0;
        int hits = 0;
        int kills = 0;
        int deaths = 0;
    };

    void Think(std::uint64_t serial);
    const Unit* FindNearestEnemy() const;
    void SendMove(float forward, float right, float yaw);
    void SendAttack(float yaw);
    void CancelThinkTimer();

    CombatState _combat;
    std::uint64_t _serial = 0; // Start마다 증가. 지난 게임의 타이머 Job을 걸러낸다
    Common::GlobalTimer::TimerId _thinkTimerId = Common::GlobalTimer::INVALID_TIMER_ID;
    std::mt19937 _random{std::random_device{}()};
};
} // namespace Bot
