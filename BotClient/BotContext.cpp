#include "BotContext.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "PacketSerializer.h"
#include "ReturnCode.h"
#include "Session.h"
#include "TimeUtil.h"

#include <chrono>

using namespace ServerCore;

namespace Bot
{
namespace
{
constexpr std::uint64_t ROOM_ID = 0;              // 0 = 서버가 빈자리 있는 방에 자동 배정
constexpr std::uint64_t ACCOUNT_ID_BASE = 10000; // 봇 계정 = 10000 + 봇 번호

const char* ResultOf(protocol::Team myTeam, protocol::Team winTeam)
{
    if (winTeam == protocol::TEAM_NONE)
        return "Draw";
    return myTeam == winTeam ? "Win" : "Lose";
}
} // namespace

const char* ToString(BotState state)
{
    switch (state)
    {
    case BotState::Connecting:   return "Connecting";
    case BotState::Connected:    return "Connected";
    case BotState::LoggingIn:    return "LoggingIn";
    case BotState::LoggedIn:     return "LoggedIn";
    case BotState::EnteringRoom: return "EnteringRoom";
    case BotState::InRoom:       return "InRoom";
    case BotState::Playing:      return "Playing";
    case BotState::Finished:     return "Finished";
    case BotState::Disconnected: return "Disconnected";
    default:                     return "Unknown";
    }
}

BotContext::BotContext(std::weak_ptr<Common::GlobalJobQueue> global, int botId, ILoggerRef logger)
    : JobQueue(std::move(global)), _botId(botId), _log(std::move(logger)),
      _accountId(ACCOUNT_ID_BASE + static_cast<std::uint64_t>(botId))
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
    ChangeState(BotState::Disconnected);
    SERVER_LOG_INFOF(_log, "[Bot {}] disconnected", _botId);

    _disconnected.store(true);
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
// 방 / 게임
// ---------------------------------------------------------------------

void BotContext::SendLogIn()
{
    protocol::ReqLogIn req;
    req.set_account_id(_accountId);

    if (!Send(protocol::PacketSerializer::Serialize(protocol::REQ_LOG_IN, req)))
    {
        SERVER_LOG_WARNF(_log, "[Bot {}] ReqLogIn send failed", _botId);
        return;
    }
    ChangeState(BotState::LoggingIn);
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
        SERVER_LOG_WARNF(_log, "[Bot {}] login failed. account={}, return_code={}", _botId, _accountId,
            event.returnCode);
        ChangeState(BotState::Connected);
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
        SERVER_LOG_WARNF(_log, "[Bot {}] ReqEnterRoom send failed", _botId);
        return;
    }
    ChangeState(BotState::EnteringRoom);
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
        SERVER_LOG_WARNF(_log, "[Bot {}] enter room failed. return_code={}", _botId, event.returnCode);
        ChangeState(BotState::LoggedIn);
        return;
    }

    _playerId = event.playerId;
    _team = event.team;
    _roomPlayerCount = event.playerCount;
    SERVER_LOG_INFOF(_log, "[Bot {}] entered room. player={}, team={}, room_state={}, players={}", _botId, _playerId,
        protocol::Team_Name(_team), protocol::GameState_Name(event.roomState), _roomPlayerCount);

    ChangeState(BotState::InRoom);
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

    ChangeState(BotState::Playing);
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

    ChangeState(BotState::Finished);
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

void BotContext::ChangeState(BotState next)
{
    if (_state == next)
        return;

    SERVER_LOG_DEBUGF(_log, "[Bot {}] {} -> {}", _botId, ToString(_state), ToString(next));
    _state = next;
}
} // namespace Bot
