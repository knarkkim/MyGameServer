#pragma once

#include "BotContext.h"
#include "PacketHandler.h"
#include "Session.h"

#include <memory>

namespace Bot
{
using PacketHandlerRef = std::shared_ptr<const protocol::PacketHandler>;

// 네트워크 어댑터. 콜백을 BotEvent로 바꿔 BotContext에 넣기만 하고, 상태는 들고 있지 않다.
class BotSession : public ServerCore::Session
{
public:
    BotSession(std::weak_ptr<BotContext> context, ServerCore::ILoggerRef logger, PacketHandlerRef handler);

    BotContextRef GetContext() const { return _context.lock(); }

protected:
    void OnConnected() override;
    void OnDisconnected() override;
    void OnRecv(const char* data, int len) override;

private:
    // BotContext의 수명은 BotManager가 관리한다
    std::weak_ptr<BotContext> _context;
    ServerCore::ILoggerRef _log;
    PacketHandlerRef _handler;
};

// 봇이 처리할 패킷 등록 (받은 패킷 -> BotEvent 변환)
PacketHandlerRef CreateBotPacketHandler();
} // namespace Bot
