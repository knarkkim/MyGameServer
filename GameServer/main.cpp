#include "CoreMacro.h"
#include "IocpRuntime.h"
#include "Service.h"
#include "Session.h"
#include "SpdlogLogger.h"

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
} // namespace

int main()
{
    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("GameServer");

    Common::IocpRuntime runtime(logger, kWorkerCount);
    if (!runtime.Start())
        return 1;

    auto service = std::make_shared<ServerService>(
        NetAddress(L"127.0.0.1", kPort), runtime.Core(),
        [logger] { return std::make_shared<GameSession>(logger); },
        ServerServiceOptions{.AcceptCount = 16}, logger);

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

    // 종료 순서: Service 닫기 -> 런타임(워커, Winsock) 정리
    service->CloseService();
    service.reset();
    runtime.Stop();

    logger->Shutdown();
    return 0;
}
