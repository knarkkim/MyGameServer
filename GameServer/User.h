#pragma once

#include "Types.h"

#include <cstdint>
#include <memory>

// 로그인한 사용자. 로그인에 성공하면 만들어지고, 연결이 끊기면 버려진다.
//
// Session은 풀에서 재사용되므로 User는 "로그인한 연결"을 기억한다:
//   - Session은 weak_ptr로만 잡는다 (Room -> Player -> User -> Session 으로 Session을 붙잡지 않도록)
//   - 보낼 때는 TrySend(connectionId)로, 이미 끊기고 재사용된 연결이면 보내지 않는다
// 생성 이후 값이 바뀌지 않으므로(모두 const) 어느 스레드에서 읽어도 된다.
namespace GameServer
{
    class User
    {
    public:
        User(const ServerCore::SessionRef& session, std::uint64_t connectionId, std::uint64_t accountId);

        User(const User&) = delete;
        User& operator=(const User&) = delete;

        // 로그인(연결)마다 새로 발급되는 id. Room과 LoginManager는 이 값으로 구분한다.
        // 같은 계정이 다시 접속하면 accountId는 같고 이 값은 다르다 (중복 로그인 처리에 필요)
        std::uint64_t GetId() const { return _id; }
        std::uint64_t GetAccountId() const { return _accountId; }

        // 이 사용자의 연결로 전송. 연결이 끊겼거나 다른 연결로 재사용됐으면 false
        bool Send(ServerCore::SendBufferRef buffer) const;

    private:
        static std::uint64_t GenerateId();

        const std::uint64_t _id;
        const std::weak_ptr<ServerCore::Session> _session;
        const std::uint64_t _connectionId;
        const std::uint64_t _accountId;
    };

    using UserRef = std::shared_ptr<User>;
}
