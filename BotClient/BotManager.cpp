#include "BotManager.h"

#include "BotSession.h"
#include "CoreMacro.h"
#include "Service.h"

#include <algorithm>
#include <string>
#include <thread>
#include <unordered_set>

using namespace ServerCore;

namespace Bot
{
BotManager::BotManager(Common::IocpRuntime& runtime, std::shared_ptr<const BotConfig> config, ILoggerRef logger)
    : _runtime(runtime),
      _env{runtime.Jobs(), &runtime.Timer(), std::move(config), std::make_shared<BotResultCollector>(), std::move(logger)},
      _router(CreateBotPacketRouter())
{
}

BotManager::~BotManager()
{
    Stop(std::chrono::milliseconds(0));
}

int BotManager::Start()
{
    const auto& config = *_env.config;
    const NetAddress serverAddress(std::wstring(config.host.begin(), config.host.end()), config.port);

    using Clock = std::chrono::steady_clock;
    const auto startedAt = Clock::now();
    if (config.spawnRate > 0)
        SERVER_LOG_INFOF(_env.logger, "spawning {} bots at {}/s", config.botCount, config.spawnRate);

    for (int i = 0; i < config.botCount; ++i)
    {
        // i번째 봇의 시작 시각 = startedAt + i / spawnRate 초.
        // 매번 시작 시각 기준으로 계산하므로 sleep이 늦게 깨어나도 오차가 쌓이지 않는다 (늦으면 그만큼 몰아서 시작)
        if (config.spawnRate > 0)
            std::this_thread::sleep_until(startedAt + std::chrono::nanoseconds(std::chrono::seconds(i)) / config.spawnRate);

        StartBot(i + 1, serverAddress);
    }

    const auto elapsed = std::chrono::duration<double>(Clock::now() - startedAt).count();
    SERVER_LOG_INFOF(_env.logger, "BotManager started. bots={}/{}, spawn={:.1f}s", _bots.size(), config.botCount, elapsed);
    return static_cast<int>(_bots.size());
}

void BotManager::StartBot(int botId, const NetAddress& serverAddress)
{
    auto context = std::make_shared<BotContext>(_env, botId);

    // ClientService 하나가 세션(연결) 하나를 만든다 -> 봇 하나당 하나
    auto service = std::make_shared<ClientService>(
        serverAddress, _runtime.Core(),
        [weak = std::weak_ptr(context), log = _env.logger, router = _router] {
            return std::make_shared<BotSession>(weak, log, router);
        },
        1, _env.logger);

    if (!service->Start())
    {
        // 시작조차 못 한 봇도 결과에 남긴다
        SERVER_LOG_ERRORF(_env.logger, "[Bot {}] start failed", botId);
        _env.results->Report(BotResult{botId, BotOutcome::Failed, BotState::Connecting, "service start failed", {}});
        return;
    }

    context->Start();
    _bots.push_back(BotEntry{std::move(context), std::move(service)});
}

bool BotManager::WaitForCompletion(std::chrono::milliseconds timeout)
{
    return _env.results->WaitFor(static_cast<std::size_t>(_env.config->botCount), timeout);
}

BotRunSummary BotManager::Summarize() const
{
    auto results = _env.results->Snapshot();

    std::unordered_set<int> reported;
    for (const auto& result : results)
        reported.insert(result.botId);

    for (const auto& bot : _bots)
    {
        if (!reported.contains(bot.context->GetId()))
            results.push_back(BotResult{bot.context->GetId(), BotOutcome::Incomplete, bot.context->GetPublishedState(), "run timeout", {}});
    }

    return BotRunSummary::From(results);
}

void BotManager::Stop(std::chrono::milliseconds timeout)
{
    if (_bots.empty())
        return;

    // CloseService는 블로킹이고 IOCP 워커에서 부르면 안 된다 -> 메인 스레드에서 호출
    for (auto& bot : _bots)
        bot.service->CloseService();

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    auto countDisconnected = [this] {
        return std::count_if(_bots.begin(), _bots.end(), [](const BotEntry& bot) { return bot.context->IsDisconnected(); });
    };

    while (countDisconnected() < static_cast<std::ptrdiff_t>(_bots.size()) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

    SERVER_LOG_INFOF(_env.logger, "BotManager stopped. disconnected={}/{}", countDisconnected(), _bots.size());
    _bots.clear();
}
} // namespace Bot
