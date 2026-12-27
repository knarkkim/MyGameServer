#pragma once

#include "IMetrics.h"
#include "IProfiler.h"

// 꺼진 쪽(모드가 아닌 쪽)에 돌려주는 구현. 모든 호출이 아무 일도 하지 않는다.
namespace MetricsLib
{
    class NullMetrics final : public IMetrics
    {
    public:
        bool IsEnabled() const override { return false; }
        CounterRef Counter(std::string_view, std::string_view, const Labels&) override;
        GaugeRef Gauge(std::string_view, std::string_view, const Labels&) override;
        HistogramRef Histogram(std::string_view, std::string_view, const std::vector<double>&, const Labels&) override;
    };

    class NullProfiler final : public IProfiler
    {
    public:
        bool IsEnabled() const override { return false; }
        ProfileSection Section(std::string_view) override { return ProfileSection{}; } // 빈 핸들: 시계도 읽지 않는다
    };
}
