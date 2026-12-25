#pragma once

#include "BotContext.h"
#include "BotSession.h"
#include "IocpRuntime.h"
#include "NetAddress.h"
#include "Types.h"

#include <chrono>
#include <vector>

namespace Bot
{
// 봇 여러 개의 생성과 정리. 봇 각자의 행동은 BotContext가 알아서 하고, 매니저는 관여하지 않는다.
// Start / Stop은 메인 스레드에서만 호출한다.
class BotManager
{
public:
    BotManager(Common::IocpRuntime& runtime, ServerCore::ILoggerRef logger);
    ~BotManager();

    BotManager(const BotManager&) = delete;
    BotManager& operator=(const BotManager&) = delete;

    // 봇 botCount개를 serverAddress로 접속시킨다. 접속 시작에 성공한 봇 수를 반환
    int Start(int botCount, ServerCore::NetAddress serverAddress);

    // 모든 연결을 닫고, 각 봇이 Disconnected를 처리할 때까지 최대 timeout만큼 기다린다
    void Stop(std::chrono::milliseconds timeout);

private:
    struct BotEntry
    {
        BotContextRef context;
        ServerCore::ClientServiceRef service;
    };

    Common::IocpRuntime& _runtime;
    ServerCore::ILoggerRef _log;
    PacketHandlerRef _handler;
    std::vector<BotEntry> _bots;
};
} // namespace Bot
