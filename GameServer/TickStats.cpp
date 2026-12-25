#include "TickStats.h"

namespace GameServer
{
    void TickStats::Reset(Clock::time_point now, std::uint64_t currentTick, std::uint64_t totalDropped)
    {
        _windowStartedAt = now;
        _windowStartTick = currentTick;
        _windowStartDropped = totalDropped;
        _lastWakeAt = now;
        _wakes = 0;
        _maxSteps = 0;
        _maxWakeInterval = {};
        _skipped.store(0, std::memory_order_relaxed);
    }

    void TickStats::OnWake(Clock::time_point now, int steps)
    {
        const auto interval = now - _lastWakeAt;
        _lastWakeAt = now;

        ++_wakes;
        if (steps > _maxSteps)
            _maxSteps = steps;
        if (interval > _maxWakeInterval)
            _maxWakeInterval = interval;
    }

    std::optional<TickStats::Report> TickStats::TryCollect(
        Clock::time_point now, std::uint64_t currentTick, std::uint64_t totalDropped)
    {
        if (now - _windowStartedAt < WINDOW)
            return std::nullopt;

        Report report;
        report.tick = currentTick;
        report.steps = currentTick - _windowStartTick;
        report.wakes = _wakes;
        report.maxSteps = _maxSteps;
        report.maxWakeInterval = _maxWakeInterval;
        report.dropped = totalDropped - _windowStartDropped;
        report.skipped = _skipped.exchange(0, std::memory_order_relaxed);

        // 다음 구간 시작 (_lastWakeAt은 이어서 쓴다)
        _windowStartedAt = now;
        _windowStartTick = currentTick;
        _windowStartDropped = totalDropped;
        _wakes = 0;
        _maxSteps = 0;
        _maxWakeInterval = {};

        return report;
    }
}
