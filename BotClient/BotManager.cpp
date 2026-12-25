#include "BotManager.h"

#include "CoreMacro.h"
#include "Service.h"

#include <algorithm>
#include <thread>

using namespace ServerCore;

namespace Bot
{
BotManager::BotManager(Common::IocpRuntime& runtime, ILoggerRef logger)
    : _runtime(runtime), _log(std::move(logger)), _handler(CreateBotPacketHandler())
{
}

BotManager::~BotManager()
{
    Stop(std::chrono::milliseconds(0));
}

int BotManager::Start(int botCount, NetAddress serverAddress)
{
    for (int i = 0; i < botCount; ++i)
    {
        const int botId = i + 1;
        auto context = std::make_shared<BotContext>(_runtime.Jobs(), botId, _log);

        // ClientService 하나가 세션(연결) 하나를 만든다 -> 봇 하나당 하나
        auto service = std::make_shared<ClientService>(
            serverAddress, _runtime.Core(),
            [weak = std::weak_ptr(context), log = _log, handler = _handler] {
                return std::make_shared<BotSession>(weak, log, handler);
            },
            1, _log);

        if (!service->Start())
        {
            SERVER_LOG_ERRORF(_log, "[Bot {}] start failed", botId);
            continue;
        }

        _bots.push_back(BotEntry{std::move(context), std::move(service)});
    }

    SERVER_LOG_INFOF(_log, "BotManager started. bots={}/{}", _bots.size(), botCount);
    return static_cast<int>(_bots.size());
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

    SERVER_LOG_INFOF(_log, "BotManager stopped. disconnected={}/{}", countDisconnected(), _bots.size());
    _bots.clear();
}
} // namespace Bot
