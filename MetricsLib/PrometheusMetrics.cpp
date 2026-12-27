#include "PrometheusMetrics.h"

#include <prometheus/counter.h>
#include <prometheus/gauge.h>
#include <prometheus/histogram.h>

#include <string>

namespace MetricsLib
{
    namespace
    {
        // 핸들은 레지스트리를 함께 붙잡는다 -> 런타임이 먼저 Stop / 소멸해도 핸들이 가리키는 시계열은 살아 있다
        class PrometheusCounter final : public ICounter
        {
        public:
            PrometheusCounter(std::shared_ptr<prometheus::Registry> registry, prometheus::Counter& counter)
                : _registry(std::move(registry)), _counter(counter)
            {
            }
            void Increment(double value) override { _counter.Increment(value); }

        private:
            std::shared_ptr<prometheus::Registry> _registry;
            prometheus::Counter& _counter;
        };

        class PrometheusGauge final : public IGauge
        {
        public:
            PrometheusGauge(std::shared_ptr<prometheus::Registry> registry, prometheus::Gauge& gauge)
                : _registry(std::move(registry)), _gauge(gauge)
            {
            }
            void Set(double value) override { _gauge.Set(value); }
            void Increment(double value) override { _gauge.Increment(value); }
            void Decrement(double value) override { _gauge.Decrement(value); }

        private:
            std::shared_ptr<prometheus::Registry> _registry;
            prometheus::Gauge& _gauge;
        };

        class PrometheusHistogram final : public IHistogram
        {
        public:
            PrometheusHistogram(std::shared_ptr<prometheus::Registry> registry, prometheus::Histogram& histogram)
                : _registry(std::move(registry)), _histogram(histogram)
            {
            }
            void Observe(double value) override { _histogram.Observe(value); }

        private:
            std::shared_ptr<prometheus::Registry> _registry;
            prometheus::Histogram& _histogram;
        };
    }

    // ---------------------------------------------------------------------
    // PrometheusMetrics
    // 같은 이름으로 다시 등록하면 레지스트리가 기존 family를 돌려준다(Merge). 종류가 다르면 예외 -> 시작 시 바로 드러난다
    // ---------------------------------------------------------------------

    PrometheusMetrics::PrometheusMetrics(std::shared_ptr<prometheus::Registry> registry, Labels constantLabels)
        : _registry(std::move(registry)), _constantLabels(std::move(constantLabels))
    {
    }

    CounterRef PrometheusMetrics::Counter(std::string_view name, std::string_view help, const Labels& labels)
    {
        auto& family = prometheus::BuildCounter()
                           .Name(std::string(name))
                           .Help(std::string(help))
                           .Labels(_constantLabels)
                           .Register(*_registry);
        return std::make_shared<PrometheusCounter>(_registry, family.Add(labels));
    }

    GaugeRef PrometheusMetrics::Gauge(std::string_view name, std::string_view help, const Labels& labels)
    {
        auto& family = prometheus::BuildGauge()
                           .Name(std::string(name))
                           .Help(std::string(help))
                           .Labels(_constantLabels)
                           .Register(*_registry);
        return std::make_shared<PrometheusGauge>(_registry, family.Add(labels));
    }

    HistogramRef PrometheusMetrics::Histogram(std::string_view name, std::string_view help,
        const std::vector<double>& buckets, const Labels& labels)
    {
        auto& family = prometheus::BuildHistogram()
                           .Name(std::string(name))
                           .Help(std::string(help))
                           .Labels(_constantLabels)
                           .Register(*_registry);
        return std::make_shared<PrometheusHistogram>(_registry, family.Add(labels, buckets));
    }

    // ---------------------------------------------------------------------
    // PrometheusProfiler
    // ---------------------------------------------------------------------

    PrometheusProfiler::PrometheusProfiler(std::shared_ptr<prometheus::Registry> registry, Labels constantLabels,
        std::vector<double> buckets)
        : _metrics(std::move(registry), std::move(constantLabels)), _buckets(std::move(buckets))
    {
    }

    ProfileSection PrometheusProfiler::Section(std::string_view name)
    {
        return ProfileSection(_metrics.Histogram(METRIC_NAME, "Elapsed time of profiled code sections", _buckets,
            Labels{{"section", std::string(name)}}));
    }
}
