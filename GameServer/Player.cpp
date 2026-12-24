#include "Player.h"

#include "Session.h"

using namespace ServerCore;

Player::Player(const SessionRef& session, std::uint64_t connectionId)
    : _id(GenerateId()), _session(session), _connectionId(connectionId)
{
}

bool Player::Send(SendBufferRef buffer) const
{
    const auto session = _session.lock();
    if (session == nullptr)
        return false;

    return session->TrySend(_connectionId, std::move(buffer));
}

std::uint64_t Player::GenerateId()
{
    // 임시 id. 로그인/DB가 생기면 계정 기반 id로 바뀐다
    static std::atomic<std::uint64_t> nextId{1};
    return nextId.fetch_add(1);
}
