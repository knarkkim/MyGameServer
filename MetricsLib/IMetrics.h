#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// 운영 Metrics 인터페이스 (Counter / Gauge / Histogram).
// 구현(prometheus-cpp)은 MetricsRuntime 뒤에 숨어 있어서, 사용하는 쪽은 prometheus 헤더를 모른다.
//
// 사용 규칙
// - 계측기는 시작 시 한 번 만들고(Counter / Gauge / Histogram) 핸들을 멤버로 들고 쓴다.
//   만드는 비용은 크고(레지스트리 lock), 핸들을 쓰는 비용은 작다(atomic).
// - 핸들(Increment / Set / Observe)은 어느 스레드에서 불러도 된다.
// - 라벨은 값의 종류가 제한된 것만 쓴다 (패킷 종류, 결과 분류 등).
//   room_id, user_id, game_id, account_id처럼 계속 늘어나는 값은 라벨로 쓰지 않는다 (카디널리티 폭발).
// - Metrics 모드가 아니면 Null 구현이 돌아온다 -> 호출해도 아무 일도 하지 않는다.
namespace MetricsLib
{
    using Labels = std::map<std::string, std::string>;

    class ICounter
    {
    public:
        virtual ~ICounter() = default;
        virtual void Increment(double value = 1.0) = 0; // 누적만 한다 (음수 불가)
    };

    class IGauge
    {
    public:
        virtual ~IGauge() = default;
        virtual void Set(double value) = 0;
        virtual void Increment(double value = 1.0) = 0;
        virtual void Decrement(double value = 1.0) = 0;
    };

    class IHistogram
    {
    public:
        virtual ~IHistogram() = default;
        virtual void Observe(double value) = 0; // 시간은 초 단위로 넣는다 (Prometheus 관례: *_seconds)
    };

    using CounterRef = std::shared_ptr<ICounter>;
    using GaugeRef = std::shared_ptr<IGauge>;
    using HistogramRef = std::shared_ptr<IHistogram>;

    class IMetrics
    {
    public:
        virtual ~IMetrics() = default;

        virtual bool IsEnabled() const = 0;

        // 같은 name은 같은 종류, 같은 help로 등록한다. labels가 다르면 같은 metric의 다른 시계열이 된다.
        // name 규칙: [a-zA-Z_:][a-zA-Z0-9_:]*  (예: gameserver_packets_received_total)
        virtual CounterRef Counter(std::string_view name, std::string_view help, const Labels& labels = {}) = 0;
        virtual GaugeRef Gauge(std::string_view name, std::string_view help, const Labels& labels = {}) = 0;
        virtual HistogramRef Histogram(std::string_view name, std::string_view help, const std::vector<double>& buckets,
            const Labels& labels = {}) = 0;
    };

    // 히스토그램 버킷 경계 도우미
    std::vector<double> ExponentialBuckets(double start, double factor, int count); // start, start*f, start*f^2 ...
    std::vector<double> LinearBuckets(double start, double width, int count);       // start, start+w, start+2w ...
}
