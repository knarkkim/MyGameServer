#include "BotContext.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "PacketSerializer.h"
#include "ReturnCode.h"
#include "Session.h"
#include "TimeUtil.h"

#include <chrono>
#include <format>

using namespace ServerCore;

namespace Bot
{
namespace
{
constexpr std::uint64_t ROOM_ID = 0; // 0 = 서버가 빈자리 있는 방에 자동 배정

const char* ResultOf(protocol::Team myTeam, protocol::Team winTeam)
{
    if (winTeam == protocol::TEAM_NONE)
        return "Draw";
    return myTeam == winTeam ? "Win" : "Lose";
}
} // namespace

BotContext::BotContext(const BotEnvironment& env, int botId)
    : JobQueue(env.jobs), _botId(botId), _env(env), _config(*_env.config), _log(_env.logger),
      _startedAt(Clock::now()), _accountId(_config.accountIdBase + static_cast<std::uint64_t>(botId))
{
}

void BotContext::Start()
{
    DoAsync(&BotContext::OnStart);
}

void BotContext::Post(BotEvent event)
{
    DoAsync(&BotContext::Handle, std::move(event));
}

void BotContext::OnStart()
{
    // 접속이 Start보다 먼저 끝났을 수도 있다. 그때는 이미 다음 단계의 기한이 걸려 있다
    if (_state == BotState::Connecting)
        ArmStateTimeout(_config.timeouts.connect);
}

void BotContext::Handle(BotEvent event)
{
    std::visit([this](const auto& e) { OnEvent(e); }, event);
}

// ---------------------------------------------------------------------
// 연결
// ---------------------------------------------------------------------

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
    SendLogIn();
}

void BotContext::OnEvent(const DisconnectedEvent&)
{
    _session.reset();
    SERVER_LOG_INFOF(_log, "[Bot {}] disconnected", _botId);

    // 끝나기 전에 끊겼으면 끊긴 단계에서 실패
    Fail("disconnected");
    ChangeState(BotState::Disconnected);

    _disconnected.store(true);
}

void BotContext::OnEvent(const StateTimeoutEvent& event)
{
    if (event.stateSerial != _stateSerial)
        return; // 이미 지난 단계의 타이머

    _stateTimerId = Common::GlobalTimer::INVALID_TIMER_ID; // 실행된 타이머라 취소할 필요 없다
    Fail("timeout");
}

// ---------------------------------------------------------------------
// Ping / Pong
// ---------------------------------------------------------------------

void BotContext::OnEvent(const PongEvent& event)
{
    if (event.requestId != _pendingRequestId)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected Pong. request_id={}, pending={}", _botId, event.requestId,
            _pendingRequestId);
        return;
    }
    _pendingRequestId = 0;

    const auto rttUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - _pingSentAt).count();

    // 서버가 Pong을 만든 시각은 "보낸 시각 + 왕복의 절반" 근처라고 보고 시계 차이를 추정한다
    const std::int64_t rttMs = NowUnixMs() - event.clientTimeMs;
    const std::int64_t clockOffsetMs = event.serverTimeMs - (event.clientTimeMs + rttMs / 2);

    SERVER_LOG_INFOF(_log, "[Bot {}] Pong request_id={}, rtt={}us, clock_offset={}ms", _botId, event.requestId, rttUs,
        clockOffsetMs);
}

void BotContext::SendPing()
{
    protocol::Ping ping;
    ping.set_request_id(_nextRequestId++);
    ping.set_client_time_ms(NowUnixMs());

    // Pong 이벤트는 이 Job이 끝난 뒤에 처리되므로, 보내기 전에 기록해 둬도 순서가 꼬이지 않는다
    _pendingRequestId = ping.request_id();
    _pingSentAt = Clock::now();

    if (!Send(protocol::PacketSerializer::Serialize(protocol::PING, ping)))
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] Ping send failed", _botId);
        _pendingRequestId = 0;
    }
}

// ---------------------------------------------------------------------
// 로그인 / 방 / 게임
// ---------------------------------------------------------------------

void BotContext::SendLogIn()
{
    protocol::ReqLogIn req;
    req.set_account_id(_accountId);

    if (!Send(protocol::PacketSerializer::Serialize(protocol::REQ_LOG_IN, req)))
    {
        Fail("ReqLogIn send failed");
        return;
    }
    ChangeState(BotState::LoggingIn, _config.timeouts.login);
}

void BotContext::OnEvent(const LogInResultEvent& event)
{
    if (_state != BotState::LoggingIn)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected ResLogIn. state={}", _botId, ToString(_state));
        return;
    }

    if (event.returnCode != ReturnCode::OK)
    {
        Fail(std::format("login rejected (return_code={})", event.returnCode));
        return;
    }

    SERVER_LOG_INFOF(_log, "[Bot {}] logged in. account={}", _botId, _accountId);
    ChangeState(BotState::LoggedIn);

    SendEnterRoom();
}

void BotContext::SendEnterRoom()
{
    protocol::ReqEnterRoom req;
    req.set_room_id(ROOM_ID);

    if (!Send(protocol::PacketSerializer::Serialize(protocol::REQ_ENTER_ROOM, req)))
    {
        Fail("ReqEnterRoom send failed");
        return;
    }
    ChangeState(BotState::EnteringRoom, _config.timeouts.enterRoom);
}

void BotContext::OnEvent(const EnterRoomResultEvent& event)
{
    if (_state != BotState::EnteringRoom)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected ResEnterRoom. state={}", _botId, ToString(_state));
        return;
    }

    if (event.returnCode != ReturnCode::OK)
    {
        Fail(std::format("enter room rejected (return_code={})", event.returnCode));
        return;
    }

    _playerId = event.playerId;
    _team = event.team;
    _roomPlayerCount = event.playerCount;
    SERVER_LOG_INFOF(_log, "[Bot {}] entered room. player={}, team={}, room_state={}, players={}", _botId, _playerId,
        protocol::Team_Name(_team), protocol::GameState_Name(event.roomState), _roomPlayerCount);

    ChangeState(BotState::InRoom, _config.timeouts.waitGameStart);
}

void BotContext::OnEvent(const PlayerEnteredEvent& event)
{
    ++_roomPlayerCount;
    SERVER_LOG_DEBUGF(_log, "[Bot {}] player entered. player={}, team={}, players={}", _botId, event.playerId,
        protocol::Team_Name(event.team), _roomPlayerCount);
}

void BotContext::OnEvent(const PlayerLeftEvent& event)
{
    --_roomPlayerCount;
    SERVER_LOG_DEBUGF(_log, "[Bot {}] player left. player={}, players={}", _botId, event.playerId, _roomPlayerCount);
}

void BotContext::OnEvent(const CountdownEvent& event)
{
    if (event.started)
        SERVER_LOG_INFOF(_log, "[Bot {}] countdown started. {}ms", _botId, event.durationMs);
    else
        SERVER_LOG_INFOF(_log, "[Bot {}] countdown canceled", _botId);
}

void BotContext::OnEvent(const GameStartEvent& event)
{
    if (_state != BotState::InRoom)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected NtfGameStart. state={}", _botId, ToString(_state));
        return;
    }

    _gameId = event.gameId;
    SERVER_LOG_INFOF(_log, "[Bot {}] game started. game_id={}, players={}, match_time={}ms, target_kills={}", _botId,
        _gameId, event.playerCount, event.matchTimeMs, event.targetKills);

    ChangeState(BotState::Playing, _config.timeouts.play);
}

void BotContext::OnEvent(const GameEndEvent& event)
{
    if (_state != BotState::Playing || event.gameId != _gameId)
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] unexpected NtfGameEnd. game_id={}, my_game={}, state={}", _botId,
            event.gameId, _gameId, ToString(_state));
        return;
    }

    SERVER_LOG_INFOF(_log, "[Bot {}] game ended. game_id={}, {} (team={}, winner={}, reason={}, Blue {} : Red {}, {}ms)",
        _botId, event.gameId, ResultOf(_team, event.winTeam), protocol::Team_Name(_team),
        protocol::Team_Name(event.winTeam), protocol::GameEndReason_Name(event.reason), event.blueScore,
        event.redScore, event.playTimeMs);

    Complete();
}

// ---------------------------------------------------------------------
// 공통
// ---------------------------------------------------------------------

bool BotContext::Send(SendBufferRef buffer)
{
    const auto session = _session.lock();
    if (session == nullptr || buffer == nullptr)
        return false;

    return session->TrySend(_connectionId, std::move(buffer));
}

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

    // 타이머 스레드에서는 이벤트만 넣는다. 봇이 이미 사라졌으면 아무것도 하지 않는다
    std::weak_ptr<BotContext> weak = std::static_pointer_cast<BotContext>(shared_from_this());
    _stateTimerId = _env.timer->Schedule(timeout, [weak, serial = _stateSerial] {
        if (auto self = weak.lock())
            self->Post(StateTimeoutEvent{serial});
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

    // 할 일이 끝났으니 이번 연결을 닫는다 (Disconnected 이벤트가 뒤따른다)
    if (auto session = _session.lock())
        session->TryDisconnect(_connectionId, succeeded ? "bot finished" : "bot failed");
}
} // namespace Bot
