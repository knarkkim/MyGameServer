#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>

namespace GameServer
{
    // 게임 틱 통계. 1초 구간마다 결과(Report)를 만들어 주고 다음 구간을 시작한다.
    //
    // OnSkipped만 타이머 스레드에서 호출된다(atomic). 나머지는 Room Job 안에서만 호출한다.
    // 스텝 수/버린 틱은 따로 세지 않고, 구간 시작 시점의 현재 틱/버린 틱 누적과의 차이로 계산한다.
    class TickStats
    {
    public:
        using Clock = std::chrono::steady_clock;

        struct Report
        {
            std::uint64_t tick = 0;              // 구간 끝의 현재 틱
            std::uint64_t steps = 0;             // 구간 동안 시뮬레이션한 스텝 수 (목표: tickRate)
            int wakes = 0;                       // 구간 동안 Update가 실행된 횟수
            int maxSteps = 0;                    // 한 번 깨어났을 때 돈 최대 스텝 수
            Clock::duration maxWakeInterval{};   // 가장 길었던 깨우기 간격
            std::uint64_t dropped = 0;           // 구간 동안 버린 틱
            int skipped = 0;                     // 이전 Update가 아직 안 끝나 건너뛴 깨우기 수
        };

        void Reset(Clock::time_point now, std::uint64_t currentTick, std::uint64_t totalDropped);

        // Update가 실행될 때마다 (Room Job)
        void OnWake(Clock::time_point now, int steps);
        // 타이머가 Update 넣기를 건너뛸 때마다 (타이머 스레드)
        void OnSkipped() noexcept { _skipped.fetch_add(1, std::memory_order_relaxed); }

        // 구간(1초)이 끝났으면 Report를 돌려주고 다음 구간을 시작한다. 아직이면 nullopt
        std::optional<Report> TryCollect(Clock::time_point now, std::uint64_t currentTick, std::uint64_t totalDropped);

    private:
        static constexpr auto WINDOW = std::chrono::seconds(1);

        Clock::time_point _windowStartedAt{};
        std::uint64_t _windowStartTick = 0;
        std::uint64_t _windowStartDropped = 0;

        Clock::time_point _lastWakeAt{};
        int _wakes = 0;
        int _maxSteps = 0;
        Clock::duration _maxWakeInterval{};

        std::atomic<int> _skipped{0};
    };
}
