#include "BotPacketRouter.h"

#include "CoreMacro.h"

using namespace ServerCore;

namespace Bot
{
BotPacketRouter::DispatchResult BotPacketRouter::Dispatch(const BotContextRef& bot, std::uint64_t connectionId,
    const char* data, int len) const
{
    protocol::PacketView packet;
    if (!protocol::PacketParser::Split(data, len, packet))
        return DispatchResult::Malformed;

    const auto it = _handlers.find(static_cast<int>(packet.id));
    if (it == _handlers.end())
    {
        WarnUnhandledOnce(bot, packet.id);
        return DispatchResult::Unhandled;
    }

    return it->second(bot, connectionId, packet) ? DispatchResult::Handled : DispatchResult::Malformed;
}

void BotPacketRouter::WarnUnhandledOnce(const BotContextRef& bot, protocol::PacketId id) const
{
    {
        std::lock_guard guard(_warnedLock);
        if (!_warnedIds.insert(static_cast<int>(id)).second)
            return;
    }

    // 프로세스에서 패킷 id마다 한 번만 남긴다 (봇 수만큼 반복되지 않게)
    SERVER_LOG_WARNF(bot->Log(), "unhandled packet ignored. id={} ({}). register it in a bot module to handle it",
        static_cast<int>(id), protocol::PacketId_Name(id));
}
} // namespace Bot
