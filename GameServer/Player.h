#pragma once

#include "GameRule.h"
#include "GameTypes.h"
#include "Types.h"
#include "User.h"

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

        Team GetTeam() const { return _team; }

        const Transform& GetTransform() const { return _transform; }
        Transform& MutableTransform() { return _transform; }

        const Stat& GetStat() const { return _stat; }
        Stat& MutableStat() { return _stat; }

    private:
        const UserRef _user;
        const Team _team;

        // 게임 로직용 자체 타입. 패킷으로 보낼 때는 ProtoConvert.h의 ToProto로 변환
        // 값은 Room이 스폰할 때 채운다 (Room::Spawn)
        Transform _transform;
        Stat _stat;
    };

    using PlayerRef = std::shared_ptr<Player>;
}
