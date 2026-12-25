#pragma once

#include "BotModule.h"
#include "JobQueue.h"
#include "game_protocol.pb.h"

#include <cstdint>

namespace Bot
{
// 접속하면 Ping을 한 번 보내고 RTT와 서버 시계 차이를 로그로 남긴다. 진행 단계와는 무관하다.
class PingModule : public BotModule
{
public:
    using BotModule::BotModule;

    static void RegisterPackets(BotPacketRouter& router);

    void OnConnected() override;
    void OnDisconnected() override;

    void OnPong(const protocol::Pong& packet);

private:
    void SendPing();

    std::uint64_t _nextRequestId = 1;
    std::uint64_t _pendingRequestId = 0;
    Common::JobQueue::Clock::time_point _sentAt{};
};
} // namespace Bot
