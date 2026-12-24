#include "Service.h"
#include "Session.h"
#include "SocketUtils.h"
#include "ThreadManager.h"

#include <cstdio>
#include <iostream>
#include <memory>
#include <string>

using namespace ServerCore;

namespace
{
constexpr ushort kPort = 7777;
constexpr int kWorkerCount = 2;

class GameSession : public Session
{
protected:
    void OnConnected() override
    {
        std::printf("[GameServer] connected    session=%llu\n", static_cast<unsigned long long>(GetSessionId()));
    }

    void OnDisconnected() override
    {
        std::printf("[GameServer] disconnected session=%llu\n", static_cast<unsigned long long>(GetSessionId()));
    }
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
            std::fprintf(stderr, "[GameServer] IOCP dispatch error\n");
            return;
        }
    }
}
} // namespace

int main()
{
    if (!SocketUtils::Init())
    {
        std::fprintf(stderr, "[GameServer] SocketUtils::Init failed\n");
        return 1;
    }

    {
        auto core = std::make_shared<IocpCore>();
        auto service = std::make_shared<ServerService>(
            NetAddress(L"127.0.0.1", kPort), core,
            [] { return std::make_shared<GameSession>(); },
            ServerServiceOptions{.AcceptCount = 16});

        // Start 전에 워커를 띄워야 Accept 완료를 처리할 수 있다
        ThreadManager threads;
        for (int i = 0; i < kWorkerCount; ++i) {
            threads.Launch(ThreadRole::IocpWorker, [core] { WorkerLoop(core); });
        }

        if (service->Start())
        {
            std::printf("[GameServer] listening on 127.0.0.1:%u (Enter to quit)\n", static_cast<unsigned>(kPort));
            std::string line;
            std::getline(std::cin, line);
        }
        else
        {
            std::fprintf(stderr, "[GameServer] service start failed\n");
        }

        // 종료 순서: Service 닫기 -> 워커 종료 -> (범위 종료 시) IocpCore 파괴
        service->CloseService();
        core->PostShutdownPackets(kWorkerCount);
        threads.JoinAll();
    }

    SocketUtils::Clear();
    return 0;
}
