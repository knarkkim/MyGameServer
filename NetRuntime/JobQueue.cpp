#include "JobQueue.h"

#include "CoreMacro.h"
#include "GlobalJobQueue.h"
#include "IMetrics.h"

#include <exception>

using namespace ServerCore;

namespace Common
{
JobQueue::JobQueue(std::weak_ptr<GlobalJobQueue> global) : _global(std::move(global)) {}

void JobQueue::Push(JobRef job)
{
    if (!job)
        return;

    job->MarkEnqueued();
    {
        std::lock_guard guard(_lock);
        _jobs.push(std::move(job));
    }

    // Job을 넣은 "뒤에" 개수를 올린다 -> 실행하는 쪽은 개수가 남아 있으면 반드시 꺼낼 Job이 있다.
    if (_jobCount.fetch_add(1) == 0)
    {
        if (auto global = _global.lock())
            global->Register(shared_from_this());
    }
}

void JobQueue::Execute(Clock::time_point deadline, const ILoggerRef& logger, MetricsLib::IHistogram* jobWait,
    MetricsLib::IHistogram* jobExecute)
{
    for (;;)
    {
        JobRef job;
        {
            std::lock_guard guard(_lock);
            job = std::move(_jobs.front());
            _jobs.pop();
        }

        // 대기 시간: Push(EnqueuedAt) -> 실행 시작. 계측이 꺼져 있으면 시계를 읽지 않는다
        const bool timed = jobWait != nullptr || jobExecute != nullptr;
        const Clock::time_point startedAt = timed ? Clock::now() : Clock::time_point{};
        if (jobWait != nullptr)
            jobWait->Observe(std::chrono::duration<double>(startedAt - job->EnqueuedAt()).count());

        try
        {
            job->Execute(); // 취소된 Job은 건너뛴다 (개수는 똑같이 줄인다)
        }
        catch (const std::exception& e)
        {
            SERVER_LOG_ERRORF(logger, "Job exception. what={}", e.what());
        }
        catch (...)
        {
            SERVER_LOG_ERRORF(logger, "Job unknown exception.");
        }

        // 실행 시간: 합계(_sum)를 초당 비율로 보면 워커가 바빴던 시간이 된다
        if (jobExecute != nullptr)
            jobExecute->Observe(std::chrono::duration<double>(Clock::now() - startedAt).count());

        // 마지막 Job이었다 -> 실행 권한 반납. 이후 Push가 오면 그쪽이 다시 등록한다.
        if (_jobCount.fetch_sub(1) == 1)
            return;

        // Time slice 소진 -> 다른 JobQueue에게 차례를 넘기고 뒤에 다시 줄을 선다.
        if (Clock::now() >= deadline)
        {
            if (auto global = _global.lock())
                global->Register(shared_from_this());
            return;
        }
    }
}
} // namespace Common
