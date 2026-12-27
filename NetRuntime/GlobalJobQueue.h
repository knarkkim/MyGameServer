#pragma once

#include "IMetrics.h"
#include "JobQueue.h"
#include "ThreadManager.h"
#include "Types.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace Common
{
// 실행할 Job이 있는 JobQueue들의 대기열 + Job 워커 스레드.
//
// 워커는 JobQueue 하나를 꺼내 timeSlice 동안만 실행한다(Time Slicing).
// Job이 많은 JobQueue 하나가 워커를 독점하지 못하고, 남은 Job은 대기열 뒤로 돌아가 다른 JobQueue와 번갈아 실행된다.
class GlobalJobQueue
{
public:
    using Clock = JobQueue::Clock;

    GlobalJobQueue(ServerCore::ILoggerRef logger, int workerCount, Clock::duration timeSlice);
    ~GlobalJobQueue();

    GlobalJobQueue(const GlobalJobQueue&) = delete;
    GlobalJobQueue& operator=(const GlobalJobQueue&) = delete;

    // Job 대기 시간(Push -> 실행 시작, 초) 히스토그램. Start 전에만 호출한다 (워커가 lock 없이 읽는다).
    // 넘기지 않으면 기록하지 않는다 (BotClient 등)
    void SetJobWaitHistogram(MetricsLib::HistogramRef histogram);
    // Job 1개 실행 시간(초) 히스토그램. 규칙은 SetJobWaitHistogram과 같다
    void SetJobExecuteHistogram(MetricsLib::HistogramRef histogram);

    int WorkerCount() const { return _workerCount; }

    bool Start();
    void Stop(); // 대기 중인 JobQueue는 버린다(남은 Job 미실행). 여러 번 호출해도 안전하다.

    // JobQueue만 호출한다 (Push로 0 -> 1이 될 때, time slice 소진 시)
    void Register(JobQueueRef jobQueue);

private:
    void WorkerLoop();

    ServerCore::ILoggerRef _logger;
    const int _workerCount;
    const Clock::duration _timeSlice;

    ServerCore::ThreadManager _threads;

    std::mutex _lock;
    std::condition_variable _cv;
    std::deque<JobQueueRef> _queues;
    bool _running = false;
    bool _stopping = false;

    MetricsLib::HistogramRef _jobWait;    // 비어 있으면 기록하지 않는다
    MetricsLib::HistogramRef _jobExecute; // 비어 있으면 기록하지 않는다
};

using GlobalJobQueueRef = std::shared_ptr<GlobalJobQueue>;
} // namespace Common
