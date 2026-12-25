#include "BotSession.h"

#include "CoreMacro.h"

using namespace ServerCore;

namespace Bot
{
BotSession::BotSession(std::weak_ptr<BotContext> context, ILoggerRef logger, BotPacketRouterRef router)
    : _context(std::move(context)), _log(std::move(logger)), _router(std::move(router))
{
    SetLogger(_log);
}

void BotSession::OnConnected()
{
    if (auto context = _context.lock())
        context->PostConnected(GetSessionRef(), GetConnectionId());
}

void BotSession::OnDisconnected()
{
    if (auto context = _context.lock())
        context->PostDisconnected(GetConnectionId());
}

void BotSession::OnRecv(const char* data, int len)
{
    auto context = _context.lock();
    if (context == nullptr)
        return;

    if (_router->Dispatch(context, GetConnectionId(), data, len) == BotPacketRouter::DispatchResult::Malformed)
    {
        SERVER_LOG_WARNF(_log, "invalid packet. session={}, len={}", GetSessionId(), len);
        Disconnect("invalid packet");
    }
}
} // namespace Bot
