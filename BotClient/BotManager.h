#pragma once

#include "BotConfig.h"
#include "BotContext.h"
#include "BotResult.h"
#include "BotPacketRouter.h"
#include "IocpRuntime.h"
#include "Types.h"

#include <chrono>
#include <memory>
#include <vector>

namespace ServerCore
{
class NetAddress;
}

namespace Bot
{
// 봇 여러 개의 생성, 완료 대기, 결과 집계, 정리. 봇 각자의 행동은 BotContext가 알아서 하고, 매니저는 관여하지 않는다.
// 모든 public 함수는 메인 스레드에서만 호출한다.
class BotManager
{
public:
    BotManager(Common::IocpRuntime& runtime, std::shared_ptr<const BotConfig> config, ServerCore::ILoggerRef logger);
    ~BotManager();

    BotManager(const BotManager&) = delete;
    BotManager& operator=(const BotManager&) = delete;

    // 설정의 봇 수만큼 접속을 시작한다. 접속 시작에 성공한 봇 수를 반환
    // spawnRate > 0이면 초당 그 수만큼 고르게 나눠 시작하고, 다 시작할 때까지 반환하지 않는다
    int Start();

    // 모든 봇이 결과를 보고하거나 timeout이 지날 때까지 기다린다. 모두 끝났으면 true
    bool WaitForCompletion(std::chrono::milliseconds timeout);

    // 지금까지의 결과. 아직 끝나지 않은 봇은 현재 단계에서 Incomplete로 센다.
    BotRunSummary Summarize() const;

    // 모든 연결을 닫고, 각 봇이 Disconnected를 처리할 때까지 최대 timeout만큼 기다린다
    void Stop(std::chrono::milliseconds timeout);

private:
    void StartBot(int botId, const ServerCore::NetAddress& serverAddress);

    struct BotEntry
    {
        BotContextRef context;
        ServerCore::ClientServiceRef service;
    };

    Common::IocpRuntime& _runtime;
    BotEnvironment _env;
    BotPacketRouterRef _router;
    std::vector<BotEntry> _bots;
};
} // namespace Bot
