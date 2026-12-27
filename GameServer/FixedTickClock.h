#pragma once

#include <chrono>
#include <cstdint>

namespace GameServer
{
    // 고정 스텝 시간축. "지금 시각"을 주면 이번에 시뮬레이션할 스텝 수를 알려 준다.
    //
    //   목표 틱 = (now - epoch) * tickRate   <- 남은 시간을 누적하지 않고 매번 절대 시각으로 계산 (오차 누적 없음)
    //   현재 틱 < 목표 틱이면 그 차이만큼 스텝 (최대 maxCatchUpSteps)
    //
    // 틱의 의미: 틱 하나 = 게임 시간 1/tickRate초. 틱 번호는 빠짐없이 이어진다.
    // 너무 밀려서 maxCatchUpSteps로도 못 따라잡으면 남은 틱은 버리고 epoch를 그만큼 뒤로 민다(spiral of death 방지).
    // 그러면 게임 시간이 실제 시간보다 그만큼 늦어진다 -> 틱은 "시뮬레이션 시간"이고 실제 시각과 1:1이 아니다.
    // (클라이언트는 실제 시각으로 틱을 추정하지 말고, 서버가 보내는 틱 번호로 재동기화해야 한다)
    //
    // 스레드/네트워크를 모르는 순수 로직이다. 시각을 인자로 받으므로 단위 테스트할 수 있다.
    class FixedTickClock
    {
    public:
        using Clock = std::chrono::steady_clock;

        struct AdvanceResult
        {
            std::uint64_t firstTick = 0;    // 이번에 시뮬레이션할 첫 틱 번호 (steps > 0일 때만 의미)
            int steps = 0;                  // 시뮬레이션할 스텝 수: firstTick, firstTick+1, ...
            std::uint64_t droppedTicks = 0; // 따라잡지 못해 버린 틱 수
        };

        FixedTickClock(int tickRate, int maxCatchUpSteps);

        // 틱 0을 now로 잡는다. 현재 틱과 버린 틱 누적을 0으로
        void Start(Clock::time_point now);

        // now까지 지났어야 할 틱만큼 현재 틱을 진행시키고, 이번에 돌릴 스텝을 돌려준다.
        // 호출자는 firstTick부터 steps개의 틱을 순서대로 시뮬레이션한다.
        AdvanceResult Advance(Clock::time_point now);

        // tick이 시작돼야 하는 시각 (epoch 기준). 틱을 버리면 epoch가 밀리므로 그 뒤의 시각도 함께 밀린다
        Clock::time_point TimeOf(std::uint64_t tick) const { return _epoch + DurationOf(tick); }

        std::uint64_t CurrentTick() const { return _tick; }               // 마지막으로 진행시킨 틱 번호
        std::uint64_t TotalDroppedTicks() const { return _totalDropped; } // Start 이후 버린 틱 누적

        int TickRate() const { return _tickRate; }
        float DeltaSeconds() const { return 1.0f / static_cast<float>(_tickRate); }

    private:
        std::uint64_t TicksIn(Clock::duration elapsed) const;      // elapsed 동안 지났어야 할 틱 수
        std::chrono::nanoseconds DurationOf(std::uint64_t ticks) const; // 틱 n개의 길이

        const int _tickRate;
        const int _maxCatchUpSteps;

        Clock::time_point _epoch{}; // 틱 0의 시각 (틱을 버리면 뒤로 밀린다)
        std::uint64_t _tick = 0;
        std::uint64_t _totalDropped = 0;
    };
}
