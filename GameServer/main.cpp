#include "CoreMacro.h"
#include "IocpRuntime.h"
#include "PacketHandler.h"
#include "PacketSerializer.h"
#include "Service.h"
#include "Session.h"
#include "SpdlogLogger.h"

#include <iostream>
#include <memory>
#include <string>

using namespace ServerCore;

namespace
{
constexpr ushort PORT = 7777;
constexpr int WORKER_COUNT = 2;

using PacketHandlerRef = std::shared_ptr<const protocol::PacketHandler>;

class GameSession : public Session
{
public:
    GameSession(ILoggerRef logger, PacketHandlerRef handler) : _log(std::move(logger)), _handler(std::move(handler))
    {
        SetLogger(_log);
    }

protected:
    void OnConnected() override { SERVER_LOG_INFOF(_log, "connected    session={}", GetSessionId()); }
    void OnDisconnected() override { SERVER_LOG_INFOF(_log, "disconnected session={}", GetSessionId()); }

    void OnRecv(const char* data, int len) override
    {
        if (!_handler->Dispatch(GetSessionRef(), data, len))
        {
            SERVER_LOG_WARNF(_log, "invalid packet. session={}, len={}", GetSessionId(), len);
            Disconnect("invalid packet");
        }
    }

private:
    ILoggerRef _log;
    PacketHandlerRef _handler;
};

// 서버가 처리할 패킷 등록. Service Start 전에 한 번만 호출된다.
PacketHandlerRef CreatePacketHandler(ILoggerRef logger)
{
    auto handler = std::make_shared<protocol::PacketHandler>();

    handler->Register<protocol::Ping>(protocol::PING, [logger](const SessionRef& session, const protocol::Ping& ping) {
        SERVER_LOG_INFOF(logger, "Ping  session={}, request_id={}", session->GetSessionId(), ping.request_id());

        protocol::Pong pong;
        pong.set_request_id(ping.request_id());

        auto buffer = protocol::PacketSerializer::Serialize(protocol::PONG, pong);
        if (buffer == nullptr)
            return false;

        session->Send(buffer);
        return true;
    });

    return handler;
}
} // namespace

int main()
{
    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("GameServer");
    PacketHandlerRef handler = CreatePacketHandler(logger);

    Common::IocpRuntime runtime(logger, WORKER_COUNT);
    if (!runtime.Start())
        return 1;

    auto service = std::make_shared<ServerService>(
        NetAddress(L"127.0.0.1", PORT), runtime.Core(),
        [logger, handler] { return std::make_shared<GameSession>(logger, handler); },
        ServerServiceOptions{.AcceptCount = 16}, logger);

    if (service->Start())
    {
        SERVER_LOG_INFOF(logger, "listening on 127.0.0.1:{} (Enter to quit)", PORT);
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
