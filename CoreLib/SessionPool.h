
#pragma once

#include "Types.h"

#include <cstddef>
#include <functional>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace ServerCore
{
    using std::mutex;
    using std::vector;
    using std::function;
    using std::unordered_set;

    class SessionPool
    {
    public:
        using SessionFactory = function<SessionRef()>;

        struct AcquireResult
        {
            SessionRef session = nullptr;
            bool isNew = false;
        };

    public:
        SessionPool() = default;
        ~SessionPool();

        SessionPool(const SessionPool&) = delete;
        SessionPool& operator=(const SessionPool&) = delete;

        // Factory는 새로운 Inactive Session을 생성해야 한다.
        AcquireResult Acquire(const SessionFactory& factory);

        // 세션을 풀에 반환한다.
        // false 반환 시 호출자가 Session을 폐기할 수 있다.
        bool Return(const SessionRef& session);

        // 보관 중인 Session의 관리 권한을 호출자에게 이전한다.
        vector<SessionRef> Shutdown();

        size_t Size() const;
        bool IsClosed() const;

    private:
        mutable mutex _lock;
        vector<SessionRef> _sessions;
        unordered_set<Session*> _pooledSessions;
        bool _isClosed = false;
    };
}
