#include "User.h"

#include "Session.h"

#include <atomic>

using namespace ServerCore;

namespace GameServer
{
    User::User(const SessionRef& session, std::uint64_t connectionId, std::uint64_t accountId, SendMetricsRef sendMetrics)
        : _id(GenerateId()), _session(session), _connectionId(connectionId), _accountId(accountId),
          _sendMetrics(std::move(sendMetrics))
    {
    }

    bool User::Send(SendBufferRef buffer) const
    {
        const auto session = _session.lock();
        if (session == nullptr)
            return false;

        if (_sendMetrics && buffer)
        {
            // TrySend가 buffer를 가져가므로 먼저 참조를 잡아 두고, 실제로 큐에 들어갔을 때만 센다
            const auto& counted = *buffer;
            const auto keepAlive = buffer;
            if (!session->TrySend(_connectionId, std::move(buffer)))
                return false;
            _sendMetrics->Count(counted);
            return true;
        }
        return session->TrySend(_connectionId, std::move(buffer));
    }

    bool User::SendImmediately(SendBufferRef buffer) const {
        const auto session = _session.lock();
        if (session == nullptr)
            return false;

        if (_sendMetrics && buffer)
        {
            // TrySend가 buffer를 가져가므로 먼저 참조를 잡아 두고, 실제로 큐에 들어갔을 때만 센다
            const auto& counted = *buffer;
            const auto keepAlive = buffer;
            if (!session->TrySendImmediately(_connectionId, std::move(buffer)))
                return false;
            _sendMetrics->Count(counted);
            return true;
        }
        return session->TrySendImmediately(_connectionId, std::move(buffer));
    }

    std::uint64_t User::GenerateId()
    {
        // 로그인(연결)마다 새로 발급. 계정 식별은 accountId로 한다.
        // TODO : 여러 서버에서도 고유하게 (IdGenerator / Snowflake)
        static std::atomic<std::uint64_t> nextId{1};
        return nextId.fetch_add(1);
    }
}
