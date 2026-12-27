#include "GlobalJobQueue.h"

#include "CoreMacro.h"

using namespace ServerCore;

namespace Common
{
GlobalJobQueue::GlobalJobQueue(ILoggerRef logger, int workerCount, Clock::duration timeSlice)
    : _logger(logger), _workerCount(workerCount), _timeSlice(timeSlice), _threads(logger)
{
}

GlobalJobQueue::~GlobalJobQueue()
{
    Stop();
}

void GlobalJobQueue::SetJobWaitHistogram(MetricsLib::HistogramRef histogram)
{
    std::lock_guard guard(_lock);
    ASSERT(!_running && "SetJobWaitHistogram must be called before Start");
    if (_running)
        return; // 워커가 이미 읽고 있다
    _jobWait = std::move(histogram);
}

void GlobalJobQueue::SetJobExecuteHistogram(MetricsLib::HistogramRef histogram)
{
    std::lock_guard guard(_lock);
    ASSERT(!_running && "SetJobExecuteHistogram must be called before Start");
    if (_running)
        return; // 워커가 이미 읽고 있다
    _jobExecute = std::move(histogram);
}

bool GlobalJobQueue::Start()
{
    {
        std::lock_guard guard(_lock);
        if (_running)
            return false;
        _running = true;
        _stopping = false;
    }

    for (int i = 0; i < _workerCount; ++i)
    {
        if (!_threads.Launch(ThreadRole::JobWorker, [this] { WorkerLoop(); }))
        {
            Stop();
            return false;
        }
    }
    return true;
}

void GlobalJobQueue::Stop()
{
    {
        std::lock_guard guard(_lock);
        if (!_running)
            return;
        _stopping = true;
    }
    _cv.notify_all();
    _threads.JoinAll(); // 실행 중이던 JobQueue는 현재 slice까지 마치고 멈춘다

    std::lock_guard guard(_lock);
    _queues.clear();
    _running = false;
}

void GlobalJobQueue::Register(JobQueueRef jobQueue)
{
    {
        std::lock_guard guard(_lock);
        if (_stopping)
            return;
        _queues.push_back(std::move(jobQueue));
    }
    _cv.notify_one();
}

void GlobalJobQueue::WorkerLoop()
{
    for (;;)
    {
        JobQueueRef jobQueue;
        {
            std::unique_lock lock(_lock);
            _cv.wait(lock, [this] { return _stopping || !_queues.empty(); });
            if (_stopping)
                return;

            jobQueue = std::move(_queues.front());
            _queues.pop_front();
        }

        jobQueue->Execute(Clock::now() + _timeSlice, _logger, _jobWait.get(), _jobExecute.get());
    }
}
} // namespace Common
