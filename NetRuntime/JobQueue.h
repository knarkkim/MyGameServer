#pragma once

#include "Job.h"
#include "Types.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <type_traits>
#include <utility>

namespace MetricsLib
{
class IHistogram;
}

namespace Common
{
class GlobalJobQueue;

// 객체(예: Room) 하나에 속한 Job들을 순서대로, 한 번에 한 스레드에서만 실행하는 큐.
// 같은 JobQueue의 Job끼리는 동시에 실행되지 않으므로 Job 안에서는 lock 없이 객체 상태를 다룰 수 있다.
//
// 실행은 GlobalJobQueue가 맡는다:
//   Push로 비어 있던 큐에 Job이 들어오면 GlobalJobQueue에 자기 자신을 등록한다.
//   Job 워커가 꺼내서 time slice 동안 실행하고, Job이 남으면 다시 GlobalJobQueue 뒤에 줄을 선다.
//
// 반드시 shared_ptr로 생성할 것 (shared_from_this 사용).
class JobQueue : public std::enable_shared_from_this<JobQueue>
{
public:
    using Clock = Job::Clock;

    explicit JobQueue(std::weak_ptr<GlobalJobQueue> global);
    virtual ~JobQueue() = default;

    JobQueue(const JobQueue&) = delete;
    JobQueue& operator=(const JobQueue&) = delete;

    // 아래 함수 모두 어느 스레드에서 호출해도 된다.
    void Push(JobRef job);

    // 람다를 Job으로 감싸 넣는다. 반환된 JobRef로 취소할 수 있다.
    //   room->DoAsync([room] { room->Broadcast(...); });
    template <typename Func>
        requires std::is_invocable_v<std::decay_t<Func>&> // 인자 없이 호출 가능한 것만 (멤버 함수 포인터는 아래 오버로드로)
    JobRef DoAsync(Func&& func)
    {
        auto job = std::make_shared<Job>(std::forward<Func>(func));
        Push(job);
        return job;
    }

    // 이 JobQueue를 상속한 객체(T)의 멤버 함수를 Job으로 넣는다.
    // 객체의 shared_ptr를 Job이 들고 있으므로 실행 전에 객체가 사라지지 않는다.
    //   room->DoAsync(&Room::Enter, player);
    template <typename T, typename Ret, typename... Params, typename... Args>
    JobRef DoAsync(Ret (T::*method)(Params...), Args&&... args)
    {
        auto owner = std::static_pointer_cast<T>(shared_from_this());
        return DoAsync([owner = std::move(owner), method, ... args = std::forward<Args>(args)]() mutable {
            (owner.get()->*method)(args...);
        });
    }

    std::size_t PendingCount() const { return _jobCount.load(); }

private:
    friend class GlobalJobQueue;

    // deadline까지 Job을 실행한다. 다 비우면 반환, 시간이 다 됐는데 남아 있으면 GlobalJobQueue에 재등록한다.
    // jobWait가 있으면 Job마다 대기 시간(Push -> 실행 시작, 초)을 기록한다
    // jobWait: Push -> 실행 시작, jobExecute: Job 1개 실행 시간. nullptr이면 기록하지 않는다
    void Execute(Clock::time_point deadline, const ServerCore::ILoggerRef& logger, MetricsLib::IHistogram* jobWait,
        MetricsLib::IHistogram* jobExecute);

    std::weak_ptr<GlobalJobQueue> _global;

    std::mutex _lock;
    std::queue<JobRef> _jobs;

    // 0 -> 1이 되는 순간 Push한 쪽이 등록, 1 -> 0이 되는 순간 실행하던 쪽이 손을 뗀다.
    // 그래서 이 큐는 "GlobalJobQueue에 대기 중"이거나 "누군가 실행 중"인 상태 중 하나만 가진다.
    std::atomic<std::size_t> _jobCount{0};
};

using JobQueueRef = std::shared_ptr<JobQueue>;
} // namespace Common
