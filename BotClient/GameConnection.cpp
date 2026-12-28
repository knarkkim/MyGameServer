#include "GameConnection.h"

#include "PacketSerializer.h"
#include "Session.h"

namespace Bot
{
void GameConnection::Attach(ServerCore::SessionRef session, std::uint64_t connectionId)
{
    _session = std::move(session);
    _connectionId = connectionId;
}

void GameConnection::Detach()
{
    _session.reset();
    _connectionId = 0;
}

bool GameConnection::SendImmediately(protocol::PacketId id, const google::protobuf::MessageLite& message)
{
    const auto session = _session.lock();
    if (session == nullptr)
        return false;

    auto buffer = protocol::PacketSerializer::Serialize(id, message);
    if (buffer == nullptr)
        return false;

    return session->TrySendImmediately(_connectionId, std::move(buffer));
}

void GameConnection::Disconnect(const char* cause)
{
    if (const auto session = _session.lock())
        session->TryDisconnect(_connectionId, cause);
}
} // namespace Bot
