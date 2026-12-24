#include "PacketHandler.h"

namespace protocol
{
bool PacketHandler::Dispatch(const ServerCore::SessionRef& session, const char* data, int len) const
{
    PacketView packet;
    if (!PacketParser::Split(data, len, packet))
        return false;

    const auto it = _handlers.find(static_cast<int>(packet.id));
    if (it == _handlers.end())
        return false;

    return it->second(session, packet);
}
} // namespace protocol
