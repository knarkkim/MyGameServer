#pragma once

// 내부 헤더: MetricsLib 밖에서 include하지 않는다 (prometheus-cpp 헤더를 숨기기 위해)

#include "IMetrics.h"
#include "IProfiler.h"

#include <prometheus/registry.h>

#include <memory>
#include <vector>

namespace MetricsLib
{
    class PrometheusMetrics final : public IMetrics
    {
    public:
        PrometheusMetrics(std::shared_ptr<prometheus::Registry> registry, Labels constantLabels);

        bool IsEnabled() const override { return true; }
        CounterRef Counter(std::string_view name, std::string_view help, const Labels& labels) override;
        GaugeRef Gauge(std::string_view name, std::string_view help, const Labels& labels) override;
        HistogramRef Histogram(std::string_view name, std::string_view help, const std::vector<double>& buckets,
            const Labels& labels) override;

    private:
        const std::shared_ptr<prometheus::Registry> _registry;
        const Labels _constantLabels;
    };

    // 모든 구간을 profile_section_seconds{section="..."} 히스토그램 하나의 시계열들로 내보낸다
    class PrometheusProfiler final : public IProfiler
    {
    public:
        static constexpr const char* METRIC_NAME = "profile_section_seconds";

        PrometheusProfiler(std::shared_ptr<prometheus::Registry> registry, Labels constantLabels,
            std::vector<double> buckets);

        bool IsEnabled() const override { return true; }
        ProfileSection Section(std::string_view name) override;

    private:
        PrometheusMetrics _metrics; // 히스토그램 생성을 재사용
        const std::vector<double> _buckets;
    };
}
