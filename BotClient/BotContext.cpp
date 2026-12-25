#include "BotContext.h"

#include "BotModules.h"
#include "CoreMacro.h"
#include "GlobalJobQueue.h"

#include <chrono>

using namespace ServerCore;

namespace Bot
{
BotContext::BotContext(const BotEnvironment& env, int botId)
    : JobQueue(env.jobs), _botId(botId), _env(env), _config(*_env.config), _log(_env.logger), _flow(*this),
      _startedAt(Clock::now())
{
    for (const auto& type : AllBotModules())
    {
        auto module = type.create(*this);
        _moduleByType.emplace(type.type, module.get());
        _modules.push_back(std::move(module));
    }
}

BotContext::~BotContext() = default;

void BotContext::Start()
{
    DoAsync(&BotContext::OnStart);
}

void BotContext::PostConnected(SessionRef session, std::uint64_t connectionId)
{
    DoAsync(&BotContext::OnConnected, std::move(session), connectionId);
}

void BotContext::PostDisconnected(std::uint64_t connectionId)
{
    DoAsync(&BotContext::OnDisconnected, connectionId);
}

void BotContext::OnStart()
{
    // 접속이 Start보다 먼저 끝났을 수도 있다. 그때는 이미 다음 단계의 기한이 걸려 있다
    if (_state == BotState::Connecting)
        ArmStateTimeout(_config.timeouts.connect);
}

// ---------------------------------------------------------------------
// 연결
// ---------------------------------------------------------------------

void BotContext::OnConnected(SessionRef session, std::uint64_t connectionId)
{
    if (_state != BotState::Connecting)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected Connected. state={}", _botId, ToString(_state));
        return;
    }

    _connection.Attach(std::move(session), connectionId);
    SERVER_LOG_INFOF(_log, "[Bot {}] connected", _botId);
    ChangeState(BotState::Connected);

    for (auto& module : _modules)
        module->OnConnected();
    _flow.OnConnected();
}

void BotContext::OnDisconnected(std::uint64_t connectionId)
{
    // 이미 다른 연결로 바뀌었으면 지난 연결의 끊김이다. 지금 연결에 영향을 주지 않는다
    if (_connection.GetId() != 0 && !_connection.IsCurrent(connectionId))
    {
        SERVER_LOG_DEBUGF(_log, "[Bot {}] stale disconnect ignored. connection={}, current={}", _botId, connectionId,
            _connection.GetId());
        return;
    }

    _connection.Detach();
    for (auto& module : _modules)
        module->OnDisconnected();
    SERVER_LOG_INFOF(_log, "[Bot {}] disconnected", _botId);

    // 끝나기 전에 끊겼으면 끊긴 단계에서 실패
    Fail("disconnected");
    ChangeState(BotState::Disconnected);

    _disconnected.store(true);
}

void BotContext::OnStateTimeout(std::uint64_t stateSerial)
{
    if (stateSerial != _stateSerial)
        return; // 이미 지난 단계의 타이머

    _stateTimerId = Common::GlobalTimer::INVALID_TIMER_ID; // 실행된 타이머라 취소할 필요 없다
    Fail("timeout");
}

// ---------------------------------------------------------------------
// 단계 / 결과
// ---------------------------------------------------------------------

void BotContext::ChangeState(BotState next, std::optional<Seconds> timeout)
{
    if (_state != next)
    {
        SERVER_LOG_DEBUGF(_log, "[Bot {}] {} -> {}", _botId, ToString(_state), ToString(next));
        _state = next;
        _publishedState.store(next);
    }

    ++_stateSerial;
    CancelStateTimeout();
    if (timeout.has_value())
        ArmStateTimeout(*timeout);
}

void BotContext::ArmStateTimeout(Seconds timeout)
{
    CancelStateTimeout();

    // 타이머 스레드에서는 Job만 넣는다. 봇이 이미 사라졌으면 아무것도 하지 않는다
    std::weak_ptr<BotContext> weak = SharedThis();
    _stateTimerId = _env.timer->Schedule(timeout, [weak, serial = _stateSerial] {
        if (auto self = weak.lock())
            self->DoAsync(&BotContext::OnStateTimeout, serial);
    });
}

void BotContext::CancelStateTimeout()
{
    if (_stateTimerId == Common::GlobalTimer::INVALID_TIMER_ID)
        return;

    _env.timer->Cancel(_stateTimerId);
    _stateTimerId = Common::GlobalTimer::INVALID_TIMER_ID;
}

void BotContext::Complete()
{
    Finish(BotOutcome::Succeeded, {});
}

void BotContext::Fail(std::string reason)
{
    Finish(BotOutcome::Failed, std::move(reason));
}

void BotContext::Finish(BotOutcome outcome, std::string reason)
{
    if (_reported)
        return;

    const BotState stage = _state;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - _startedAt);
    const bool succeeded = outcome == BotOutcome::Succeeded;

    if (succeeded)
        SERVER_LOG_INFOF(_log, "[Bot {}] succeeded in {}ms", _botId, elapsed.count());
    else
        SERVER_LOG_WARNF(_log, "[Bot {}] failed at {}: {} ({}ms)", _botId, ToString(stage), reason, elapsed.count());

    _reported = true;
    _env.results->Report(BotResult{_botId, outcome, stage, std::move(reason), elapsed});

    ChangeState(succeeded ? BotState::Finished : BotState::Failed);

    // 할 일이 끝났으니 이번 연결을 닫는다 (끊김 알림이 뒤따른다)
    _connection.Disconnect(succeeded ? "bot finished" : "bot failed");
}
} // namespace Bot
