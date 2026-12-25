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

PacketHandlerRef CreateBotPacketHandler()
{
    auto handler = std::make_shared<protocol::PacketHandler>();

    handler->Register<protocol::Pong>(protocol::PONG, [](const SessionRef& session, const protocol::Pong& pong) {
        // 이 핸들러는 BotSession에만 등록된다
        auto context = std::static_pointer_cast<BotSession>(session)->GetContext();
        if (context)
            context->Post(PongEvent{pong.request_id()});
        return true;
    });

    return handler;
}
} // namespace Bot
