#include "CoreMacro.h"
#include "IocpRuntime.h"
#include "PacketHandler.h"
#include "PacketSerializer.h"
#include "Player.h"
#include "Room.h"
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
    GameSession(ILoggerRef logger, PacketHandlerRef handler, RoomRef room)
        : _log(std::move(logger)), _handler(std::move(handler)), _room(room)
    {
        SetLogger(_log);
    }

protected:
    void OnConnected() override
    {
        SERVER_LOG_INFOF(_log, "connected    session={}", GetSessionId());

        // 연결마다 새 Player. 이번 연결의 번호를 Player가 기억한다
        _player = std::make_shared<Player>(GetSessionRef(), GetConnectionId());
        if (auto room = _room.lock())
            room->DoAsync(&Room::Enter, _player);
    }

    void OnDisconnected() override
    {
        SERVER_LOG_INFOF(_log, "disconnected session={}", GetSessionId());
        // Session은 재사용되므로 이번 연결의 Player를 여기서 떼어 낸다
        auto player = std::move(_player);
        _player.reset();
        if (player == nullptr)
            return;

        if (auto room = _room.lock())
            room->DoAsync(&Room::Leave, player->GetId());
    }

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
    // Session은 방의 수명을 붙잡지 않는다 (방이 먼저 정리돼도 Session은 그대로 재사용될 수 있게)
    std::weak_ptr<Room> _room;
    // OnConnected에서 만들고 OnDisconnected에서 떼어 낸다. CoreLib이 두 콜백의 순서를 보장한다
    // (OnDisconnected는 모든 I/O가 끝난 뒤 호출) -> 다른 패킷 콜백과 겹치지 않는다
    PlayerRef _player;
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

    // 지금은 모든 세션이 들어가는 방 하나
    auto room = std::make_shared<Room>(runtime.Jobs(), logger);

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
