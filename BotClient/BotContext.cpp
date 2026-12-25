#include "BotContext.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "PacketSerializer.h"
#include "Session.h"

#include <chrono>

using namespace ServerCore;

namespace Bot
{
const char* ToString(BotState state)
{
    switch (state)
    {
    case BotState::Connecting:   return "Connecting";
    case BotState::Connected:    return "Connected";
    case BotState::WaitingPong:  return "WaitingPong";
    case BotState::Disconnected: return "Disconnected";
    default:                     return "Unknown";
    }
}

BotContext::BotContext(std::weak_ptr<Common::GlobalJobQueue> global, int botId, ILoggerRef logger)
    : JobQueue(std::move(global)), _botId(botId), _log(std::move(logger))
{
}

void BotContext::Post(BotEvent event)
{
    DoAsync(&BotContext::Handle, std::move(event));
}

void BotContext::Handle(BotEvent event)
{
    std::visit([this](const auto& e) { OnEvent(e); }, event);
}

void BotContext::OnEvent(const ConnectedEvent& event)
{
    if (_state != BotState::Connecting)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected Connected. state={}", _botId, ToString(_state));
        return;
    }

    _session = event.session;
    _connectionId = event.connectionId;
    SERVER_LOG_INFOF(_log, "[Bot {}] connected", _botId);
    ChangeState(BotState::Connected);

    SendPing();
}

void BotContext::OnEvent(const DisconnectedEvent&)
{
    _session.reset();
    ChangeState(BotState::Disconnected);
    SERVER_LOG_INFOF(_log, "[Bot {}] disconnected", _botId);

    _disconnected.store(true);
}

void BotContext::OnEvent(const PongEvent& event)
{
    if (_state != BotState::WaitingPong || event.requestId != _pendingRequestId)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected Pong. request_id={}, pending={}, state={}", _botId,
            event.requestId, _pendingRequestId, ToString(_state));
        return;
    }

    const auto rttUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - _pingSentAt).count();
    SERVER_LOG_INFOF(_log, "[Bot {}] Pong request_id={}, rtt={}us", _botId, event.requestId, rttUs);

    _pendingRequestId = 0;
    ChangeState(BotState::Connected);
}

void BotContext::SendPing()
{
    const auto session = _session.lock();
    if (session == nullptr)
        return;

    protocol::Ping ping;
    ping.set_request_id(_nextRequestId++);

    auto buffer = protocol::PacketSerializer::Serialize(protocol::PING, ping);
    if (buffer == nullptr)
        return;

    // Pong 이벤트는 이 Job이 끝난 뒤에 처리되므로, 보내기 전에 상태를 먼저 바꿔 둬도 순서가 꼬이지 않는다
    _pendingRequestId = ping.request_id();
    _pingSentAt = Clock::now();
    ChangeState(BotState::WaitingPong);

    if (!session->TrySend(_connectionId, buffer))
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] Ping send failed", _botId);
        _pendingRequestId = 0;
        ChangeState(BotState::Connected);
    }
}

void BotContext::ChangeState(BotState next)
{
    if (_state == next)
        return;

    SERVER_LOG_DEBUGF(_log, "[Bot {}] {} -> {}", _botId, ToString(_state), ToString(next));
    _state = next;
}
} // namespace Bot
