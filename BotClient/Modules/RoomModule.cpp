#include "RoomModule.h"

#include "BotContext.h"
#include "BotPacketRouter.h"
#include "CoreMacro.h"
#include "ReturnCode.h"

#include <format>

using namespace ServerCore;

namespace Bot
{
namespace
{
constexpr std::uint64_t AUTO_ASSIGN_ROOM_ID = 0; // 0 = 서버가 빈자리 있는 방에 자동 배정 (매칭 연동 전 개발용)
} // namespace

void RoomModule::RegisterPackets(BotPacketRouter& router)
{
    router.On(protocol::RES_ENTER_ROOM, &RoomModule::OnResEnterRoom);
    router.On(protocol::NTF_PLAYER_ENTER, &RoomModule::OnNtfPlayerEnter);
    router.On(protocol::NTF_PLAYER_LEAVE, &RoomModule::OnNtfPlayerLeave);
    router.On(protocol::NTF_COUNTDOWN, &RoomModule::OnNtfCountdown);
}

void RoomModule::OnDisconnected()
{
    _room = {};
    _publishedPlayerId.store(0, std::memory_order_relaxed);
}

void RoomModule::Enter()
{
    protocol::ReqEnterRoom req;
    req.set_room_id(AUTO_ASSIGN_ROOM_ID);

    if (!Bot().Connection().SendImmediately(protocol::REQ_ENTER_ROOM, req))
    {
        Bot().Fail("ReqEnterRoom send failed");
        return;
    }
    Bot().ChangeState(BotState::EnteringRoom, Bot().Config().timeouts.enterRoom);
}

void RoomModule::OnResEnterRoom(const protocol::ResEnterRoom& packet)
{
    if (Bot().GetState() != BotState::EnteringRoom)
    {
        SERVER_LOG_WARNF(Bot().Log(), "[Bot {}] unexpected ResEnterRoom. state={}", Bot().GetId(), ToString(Bot().GetState()));
        return;
    }

    if (packet.return_code() != ReturnCode::OK)
    {
        Bot().Fail(std::format("enter room rejected (return_code={})", packet.return_code()));
        return;
    }

    _room.roomId = packet.room_id();
    _room.playerId = packet.player_id();
    _publishedPlayerId.store(_room.playerId, std::memory_order_relaxed);
    _room.team = packet.team();
    _room.playerCount = packet.players_size();
    SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] entered room. room={}, player={}, team={}, room_state={}, players={}",
        Bot().GetId(), _room.roomId, _room.playerId, protocol::Team_Name(_room.team),
        protocol::GameState_Name(packet.room_state()), _room.playerCount);

    // 게임은 서버가 인원이 차면 시작한다
    Bot().ChangeState(BotState::InRoom, Bot().Config().timeouts.waitGameStart);
}

void RoomModule::OnNtfPlayerEnter(const protocol::NtfPlayerEnterRoom& packet)
{
    ++_room.playerCount;
    SERVER_LOG_DEBUGF(Bot().Log(), "[Bot {}] player entered. player={}, team={}, players={}", Bot().GetId(),
        packet.player().player_id(), protocol::Team_Name(packet.player().team()), _room.playerCount);
}

void RoomModule::OnNtfPlayerLeave(const protocol::NtfPlayerLeaveRoom& packet)
{
    --_room.playerCount;
    SERVER_LOG_DEBUGF(Bot().Log(), "[Bot {}] player left. player={}, players={}", Bot().GetId(), packet.player_id(),
        _room.playerCount);
}

void RoomModule::OnNtfCountdown(const protocol::NtfCountdown& packet)
{
    if (packet.started())
        SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] countdown started. {}ms", Bot().GetId(), packet.duration_ms());
    else
        SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] countdown canceled", Bot().GetId());
}
} // namespace Bot
