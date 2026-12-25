#include "CoreMacro.h"
#include "IocpRuntime.h"
#include "PacketHandler.h"
#include "PacketSerializer.h"
#include "Player.h"
#include "Room.h"
#include "Service.h"
#include "SpdlogLogger.h"
#include "GameSession.h"

#include <iostream>
#include <memory>
#include <string>

using namespace ServerCore;

namespace
{
constexpr ushort PORT = 7777;
constexpr int WORKER_COUNT = 2;

using PacketHandlerRef = std::shared_ptr<const protocol::PacketHandler>;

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

    handler->Register<protocol::ReqEnterRoom>(protocol::REQ_ENTER_ROOM, [logger](const SessionRef& session, const protocol::ReqEnterRoom& packet) {
        
        auto roomId = packet.room_id();
        auto playerId = packet.player_id();
        
        SERVER_LOG_INFOF(logger, "ReqEnterRoom room_id={}, player_id={}", roomId, playerId);

        protocol::ResEnterRoom res;
        res.set_player_id(packet.player_id());

        auto buffer = protocol::PacketSerializer::Serialize(protocol::RES_ENTER_ROOM, res);
        if (buffer == nullptr)
            return false;

        session->Send(buffer);

        return true;
    });

    return handler;
}
} // namespace

namespace GameServer {
    int Run()
    {
        ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("GameServer");
        PacketHandlerRef handler = CreatePacketHandler(logger);

        Common::IocpRuntime runtime(logger, WORKER_COUNT);
        if (!runtime.Start())
            return 1;

        // 지금은 모든 세션이 들어가는 방 하나
        auto room = std::make_shared<Room>(runtime.Jobs(), runtime.Timer(), logger);

        auto service = std::make_shared<ServerService>(
            NetAddress(L"127.0.0.1", PORT), runtime.Core(),
            [logger, handler, room] { return std::make_shared<GameSession>(logger, handler, room); },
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
        runtime.Stop(); // Job 워커가 멈춘 뒤라 room에 남은 Job은 실행되지 않는다
        room.reset();

        logger->Shutdown();
        return 0;
    }
}

// 프로그램 진입점은 반드시 전역 네임스페이스의 main이어야 한다
int main()
{
    return GameServer::Run();
}
