#pragma once

#include "Types.h"
#include "game_protocol.pb.h"

#include <cstdint>
#include <variant>

namespace Bot
{
// 네트워크 콜백(IOCP 워커 스레드)에서 생긴 일을 BotContext로 넘기는 이벤트.
// 값 타입으로 복사해서 넘기므로, 콜백이 끝난 뒤에도 안전하게 처리할 수 있다.
// 패킷 이벤트는 받은 패킷에서 봇이 쓰는 값만 뽑아 담는다.

struct ConnectedEvent
{
    ServerCore::SessionRef session;
    std::uint64_t connectionId = 0;
};

struct DisconnectedEvent
{
};

// 단계 기한 타이머가 만료됨. 예약할 때의 단계 번호가 지금과 다르면 이미 지난 단계라 무시한다.
struct StateTimeoutEvent
{
    std::uint64_t stateSerial = 0;
};

struct PongEvent
{
    std::uint64_t requestId = 0;
    std::int64_t clientTimeMs = 0;
    std::int64_t serverTimeMs = 0;
};

struct LogInResultEvent
{
    std::int32_t returnCode = 0;
};

struct EnterRoomResultEvent
{
    std::int32_t returnCode = 0;
    std::uint64_t roomId = 0;
    std::uint64_t playerId = 0;
    protocol::Team team = protocol::TEAM_NONE;
    protocol::GameState roomState = protocol::GAME_STATE_NONE;
    int playerCount = 0;
};

struct PlayerEnteredEvent
{
    std::uint64_t playerId = 0;
    protocol::Team team = protocol::TEAM_NONE;
};

struct PlayerLeftEvent
{
    std::uint64_t playerId = 0;
};

struct CountdownEvent
{
    bool started = false;
    std::int32_t durationMs = 0;
};

struct GameStartEvent
{
    std::uint64_t gameId = 0;
    std::int32_t matchTimeMs = 0;
    std::int32_t targetKills = 0;
    int playerCount = 0;
};

struct GameEndEvent
{
    std::uint64_t gameId = 0;
    protocol::Team winTeam = protocol::TEAM_NONE;
    protocol::GameEndReason reason = protocol::END_REASON_UNDEFINED;
    std::int32_t blueScore = 0;
    std::int32_t redScore = 0;
    std::int32_t playTimeMs = 0;
};

using BotEvent = std::variant<ConnectedEvent, DisconnectedEvent, StateTimeoutEvent, PongEvent, LogInResultEvent, EnterRoomResultEvent, PlayerEnteredEvent,
    PlayerLeftEvent, CountdownEvent, GameStartEvent, GameEndEvent>;
} // namespace Bot
