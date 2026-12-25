#include "LoginManager.h"

namespace GameServer
{
LoginManager::LoginManager(std::size_t maxUsers) : _maxUsers(maxUsers) {}

LoginManager::RegisterResult LoginManager::Register(std::uint64_t accountId, std::uint64_t userId,
    const ServerCore::SessionRef& session, std::uint64_t connectionId, std::optional<PreviousLogin>& previous)
{
    std::lock_guard guard(_lock);

    const auto it = _accounts.find(accountId);
    if (it != _accounts.end())
    {
        // 중복 로그인: 기존 연결 정보를 돌려주고 새 연결로 교체 (인원 수는 그대로)
        previous = PreviousLogin{it->second.session, it->second.connectionId, it->second.userId};
        it->second = Entry{userId, session, connectionId};
        return RegisterResult::Ok;
    }

    if (_accounts.size() >= _maxUsers)
        return RegisterResult::ServerFull;

    _accounts.emplace(accountId, Entry{userId, session, connectionId});
    return RegisterResult::Ok;
}

void LoginManager::Unregister(std::uint64_t accountId, std::uint64_t userId)
{
    std::lock_guard guard(_lock);

    const auto it = _accounts.find(accountId);
    if (it != _accounts.end() && it->second.userId == userId)
        _accounts.erase(it);
}

std::size_t LoginManager::Count() const
{
    std::lock_guard guard(_lock);
    return _accounts.size();
}
} // namespace GameServer
