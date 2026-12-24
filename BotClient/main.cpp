#include "CoreMacro.h"
#include "Service.h"
#include "Session.h"
#include "SocketUtils.h"
#include "SpdlogLogger.h"
#include "ThreadManager.h"

#include <chrono>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

using namespace ServerCore;

namespace
{
constexpr ushort kPort = 7777;
constexpr int kWorkerCount = 2;
constexpr auto kStayConnected = std::chrono::seconds(3);

class BotSession : public Session
{
public:
    BotSession(int botId, ILoggerRef logger) : _botId(botId), _log(std::move(logger)) { SetLogger(_log); }

protected:
    void OnConnected() override { SERVER_LOG_INFOF(_log, "[Bot {}] connected", _botId); }
    void OnDisconnected() override { SERVER_LOG_INFOF(_log, "[Bot {}] disconnected", _botId); }

private:
    const int _botId;
    ILoggerRef _log;
};

void WorkerLoop(IocpCoreRef core, ILoggerRef logger)
{
    for (;;)
    {
        const DispatchResult result = core->Dispatch(INFINITE);
        if (result == DispatchResult::Shutdown)
            return;
        if (result == DispatchResult::Error)
        {
            SERVER_LOG_ERRORF(logger, "IOCP dispatch error");
            return;
        }
    }
}
} // namespace

// 사용법: BotClient [봇 수]   (기본 1)
int main(int argc, char* argv[])
{
    int botCount = (argc > 1) ? std::atoi(argv[1]) : 1;
    if (botCount < 1)
        botCount = 1;

    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("BotClient");

    if (!SocketUtils::Init())
    {
        SERVER_LOG_FATALF(logger, "SocketUtils::Init failed");
        return 1;
    }

    {
        auto core = std::make_shared<IocpCore>(logger);

        ThreadManager threads(logger);
        for (int i = 0; i < kWorkerCount; ++i)
            threads.Launch(ThreadRole::IocpWorker, [core, logger] { WorkerLoop(core, logger); });

        // ClientService 하나가 세션(연결) 하나를 만든다 -> 봇 수만큼 생성
        std::vector<ClientServiceRef> bots;
        for (int i = 0; i < botCount; ++i)
        {
            const int botId = i + 1;
            auto bot = std::make_shared<ClientService>(
                NetAddress(L"127.0.0.1", kPort), core,
                [botId, logger] { return std::make_shared<BotSession>(botId, logger); }, 1, logger);

            if (!bot->Start())
                SERVER_LOG_ERRORF(logger, "[Bot {}] start failed", botId);
            bots.push_back(bot);
        }

        std::this_thread::sleep_for(kStayConnected);

        for (auto& bot : bots)
            bot->CloseService();
        bots.clear();

        core->PostShutdownPackets(kWorkerCount);
        threads.JoinAll();
    }

    SocketUtils::Clear();
    logger->Shutdown();
    return 0;
}
