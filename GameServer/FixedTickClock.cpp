#include "FixedTickClock.h"

#include <algorithm>

namespace GameServer
{
    namespace
    {
        constexpr std::uint64_t NANOS_PER_SECOND = 1'000'000'000ULL;
    }

    FixedTickClock::FixedTickClock(int tickRate, int maxCatchUpSteps)
        : _tickRate(tickRate), _maxCatchUpSteps(maxCatchUpSteps)
    {
    }

    void FixedTickClock::Start(Clock::time_point now)
    {
        _epoch = now;
        _tick = 0;
        _totalDropped = 0;
    }

    FixedTickClock::AdvanceResult FixedTickClock::Advance(Clock::time_point now)
    {
        AdvanceResult result;
        result.firstTick = _tick + 1;

        const std::uint64_t targetTick = TicksIn(now - _epoch);
        if (targetTick <= _tick)
            return result; // 일찍 깨어남: 이번엔 0스텝

        // 목표 틱까지 진행. 늦게 깨어나면 여러 스텝
        const std::uint64_t behind = targetTick - _tick;
        result.steps = static_cast<int>((std::min)(behind, static_cast<std::uint64_t>(_maxCatchUpSteps)));
        _tick += static_cast<std::uint64_t>(result.steps);

        // 상한을 넘어 못 따라잡은 틱은 버리고 epoch를 그만큼 뒤로 민다
        if (_tick < targetTick)
        {
            result.droppedTicks = targetTick - _tick;
            _totalDropped += result.droppedTicks;
            _epoch += DurationOf(result.droppedTicks);
        }

        return result;
    }

    std::uint64_t FixedTickClock::TicksIn(Clock::duration elapsed) const
    {
        // 1/30초는 ns로 나누어떨어지지 않으므로(33,333,333.3ns) "경과 ns * rate / 10^9"로 정수 계산
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
        if (ns <= 0)
            return 0;
        return static_cast<std::uint64_t>(ns) * static_cast<std::uint64_t>(_tickRate) / NANOS_PER_SECOND;
    }

    std::chrono::nanoseconds FixedTickClock::DurationOf(std::uint64_t ticks) const
    {
        return std::chrono::nanoseconds(
            static_cast<std::int64_t>(ticks * NANOS_PER_SECOND / static_cast<std::uint64_t>(_tickRate)));
    }
}
