#include "Service.h"
#include "Session.h"
#include "SocketUtils.h"
#include "ThreadManager.h"

#include <chrono>
#include <cstdio>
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
    explicit BotSession(int botId) : _botId(botId) {}

protected:
    void OnConnected() override { std::printf("[Bot %d] connected\n", _botId); }
    void OnDisconnected() override { std::printf("[Bot %d] disconnected\n", _botId); }

private:
    const int _botId;
};

void WorkerLoop(IocpCoreRef core)
{
    for (;;)
    {
        const DispatchResult result = core->Dispatch(INFINITE);
        if (result == DispatchResult::Shutdown)
            return;
        if (result == DispatchResult::Error)
        {
            std::fprintf(stderr, "[BotClient] IOCP dispatch error\n");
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

    if (!SocketUtils::Init())
    {
        std::fprintf(stderr, "[BotClient] SocketUtils::Init failed\n");
        return 1;
    }

    {
        auto core = std::make_shared<IocpCore>();

        ThreadManager threads;
        for (int i = 0; i < kWorkerCount; ++i)
            threads.Launch(ThreadRole::IocpWorker, [core] { WorkerLoop(core); });

        // ClientService 하나가 세션(연결) 하나를 만든다 -> 봇 수만큼 생성
        std::vector<ClientServiceRef> bots;
        for (int i = 0; i < botCount; ++i)
        {
            const int botId = i + 1;
            auto bot = std::make_shared<ClientService>(
                NetAddress(L"127.0.0.1", kPort), core,
                [botId] { return std::make_shared<BotSession>(botId); });

            if (!bot->Start())
                std::fprintf(stderr, "[Bot %d] start failed\n", botId);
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
    return 0;
}
