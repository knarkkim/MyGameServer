#include "CoreMacro.h"
#include "Service.h"
#include "Session.h"
#include "SocketUtils.h"
#include "SpdlogLogger.h"
#include "ThreadManager.h"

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
public:
    explicit GameSession(ILoggerRef logger) : _log(std::move(logger)) { SetLogger(_log); }

protected:
    void OnConnected() override { SERVER_LOG_INFOF(_log, "connected    session={}", GetSessionId()); }
    void OnDisconnected() override { SERVER_LOG_INFOF(_log, "disconnected session={}", GetSessionId()); }

private:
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

int main()
{
    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("GameServer");

    if (!SocketUtils::Init())
    {
        SERVER_LOG_FATALF(logger, "SocketUtils::Init failed");
        return 1;
    }

    {
        auto core = std::make_shared<IocpCore>(logger);
        auto service = std::make_shared<ServerService>(
            NetAddress(L"127.0.0.1", kPort), core,
            [logger] { return std::make_shared<GameSession>(logger); },
            ServerServiceOptions{.AcceptCount = 16}, logger);

        // Start 전에 워커를 띄워야 Accept 완료를 처리할 수 있다
        ThreadManager threads(logger);
        for (int i = 0; i < kWorkerCount; ++i)
            threads.Launch(ThreadRole::IocpWorker, [core, logger] { WorkerLoop(core, logger); });

        if (service->Start())
        {
            SERVER_LOG_INFOF(logger, "listening on 127.0.0.1:{} (Enter to quit)", kPort);
            std::string line;
            std::getline(std::cin, line);
        }
        else
        {
            SERVER_LOG_ERRORF(logger, "service start failed");
        }

        // 종료 순서: Service 닫기 -> 워커 종료 -> (범위 종료 시) IocpCore 파괴
        service->CloseService();
        core->PostShutdownPackets(kWorkerCount);
        threads.JoinAll();
    }

    SocketUtils::Clear();
    logger->Shutdown();
    return 0;
}
