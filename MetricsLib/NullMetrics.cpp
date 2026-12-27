#include "NullMetrics.h"

namespace MetricsLib
{
    namespace
    {
        class NullCounter final : public ICounter
        {
        public:
            void Increment(double) override {}
        };

        class NullGauge final : public IGauge
        {
        public:
            void Set(double) override {}
            void Increment(double) override {}
            void Decrement(double) override {}
        };

        class NullHistogram final : public IHistogram
        {
        public:
            void Observe(double) override {}
        };
    }

    // 상태가 없으므로 하나씩만 만들어 공유한다
    CounterRef NullMetrics::Counter(std::string_view, std::string_view, const Labels&)
    {
        static const auto instance = std::make_shared<NullCounter>();
        return instance;
    }

    GaugeRef NullMetrics::Gauge(std::string_view, std::string_view, const Labels&)
    {
        static const auto instance = std::make_shared<NullGauge>();
        return instance;
    }

    HistogramRef NullMetrics::Histogram(std::string_view, std::string_view, const std::vector<double>&, const Labels&)
    {
        static const auto instance = std::make_shared<NullHistogram>();
        return instance;
    }
}
