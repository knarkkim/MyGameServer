#pragma once

#include "BotEvent.h"
#include "JobQueue.h"
#include "Types.h"

#include <atomic>
#include <cstdint>
#include <memory>

namespace Bot
{
enum class BotState : std::uint8_t
{
    Connecting,  // 접속 시도 중
    Connected,   // 접속됨, 할 일 없음
    WaitingPong, // Ping 보내고 Pong 기다리는 중
    Disconnected // 연결 종료 (끝)
};

const char* ToString(BotState state);

// 봇 하나의 상태와 행동.
//
// JobQueue를 상속하므로 Post로 넣은 이벤트가 "한 번에 하나씩" 처리된다.
// -> 봇마다 상태가 독립적이고, 상태 변수에 lock이 없다.
// -> 네트워크 콜백 스레드는 이벤트만 넣고 바로 돌아간다.
class BotContext : public Common::JobQueue
{
public:
    BotContext(std::weak_ptr<Common::GlobalJobQueue> global, int botId, ServerCore::ILoggerRef logger);

    int GetId() const { return _botId; }

    // 어느 스레드에서 호출해도 된다.
    void Post(BotEvent event);

    // BotManager가 다른 스레드에서 종료 여부만 확인할 때 쓴다.
    bool IsDisconnected() const { return _disconnected.load(); }

private:
    // ---- 아래는 모두 이 BotContext의 Job 안에서만 실행된다 ----
    void Handle(BotEvent event);
    void OnEvent(const ConnectedEvent& event);
    void OnEvent(const DisconnectedEvent& event);
    void OnEvent(const PongEvent& event);

    void SendPing();
    void ChangeState(BotState next);

    const int _botId;
    ServerCore::ILoggerRef _log;

    BotState _state = BotState::Connecting;

    // Session은 풀에서 재사용되므로 weak_ptr + 연결 번호로 "이번 연결"에만 보낸다
    std::weak_ptr<ServerCore::Session> _session;
    std::uint64_t _connectionId = 0;

    std::uint64_t _nextRequestId = 1;
    std::uint64_t _pendingRequestId = 0;
    Clock::time_point _pingSentAt{};

    std::atomic<bool> _disconnected{false};
};

using BotContextRef = std::shared_ptr<BotContext>;
} // namespace Bot
