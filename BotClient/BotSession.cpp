#include "BotSession.h"

#include "CoreMacro.h"

using namespace ServerCore;

namespace Bot
{
BotSession::BotSession(std::weak_ptr<BotContext> context, ILoggerRef logger, PacketHandlerRef handler)
    : _context(std::move(context)), _log(std::move(logger)), _handler(std::move(handler))
{
    SetLogger(_log);
}

void BotSession::OnConnected()
{
    if (auto context = GetContext())
        context->Post(ConnectedEvent{GetSessionRef(), GetConnectionId()});
}

void BotSession::OnDisconnected()
{
    if (auto context = GetContext())
        context->Post(DisconnectedEvent{});
}

void BotSession::OnRecv(const char* data, int len)
{
    if (!_handler->Dispatch(GetSessionRef(), data, len))
    {
        SERVER_LOG_WARNF(_log, "invalid packet. session={}, len={}", GetSessionId(), len);
        Disconnect("invalid packet");
    }
}

namespace
{
// 받은 패킷을 BotEvent로 바꿔 그 봇의 BotContext에 넣는 핸들러를 등록한다.
// 파싱은 IOCP 워커에서, 상태 변경은 BotContext Job에서 일어난다.
template <typename TMessage, typename MakeEvent>
void RegisterEvent(protocol::PacketHandler& handler, protocol::PacketId id, MakeEvent makeEvent)
{
    handler.Register<TMessage>(id, [makeEvent](const SessionRef& session, const TMessage& packet) {
        // 이 핸들러는 BotSession에만 등록된다
        if (auto context = std::static_pointer_cast<BotSession>(session)->GetContext())
            context->Post(makeEvent(packet));
        return true;
    });
}
} // namespace

PacketHandlerRef CreateBotPacketHandler()
{
    auto handler = std::make_shared<protocol::PacketHandler>();

    RegisterEvent<protocol::Pong>(*handler, protocol::PONG, [](const protocol::Pong& p) {
        return PongEvent{p.request_id(), p.client_time_ms(), p.server_time_ms()};
    });

    RegisterEvent<protocol::ResLogIn>(*handler, protocol::RES_LOG_IN, [](const protocol::ResLogIn& p) {
        return LogInResultEvent{static_cast<std::int32_t>(p.return_code())};
    });

    RegisterEvent<protocol::ResEnterRoom>(*handler, protocol::RES_ENTER_ROOM, [](const protocol::ResEnterRoom& p) {
        return EnterRoomResultEvent{p.return_code(), p.room_id(), p.player_id(), p.team(), p.room_state(), p.players_size()};
    });

    RegisterEvent<protocol::NtfPlayerEnterRoom>(*handler, protocol::NTF_PLAYER_ENTER, [](const protocol::NtfPlayerEnterRoom& p) {
        return PlayerEnteredEvent{p.player().player_id(), p.player().team()};
    });

    RegisterEvent<protocol::NtfPlayerLeaveRoom>(*handler, protocol::NTF_PLAYER_LEAVE, [](const protocol::NtfPlayerLeaveRoom& p) {
        return PlayerLeftEvent{p.player_id()};
    });

    RegisterEvent<protocol::NtfCountdown>(*handler, protocol::NTF_COUNTDOWN, [](const protocol::NtfCountdown& p) {
        return CountdownEvent{p.started(), p.duration_ms()};
    });

    RegisterEvent<protocol::NtfGameStart>(*handler, protocol::NTF_GAME_START, [](const protocol::NtfGameStart& p) {
        return GameStartEvent{p.game_id(), p.match_time_ms(), p.target_kills(), p.players_size()};
    });

    RegisterEvent<protocol::NtfGameEnd>(*handler, protocol::NTF_GAME_END, [](const protocol::NtfGameEnd& p) {
        return GameEndEvent{p.game_id(), p.win_team(), p.reason(), p.blue_score(), p.red_score(), p.play_time_ms()};
    });

    return handler;
}
} // namespace Bot
