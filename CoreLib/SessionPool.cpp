#include "pch.h"
#include "SessionPool.h"
#include "Session.h"

#include <new>
#include <exception>

namespace ServerCore
{
	using std::lock_guard;
    using std::mutex;
    using std::vector;

    SessionPool::~SessionPool()
    {
        ASSERT(_sessions.empty());
        ASSERT(_pooledSessions.empty());
    }

    SessionPool::AcquireResult SessionPool::Acquire(const SessionFactory& factory)
    {
        if(!factory)
			return {};

        SessionRef session;

        {
            lock_guard<mutex> guard(_lock);

            if (_isClosed)
                return {};

            if (!_sessions.empty())
            {
                session = std::move(_sessions.back());
                _sessions.pop_back();

                if (!session) {
                    ASSERT(false && "Invalid pooled session.");
                    std::terminate();
                }

                const size_t erased = _pooledSessions.erase(session.get());

                if (erased != 1) {
                    ASSERT(false && "Invalid pool membership.");
                    std::terminate();
                }
            }
        }

        if (session) {
            if (session->GetSessionState() != SessionState::Pooled)
            {
                ASSERT(false && "Invalid pooled session state.");
                std::terminate();
            }

            return { move(session), false };
        }

        // 사용자 factory는 풀 mutex 밖에서 호출한다.
        session = factory();

        if (!session)
            return {};

        if (session->GetSessionState() != SessionState::Inactive)
        {
            ASSERT(false && "Invalid factory session state.");
            std::terminate();
        }

        {
            lock_guard<mutex> guard(_lock);

            // 생성 중 풀이 종료되었을 수 있다.
            // 이 경우 지역 SessionRef가 해제되면서 세션 소유권을 놓는다.
            if (_isClosed)
                return {};
        }

        return { move(session), true };
    }

    bool SessionPool::Return(const SessionRef& session)
    {
        if (!session)
            return false;

        lock_guard<mutex> guard(_lock);

        Session* const key = session.get();

        if (_pooledSessions.contains(key))
        {
            ASSERT(false && "Duplicate session return.");
            std::terminate();
        }

        if (_isClosed)
            return false;

        // 중복 반환을 먼저 차단한다.
        try
        {
            const auto [it, inserted] = _pooledSessions.insert(key);

            if (!inserted) {
                ASSERT(false && "Duplicate session return.");
                std::terminate();
            }

            // vector 추가가 실패하면 set 삽입을 롤백한다.
            try
            {
                _sessions.push_back(session);
            }
            catch (...)
            {
                _pooledSessions.erase(it);
                throw;
            }
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }

        try
        {
            if (!session->TryChangeStatePooled())
            {
                ASSERT(false && "Invalid session state for pooling.");
                std::terminate();
            }
        }
        catch (...)
        {
            std::terminate();
        }

        return true;
    }

    vector<SessionRef> SessionPool::Shutdown()
    {
        vector<SessionRef> sessions;

        // 세션 참조 해제
        {
            lock_guard<mutex> guard(_lock);

            if (_isClosed)
                return sessions;

            _isClosed = true;

            sessions.swap(_sessions);
            _pooledSessions.clear();
        }

        return sessions;
    }

    size_t SessionPool::Size() const
    {
        lock_guard<mutex> guard(_lock);
        return _sessions.size();
    }

    bool SessionPool::IsClosed() const
    {
        lock_guard<mutex> guard(_lock);
        return _isClosed;
    }
}
