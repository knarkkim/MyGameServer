#pragma once

#include "IMetrics.h"

#include <chrono>
#include <string_view>

// 프로파일링: 코드 구간의 실행 시간 분포를 잰다. Metrics와 같은 출구(Prometheus)를 쓰지만 목적과 비용이 다르다.
//
//   Metrics   : 운영 지표. 항상 켜 둘 수 있을 만큼 가볍게, 수가 적게.
//   Profiling : 병목 분석. 핫패스 구간마다 시계를 두 번 읽고 히스토그램에 넣는다 -> 측정할 때만 켠다.
//
// Profiling 모드는 Metrics 위에 구간 측정을 더한 것이다 (MetricsRuntime의 Mode). Profiling 모드가 아니면
// 구간 핸들이 비어 있어 PROFILE_SCOPE는 시계도 읽지 않는다. METRICSLIB_DISABLE_PROFILING을 정의하면 매크로 자체가 사라진다.
//
// 사용 예
//   // 시작 시 한 번 (멤버나 static으로 보관)
//   _simulateSection = runtime.Profiler().Section("room_simulate_tick");
//   // 핫패스
//   void Room::SimulateTick(...) { PROFILE_SCOPE(_simulateSection); ... }
//
// Prometheus에는 profile_section_seconds{section="room_simulate_tick"} 히스토그램으로 나간다
// (_count = 호출 수, _sum = 누적 시간, _bucket = 분포 -> Grafana에서 p50/p99).
namespace MetricsLib
{
    // 구간 하나의 핸들. 복사해도 된다. 비어 있으면(Profiling 모드가 아니면) 기록하지 않는다
    class ProfileSection
    {
    public:
        ProfileSection() = default;
        explicit ProfileSection(HistogramRef histogram) : _histogram(std::move(histogram)) {}

        bool IsEnabled() const { return _histogram != nullptr; }

        void Record(std::chrono::steady_clock::duration elapsed) const
        {
            if (_histogram)
                _histogram->Observe(std::chrono::duration<double>(elapsed).count());
        }

    private:
        HistogramRef _histogram;
    };

    // 생성부터 소멸까지의 시간을 구간에 기록한다. section은 이 객체보다 오래 살아야 한다 (멤버 / static)
    class ScopedProfile
    {
    public:
        explicit ScopedProfile(const ProfileSection& section) : _section(section)
        {
            if (_section.IsEnabled())
                _start = std::chrono::steady_clock::now();
        }

        ~ScopedProfile()
        {
            if (_section.IsEnabled())
                _section.Record(std::chrono::steady_clock::now() - _start);
        }

        ScopedProfile(const ScopedProfile&) = delete;
        ScopedProfile& operator=(const ScopedProfile&) = delete;

    private:
        const ProfileSection& _section;
        std::chrono::steady_clock::time_point _start{};
    };

    class IProfiler
    {
    public:
        virtual ~IProfiler() = default;

        virtual bool IsEnabled() const = 0;

        // 구간 이름은 라벨 값이 된다. 고정된 이름만 쓴다 (런타임에 만든 문자열 X)
        virtual ProfileSection Section(std::string_view name) = 0;
    };
}

#define METRICSLIB_CONCAT_INNER(a, b) a##b
#define METRICSLIB_CONCAT(a, b) METRICSLIB_CONCAT_INNER(a, b)

#ifdef METRICSLIB_DISABLE_PROFILING
#define PROFILE_SCOPE(section) ((void)0)
#else
#define PROFILE_SCOPE(section) const ::MetricsLib::ScopedProfile METRICSLIB_CONCAT(_profileScope, __LINE__)(section)
#endif
