#include "PingModule.h"

#include "BotContext.h"
#include "BotPacketRouter.h"
#include "CoreMacro.h"
#include "TimeUtil.h"

#include <chrono>

using namespace ServerCore;

namespace Bot
{
using Clock = Common::JobQueue::Clock;

void PingModule::RegisterPackets(BotPacketRouter& router)
{
    router.On(protocol::PONG, &PingModule::OnPong);
}

void PingModule::OnConnected()
{
    SendPing();
}

void PingModule::OnDisconnected()
{
    _pendingRequestId = 0;
}

void PingModule::SendPing()
{
    protocol::Ping ping;
    ping.set_request_id(_nextRequestId++);
    ping.set_client_time_ms(NowUnixMs());

    // Pong은 이 Job이 끝난 뒤에 처리되므로, 보내기 전에 기록해 둬도 순서가 꼬이지 않는다
    _pendingRequestId = ping.request_id();
    _sentAt = Clock::now();

    if (!Bot().Connection().SendImmediately(protocol::PING, ping))
    {
        SERVER_LOG_WARNF(Bot().Log(), "[Bot {}] Ping send failed", Bot().GetId());
        _pendingRequestId = 0;
    }
}

void PingModule::OnPong(const protocol::Pong& packet)
{
    if (packet.request_id() != _pendingRequestId)
    {
        SERVER_LOG_WARNF(Bot().Log(), "[Bot {}] unexpected Pong. request_id={}, pending={}", Bot().GetId(),
            packet.request_id(), _pendingRequestId);
        return;
    }
    _pendingRequestId = 0;

    const auto rttUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - _sentAt).count();

    // 서버가 Pong을 만든 시각은 "보낸 시각 + 왕복의 절반" 근처라고 보고 시계 차이를 추정한다
    const std::int64_t rttMs = NowUnixMs() - packet.client_time_ms();
    const std::int64_t clockOffsetMs = packet.server_time_ms() - (packet.client_time_ms() + rttMs / 2);

    SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] Pong request_id={}, rtt={}us, clock_offset={}ms", Bot().GetId(),
        packet.request_id(), rttUs, clockOffsetMs);
}
} // namespace Bot
