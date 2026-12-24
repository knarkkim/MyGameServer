#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <utility>

namespace Common
{
// JobQueue에서 실행되는 작업 단위.
// 콜백 외에 "큐에 들어간 시각"과 "취소 여부"를 함께 들고 있어
//   - 대기 시간(실행 시작 - EnqueuedAt) 측정
//   - 타이머로 예약해 둔 Job 취소
// 등에 쓸 수 있다.
class Job
{
public:
    using Clock = std::chrono::steady_clock;
    using Callback = std::function<void()>;

    explicit Job(Callback callback) : _callback(std::move(callback)) {}

    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;

    // 취소된 Job은 아무것도 하지 않는다.
    void Execute()
    {
        if (!IsCanceled() && _callback)
            _callback();
    }

    // 어느 스레드에서 호출해도 된다. 이미 실행 중이면 멈추지 않는다.
    void Cancel() { _canceled.store(true); }
    bool IsCanceled() const { return _canceled.load(); }

    // JobQueue::Push 시점에 기록된다.
    Clock::time_point EnqueuedAt() const { return _enqueuedAt; }

private:
    friend class JobQueue;
    void MarkEnqueued() { _enqueuedAt = Clock::now(); }

    Callback _callback;
    Clock::time_point _enqueuedAt{};
    std::atomic<bool> _canceled{false};
};

using JobRef = std::shared_ptr<Job>;
} // namespace Common
