#pragma once

#include "BotModule.h"
#include "game_protocol.pb.h"

#include <atomic>
#include <cstdint>

namespace Bot
{
// 방 입장과 방 안의 알림(다른 플레이어 입장/퇴장, 카운트다운). 입장하면 게임 시작을 기다린다.
class RoomModule : public BotModule
{
public:
    using BotModule::BotModule;

    static void RegisterPackets(BotPacketRouter& router);

    void OnDisconnected() override;

    void Enter();
    void OnResEnterRoom(const protocol::ResEnterRoom& packet);
    void OnNtfPlayerEnter(const protocol::NtfPlayerEnterRoom& packet);
    void OnNtfPlayerLeave(const protocol::NtfPlayerLeaveRoom& packet);
    void OnNtfCountdown(const protocol::NtfCountdown& packet);

    std::uint64_t GetPlayerId() const { return _room.playerId; }
    // 어느 스레드에서 읽어도 된다 (IOCP 워커의 패킷 필터용). 방에 들어가기 전이나 끊긴 뒤에는 0
    std::uint64_t PublishedPlayerId() const { return _publishedPlayerId.load(std::memory_order_relaxed); }
    protocol::Team GetTeam() const { return _room.team; }

private:
    // 이번 연결에서 들어간 방. 연결이 끊기면 통째로 초기화한다
    struct RoomState
    {
        std::uint64_t roomId = 0;
        std::uint64_t playerId = 0;
        protocol::Team team = protocol::TEAM_NONE;
        int playerCount = 0;
    };

    RoomState _room;
    std::atomic<std::uint64_t> _publishedPlayerId{0}; // _room.playerId를 Job 밖에 공개한 값
};
} // namespace Bot
