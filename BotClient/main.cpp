#include "CoreMacro.h"
#include "IocpRuntime.h"
#include "PacketHandler.h"
#include "PacketSerializer.h"
#include "Service.h"
#include "Session.h"
#include "SpdlogLogger.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

using namespace ServerCore;

namespace
{
constexpr ushort PORT = 7777;
constexpr int WORKER_COUNT = 2;
constexpr auto STAY_CONNECTED = std::chrono::seconds(3);

using Clock = std::chrono::steady_clock;
using PacketHandlerRef = std::shared_ptr<const protocol::PacketHandler>;

class BotSession : public Session
{
public:
    BotSession(int botId, ILoggerRef logger, PacketHandlerRef handler)
        : _botId(botId), _log(std::move(logger)), _handler(std::move(handler))
    {
        SetLogger(_log);
    }

    // Pong 핸들러에서 호출
    void OnPong(const protocol::Pong& pong)
    {
        const auto sentAt = Clock::time_point(Clock::duration(_pingSentAt.load()));
        const auto rttUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - sentAt).count();
        SERVER_LOG_INFOF(_log, "[Bot {}] Pong request_id={}, rtt={}us", _botId, pong.request_id(), rttUs);
    }

protected:
    void OnConnected() override
    {
        SERVER_LOG_INFOF(_log, "[Bot {}] connected", _botId);

        protocol::Ping ping;
        ping.set_request_id(static_cast<uint64_t>(_botId));

        auto buffer = protocol::PacketSerializer::Serialize(protocol::PING, ping);
        if (buffer == nullptr)
            return;

        // OnConnected와 OnRecv(Pong)는 다른 워커 스레드에서 실행될 수 있어 atomic으로 둔다
        _pingSentAt.store(Clock::now().time_since_epoch().count());
        Send(buffer);
    }

    void OnDisconnected() override { SERVER_LOG_INFOF(_log, "[Bot {}] disconnected", _botId); }

    void OnRecv(const char* data, int len) override
    {
        if (!_handler->Dispatch(GetSessionRef(), data, len))
        {
            SERVER_LOG_WARNF(_log, "[Bot {}] invalid packet. len={}", _botId, len);
            Disconnect("invalid packet");
        }
    }

private:
    const int _botId;
    ILoggerRef _log;
    PacketHandlerRef _handler;
    std::atomic<Clock::rep> _pingSentAt{0};
};

// 봇이 처리할 패킷 등록
PacketHandlerRef CreatePacketHandler()
{
    auto handler = std::make_shared<protocol::PacketHandler>();

    handler->Register<protocol::Pong>(protocol::PONG, [](const SessionRef& session, const protocol::Pong& pong) {
        std::static_pointer_cast<BotSession>(session)->OnPong(pong);
        return true;
    });

    return handler;
}
} // namespace

// 사용법: BotClient [봇 수]   (기본 1)
int main(int argc, char* argv[])
{
    int botCount = (argc > 1) ? std::atoi(argv[1]) : 1;
    if (botCount < 1)
        botCount = 1;

    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("BotClient");
    PacketHandlerRef handler = CreatePacketHandler();

    Common::IocpRuntime runtime(logger, WORKER_COUNT);
    if (!runtime.Start())
        return 1;

    // ClientService 하나가 세션(연결) 하나를 만든다 -> 봇 수만큼 생성
    std::vector<ClientServiceRef> bots;
    for (int i = 0; i < botCount; ++i)
    {
        const int botId = i + 1;
        auto bot = std::make_shared<ClientService>(
            NetAddress(L"127.0.0.1", PORT), runtime.Core(),
            [botId, logger, handler] { return std::make_shared<BotSession>(botId, logger, handler); }, 1, logger);

        if (!bot->Start())
            SERVER_LOG_ERRORF(logger, "[Bot {}] start failed", botId);
        bots.push_back(bot);
    }

    std::this_thread::sleep_for(STAY_CONNECTED);

    for (auto& bot : bots)
        bot->CloseService();
    bots.clear();
    runtime.Stop();

    logger->Shutdown();
    return 0;
}
