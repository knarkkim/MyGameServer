#include "BotConfig.h"
#include "BotManager.h"
#include "CoreMacro.h"
#include "IocpRuntime.h"
#include "SpdlogLogger.h"

#include <chrono>
#include <iostream>
#include <memory>

using namespace ServerCore;

namespace
{
enum ExitCode : int
{
    EXIT_ALL_SUCCEEDED = 0, // 모든 봇이 목표(게임 종료)까지 성공
    EXIT_SOME_FAILED = 1,   // 실패하거나 기한 안에 못 끝낸 봇이 있다
    EXIT_BAD_ARGUMENTS = 2,
    EXIT_START_FAILED = 3,
};
} // namespace

// 사용법: BotClient [봇 수] [--옵션=값 ...]   (BotClient --help)
int main(int argc, char* argv[])
{
    const auto parsed = Bot::ParseBotConfig(argc, argv);
    if (!parsed.config.has_value())
    {
        if (!parsed.error.empty())
            std::cerr << parsed.error << "\n";
        std::cerr << Bot::BotConfigUsage();
        return parsed.error.empty() ? EXIT_ALL_SUCCEEDED : EXIT_BAD_ARGUMENTS;
    }
    const auto config = std::make_shared<const Bot::BotConfig>(*parsed.config);

    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("BotClient");

    Common::IocpRuntime runtime(logger, config->workerCount, config->jobWorkerCount);
    if (!runtime.Start())
        return EXIT_START_FAILED;

    Bot::BotRunSummary summary;
    {
        Bot::BotManager manager(runtime, config, logger);
        manager.Start();

        const auto runTimeout = config->EffectiveRunTimeout();
        SERVER_LOG_INFOF(logger, "running {} bots against {}:{} (workers={}, jobWorkers={}, run timeout {}s)",
            config->botCount, config->host, config->port, config->workerCount, config->jobWorkerCount, runTimeout.count());

        if (!manager.WaitForCompletion(runTimeout))
            SERVER_LOG_WARNF(logger, "run timeout. some bots did not finish");

        summary = manager.Summarize();

        // 봇들의 Disconnected 처리까지 끝난 뒤에 런타임(Job 워커)을 멈춘다
        manager.Stop(config->stopTimeout);
    }

    summary.Log(logger);

    runtime.Stop();
    logger->Shutdown();
    return summary.AllSucceeded() ? EXIT_ALL_SUCCEEDED : EXIT_SOME_FAILED;
}
