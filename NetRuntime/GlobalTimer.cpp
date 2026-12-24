#include "GlobalTimer.h"

#include "CoreMacro.h"

#include <exception>

using namespace ServerCore;

namespace Common
{
GlobalTimer::GlobalTimer(ILoggerRef logger) : _logger(logger), _thread(logger) {}

GlobalTimer::~GlobalTimer()
{
    Stop();
}

bool GlobalTimer::Start()
{
    {
        std::lock_guard guard(_lock);
        if (_running)
            return false;
        _running = true;
        _stopping = false;
    }
    if (!_thread.Launch(ThreadRole::Background, [this] { Run(); }))
    {
        std::lock_guard guard(_lock);
        _running = false;
        return false;
    }
    return true;
}

void GlobalTimer::Stop()
{
    {
        std::lock_guard guard(_lock);
        if (!_running)
            return;
        _stopping = true;
    }
    _cv.notify_all();
    _thread.JoinAll();

    std::lock_guard guard(_lock);
    _queue = {};
    _tasks.clear();
    _running = false;
}

GlobalTimer::TimerId GlobalTimer::Schedule(Clock::duration delay, Callback callback)
{
    return Add(delay, Clock::duration::zero(), std::move(callback));
}

GlobalTimer::TimerId GlobalTimer::ScheduleRepeat(Clock::duration interval, Callback callback)
{
    if (interval <= Clock::duration::zero())
        return INVALID_TIMER_ID;
    return Add(interval, interval, std::move(callback));
}

bool GlobalTimer::Cancel(TimerId id)
{
    std::lock_guard guard(_lock);
    return _tasks.erase(id) > 0; // 큐에 남은 Entry는 꺼낼 때 무시된다
}

GlobalTimer::TimerId GlobalTimer::Add(Clock::duration delay, Clock::duration interval, Callback callback)
{
    if (!callback)
        return INVALID_TIMER_ID;

    TimerId id;
    {
        std::lock_guard guard(_lock);
        if (!_running || _stopping)
            return INVALID_TIMER_ID;

        id = _nextId++;
        _tasks.emplace(id, Task{std::move(callback), interval});
        _queue.push(Entry{Clock::now() + delay, id});
    }
    _cv.notify_one(); // 새 예약이 가장 이를 수 있으니 대기 시간을 다시 계산하게 깨운다
    return id;
}

void GlobalTimer::Run()
{
    std::unique_lock lock(_lock);
    while (!_stopping)
    {
        if (_queue.empty())
        {
            _cv.wait(lock);
            continue;
        }

        const Entry next = _queue.top();
        if (Clock::now() < next.due)
        {
            _cv.wait_until(lock, next.due);
            continue;
        }
        _queue.pop();

        const auto it = _tasks.find(next.id);
        if (it == _tasks.end())
            continue; // 취소된 예약

        Callback callback = it->second.callback;
        const Clock::duration interval = it->second.interval;
        if (interval == Clock::duration::zero())
            _tasks.erase(it);

        // 콜백 실행 중에는 lock을 풀어 둔다 (콜백 안에서 Schedule/Cancel 가능)
        lock.unlock();
        try
        {
            callback();
        }
        catch (const std::exception& e)
        {
            SERVER_LOG_ERRORF(_logger, "Timer callback exception. id={}, what={}", next.id, e.what());
        }
        catch (...)
        {
            SERVER_LOG_ERRORF(_logger, "Timer callback unknown exception. id={}", next.id);
        }
        lock.lock();

        // 반복 예약: 콜백 안에서 취소되지 않았다면 다시 넣는다.
        // 많이 밀렸으면(due + interval이 이미 지남) 몰아서 실행하지 않고 지금부터 interval 뒤로 잡는다.
        if (interval > Clock::duration::zero() && _tasks.contains(next.id))
        {
            const auto now = Clock::now();
            auto due = next.due + interval;
            if (due < now)
                due = now + interval;
            _queue.push(Entry{due, next.id});
        }
    }
}
} // namespace Common
