#pragma once

#include "ThreadManager.h"
#include "Types.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <unordered_map>
#include <vector>

namespace Common
{
// 프로세스 전역 타이머. 전용 스레드 1개가 예약된 콜백을 시간 순서대로 실행한다.
//
// - 콜백은 타이머 스레드에서 실행된다. 오래 걸리는 작업을 하면 뒤의 타이머가 전부 밀리므로
//   무거운 일은 다른 곳(워커, Job 큐 등)으로 넘길 것.
// - 콜백 안에서 Schedule / Cancel을 호출해도 된다.
class GlobalTimer
{
public:
    using Clock = std::chrono::steady_clock;
    using TimerId = std::uint64_t;
    using Callback = std::function<void()>;

    static constexpr TimerId INVALID_TIMER_ID = 0;

    explicit GlobalTimer(ServerCore::ILoggerRef logger);
    ~GlobalTimer();

    GlobalTimer(const GlobalTimer&) = delete;
    GlobalTimer& operator=(const GlobalTimer&) = delete;

    bool Start();
    void Stop(); // 아직 실행되지 않은 예약은 버린다. 여러 번 호출해도 안전하다.

    // delay 뒤에 한 번 실행
    TimerId Schedule(Clock::duration delay, Callback callback);
    // interval마다 반복 실행 (첫 실행은 interval 뒤)
    TimerId ScheduleRepeat(Clock::duration interval, Callback callback);
    // 예약 취소. 이미 실행 중인 콜백은 멈추지 않는다.
    bool Cancel(TimerId id);

private:
    struct Entry
    {
        Clock::time_point due;
        TimerId id;
    };

    struct Later
    {
        bool operator()(const Entry& a, const Entry& b) const { return a.due > b.due; }
    };

    struct Task
    {
        Callback callback;
        Clock::duration interval; // zero면 1회성
    };

    TimerId Add(Clock::duration delay, Clock::duration interval, Callback callback);
    void Run();

    ServerCore::ILoggerRef _logger;
    ServerCore::ThreadManager _thread;

    std::mutex _lock;
    std::condition_variable _cv;
    std::priority_queue<Entry, std::vector<Entry>, Later> _queue; // 가장 이른 due가 top
    std::unordered_map<TimerId, Task> _tasks;                     // 취소되면 여기서만 지운다
    TimerId _nextId = 1;
    bool _running = false;
    bool _stopping = false;
};
} // namespace Common
