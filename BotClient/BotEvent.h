#pragma once

#include "Types.h"

#include <cstdint>
#include <variant>

namespace Bot
{
// 네트워크 콜백(IOCP 워커 스레드)에서 생긴 일을 BotContext로 넘기는 이벤트.
// 값 타입으로 복사해서 넘기므로, 콜백이 끝난 뒤에도 안전하게 처리할 수 있다.

struct ConnectedEvent
{
    ServerCore::SessionRef session;
    std::uint64_t connectionId = 0;
};

struct DisconnectedEvent
{
};

struct PongEvent
{
    std::uint64_t requestId = 0;
};

using BotEvent = std::variant<ConnectedEvent, DisconnectedEvent, PongEvent>;
} // namespace Bot
