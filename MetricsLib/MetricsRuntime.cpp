#include "MetricsRuntime.h"

#include "NullMetrics.h"
#include "PrometheusMetrics.h"

#include <prometheus/exposer.h>
#include <prometheus/registry.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <string>

namespace MetricsLib
{
    // ---------------------------------------------------------------------
    // 버킷 도우미
    // ---------------------------------------------------------------------

    std::vector<double> ExponentialBuckets(double start, double factor, int count)
    {
        std::vector<double> buckets;
        buckets.reserve(static_cast<std::size_t>((std::max)(count, 0)));
        for (int i = 0; i < count; ++i)
            buckets.push_back(start * std::pow(factor, i));
        return buckets;
    }

    std::vector<double> LinearBuckets(double start, double width, int count)
    {
        std::vector<double> buckets;
        buckets.reserve(static_cast<std::size_t>((std::max)(count, 0)));
        for (int i = 0; i < count; ++i)
            buckets.push_back(start + width * i);
        return buckets;
    }

    // ---------------------------------------------------------------------
    // Mode
    // ---------------------------------------------------------------------

    const char* ToString(Mode mode)
    {
        switch (mode)
        {
        case Mode::Off:       return "off";
        case Mode::Metrics:   return "metrics";
        case Mode::Profiling: return "profiling";
        default:              return "unknown";
        }
    }

    bool TryParseMode(std::string_view text, Mode& out)
    {
        std::string lower(text);
        std::transform(lower.begin(), lower.end(), lower.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (lower == "off")
            out = Mode::Off;
        else if (lower == "metrics")
            out = Mode::Metrics;
        else if (lower == "profiling")
            out = Mode::Profiling;
        else
            return false;
        return true;
    }

    // ---------------------------------------------------------------------
    // MetricsRuntime
    // ---------------------------------------------------------------------

    struct MetricsRuntime::Impl
    {
        Mode mode = Mode::Off;
        std::string lastError;

        std::shared_ptr<prometheus::Registry> registry;
        std::unique_ptr<prometheus::Exposer> exposer;

        NullMetrics nullMetrics;
        NullProfiler nullProfiler;
        std::unique_ptr<PrometheusMetrics> metrics;   // Metrics 모드에서만
        std::unique_ptr<PrometheusProfiler> profiler; // Profiling 모드에서만
    };

    MetricsRuntime::MetricsRuntime() : _impl(std::make_unique<Impl>()) {}

    MetricsRuntime::~MetricsRuntime()
    {
        Stop();
    }

    bool MetricsRuntime::Start(const MetricsConfig& config)
    {
        Stop();
        _impl->lastError.clear();

        if (config.mode == Mode::Off)
            return true;

        try
        {
            auto registry = std::make_shared<prometheus::Registry>();
            auto exposer = std::make_unique<prometheus::Exposer>(config.bindAddress); // 포트를 못 열면 예외
            exposer->RegisterCollectable(registry);

            // Metrics는 두 모드 모두에서 켠다. Profiling은 그 위에 구간 측정을 더한다
            // (분석할 때 틱 지연 / 대기 시간 같은 증상과 구간 비용을 같은 시간 축에서 보기 위해)
            _impl->metrics = std::make_unique<PrometheusMetrics>(registry, config.constantLabels);

            if (config.mode == Mode::Profiling)
            {
                auto buckets = config.profileBuckets.empty() ? ExponentialBuckets(1e-6, 2.0, 21) // 1us ~ 약 1s
                                                             : config.profileBuckets;
                _impl->profiler = std::make_unique<PrometheusProfiler>(registry, config.constantLabels, std::move(buckets));
            }

            _impl->registry = std::move(registry);
            _impl->exposer = std::move(exposer);
            _impl->mode = config.mode;
            return true;
        }
        catch (const std::exception& e)
        {
            _impl->lastError = std::string("metrics endpoint start failed (") + config.bindAddress + "): " + e.what();
            Stop();
            return false;
        }
    }

    void MetricsRuntime::Stop()
    {
        // 엔드포인트만 닫는다. 이미 나간 핸들은 레지스트리를 붙잡고 있어 계속 써도 안전하다
        _impl->exposer.reset();
        _impl->metrics.reset();
        _impl->profiler.reset();
        _impl->registry.reset();
        _impl->mode = Mode::Off;
    }

    Mode MetricsRuntime::GetMode() const
    {
        return _impl->mode;
    }

    const std::string& MetricsRuntime::LastError() const
    {
        return _impl->lastError;
    }

    IMetrics& MetricsRuntime::Metrics()
    {
        if (_impl->metrics)
            return *_impl->metrics;
        return _impl->nullMetrics;
    }

    IProfiler& MetricsRuntime::Profiler()
    {
        if (_impl->profiler)
            return *_impl->profiler;
        return _impl->nullProfiler;
    }
}
