#pragma once

#include "GameRule.h"
#include "GameTypes.h"
#include "PlayerInput.h"
#include "Types.h"
#include "User.h"

#include <array>
#include <cstdint>
#include <memory>

// 게임 안의 플레이어(캐릭터). Room이 입장 시 만들고 퇴장할 때 버린다.
//
//   Session(연결) -> User(로그인) -> Player(방 안의 캐릭터, Room 소유)
//
// 위치/능력치/팀/전적처럼 "이번 방, 이번 판"의 상태를 갖는다.
// 모든 상태는 이 Player가 속한 Room의 Job 안에서만 읽고 쓴다 -> lock 없음.
namespace GameServer
{
    class Player
    {
    public:
        Player(UserRef user, Team team);

        Player(const Player&) = delete;
        Player& operator=(const Player&) = delete;

        // 방 안에서의 식별자 = User id (로그인마다 고유)
        std::uint64_t GetId() const { return _user->GetId(); }
        const UserRef& GetUser() const { return _user; }
        bool Send(ServerCore::SendBufferRef buffer) const { return _user->Send(std::move(buffer)); }
        bool SendImmediately(ServerCore::SendBufferRef buffer) const { return _user->SendImmediately(std::move(buffer)); }


        Team GetTeam() const { return _team; }

        const Transform& GetTransform() const { return _transform; }
        Transform& MutableTransform() { return _transform; }

        const Stat& GetStat() const { return _stat; }
        Stat& MutableStat() { return _stat; }

        // ---- 이동 입력 ----
        // 순번이 이전보다 크면 받아들인다(오래된/중복 입력은 false). 받은 입력은 다음 입력이 올 때까지 매 틱 적용
        bool AcceptMoveInput(const MoveInput& input);
        const MoveInput& GetMoveInput() const { return _moveInput; }
        std::uint32_t LastMoveSeq() const { return _moveInput.seq; }

        // ---- 생존 / 부활 / 공격 쿨다운 ----
        bool IsAlive() const { return _alive; }
        std::uint64_t RespawnTick() const { return _respawnTick; }
        void Die(std::uint64_t respawnTick);
        void Revive();
        bool CanAttack(std::uint64_t tick) const { return _alive && tick >= _nextAttackTick; }
        void SetNextAttackTick(std::uint64_t tick) { _nextAttackTick = tick; }

        // ---- 전적 ----
        int Kills() const { return _kills; }
        int Deaths() const { return _deaths; }
        void AddKill() { ++_kills; }
        void AddDeath() { ++_deaths; }

        // ---- 랙 보상용 위치 기록 (최근 HISTORY_SIZE틱) ----
        struct PositionSample
        {
            std::uint64_t tick = 0;
            Vec2 position;
            bool alive = false;
        };
        static constexpr std::size_t HISTORY_SIZE = 32; // 30Hz 기준 약 1초

        void RecordPosition(std::uint64_t tick);
        // 그 틱의 기록. 너무 오래돼 덮어써졌거나 기록이 없으면 nullptr
        const PositionSample* PositionAt(std::uint64_t tick) const;

    private:
        const UserRef _user;
        const Team _team;

        // 게임 로직용 자체 타입. 패킷으로 보낼 때는 ProtoConvert.h의 ToProto로 변환
        // 값은 Room이 스폰할 때 채운다 (Room::Spawn)
        Transform _transform;
        Stat _stat;

        MoveInput _moveInput;

        bool _alive = true;
        std::uint64_t _respawnTick = 0;
        std::uint64_t _nextAttackTick = 0;

        int _kills = 0;
        int _deaths = 0;

        std::array<PositionSample, HISTORY_SIZE> _history{}; // tick % HISTORY_SIZE 위치에 기록
    };

    using PlayerRef = std::shared_ptr<Player>;
}
