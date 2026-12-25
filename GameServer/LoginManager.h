#pragma once

#include "Types.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace GameServer
{
// 로그인한 계정 목록 (accountId -> 지금 그 계정을 쓰는 연결).
// lock 안에서는 맵만 바꾸고, 기존 연결 끊기나 패킷 전송은 호출자가 lock 밖에서 한다.
//
// 중복 로그인 정책: 같은 값으로 새 로그인이 오면 새 연결을 받고 기존 연결은 끊는다.
class LoginManager
{
public:
    enum class RegisterResult
    {
        Ok,
        ServerFull
    };

    // 같은 계정으로 이미 접속해 있던 연결 (호출자가 끊는다)
    struct PreviousLogin
    {
        std::weak_ptr<ServerCore::Session> session;
        std::uint64_t connectionId = 0;
        std::uint64_t userId = 0;
    };

    explicit LoginManager(std::size_t maxUsers);

    // 성공하면 같은 계정의 기존 연결이 있었는지 previous에 담는다.
    RegisterResult Register(std::uint64_t accountId, std::uint64_t userId, const ServerCore::SessionRef& session,
        std::uint64_t connectionId, std::optional<PreviousLogin>& previous);

    // 그 계정이 아직 이 User(로그인 연결)로 등록돼 있을 때만 지운다.
    // (중복 로그인으로 이미 새 연결로 바뀌었다면 그대로 둔다)
    void Unregister(std::uint64_t accountId, std::uint64_t userId);

    std::size_t Count() const;

private:
    struct Entry
    {
        std::uint64_t userId = 0;
        std::weak_ptr<ServerCore::Session> session;
        std::uint64_t connectionId = 0;
    };

    const std::size_t _maxUsers;

    mutable std::mutex _lock;
    std::unordered_map<std::uint64_t, Entry> _accounts; // key: accountId
};

using LoginManagerRef = std::shared_ptr<LoginManager>;
} // namespace GameServer
