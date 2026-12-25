#pragma once

#include "BotContext.h"
#include "BotPacketRouter.h"
#include "Session.h"

#include <memory>

namespace Bot
{
// 네트워크 어댑터. 연결 / 끊김 / 받은 패킷을 그 봇의 BotContext로 넘기기만 하고, 상태는 들고 있지 않다.
// 넘길 때 연결 번호를 붙여서, 봇이 지난 연결에서 온 것을 걸러낼 수 있게 한다.
class BotSession : public ServerCore::Session
{
public:
    BotSession(std::weak_ptr<BotContext> context, ServerCore::ILoggerRef logger, BotPacketRouterRef router);

protected:
    void OnConnected() override;
    void OnDisconnected() override;
    void OnRecv(const char* data, int len) override;

private:
    // BotContext의 수명은 BotManager가 관리한다
    std::weak_ptr<BotContext> _context;
    ServerCore::ILoggerRef _log;
    BotPacketRouterRef _router;
};
} // namespace Bot
