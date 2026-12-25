#include "BotManager.h"
#include "IocpRuntime.h"
#include "SpdlogLogger.h"

#include <chrono>
#include <cstdlib>
#include <memory>
#include <thread>

using namespace ServerCore;

namespace
{
constexpr ushort PORT = 7777;
constexpr int WORKER_COUNT = 2;
constexpr auto STAY_CONNECTED = std::chrono::seconds(5); // 카운트다운(3초) 뒤 게임 시작까지 받도록 여유
constexpr auto STOP_TIMEOUT = std::chrono::seconds(2);
} // namespace

// 사용법: BotClient [봇 수]   (기본 1)
int main(int argc, char* argv[])
{
    int botCount = (argc > 1) ? std::atoi(argv[1]) : 1;
    if (botCount < 1)
        botCount = 1;

    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("BotClient");

    Common::IocpRuntime runtime(logger, WORKER_COUNT);
    if (!runtime.Start())
        return 1;

    {
        Bot::BotManager manager(runtime, logger);
        manager.Start(botCount, NetAddress(L"127.0.0.1", PORT));

        std::this_thread::sleep_for(STAY_CONNECTED);

        // 봇들의 Disconnected 처리까지 끝난 뒤에 런타임(Job 워커)을 멈춘다
        manager.Stop(STOP_TIMEOUT);
    }

    runtime.Stop();
    logger->Shutdown();
    return 0;
}
