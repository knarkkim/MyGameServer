#pragma once

#include "IMetrics.h"
#include "IProfiler.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

// MetricsLib의 진입점. 프로세스에 하나 만들고, 모드에 따라 Metrics 또는 Profiling 중 하나만 켠다.
//
//   Off       : 둘 다 Null. HTTP 엔드포인트도 열지 않는다.
//   Metrics   : Metrics()가 실제 구현, Profiler()는 Null
//   Profiling : Profiler()가 실제 구현, Metrics()는 Null
//
// 켜지면 bindAddress에서 /metrics HTTP 엔드포인트를 연다 -> Prometheus가 주기적으로 긁어 간다(pull) -> Grafana.
// HTTP 처리는 prometheus-cpp(civetweb)의 자체 스레드에서 돈다. 게임 스레드(IOCP / Job)를 쓰지 않는다.
//
// Start / Stop은 생성한 스레드(메인)에서 부른다. Metrics() / Profiler()는 Start 전에도 부를 수 있지만
// 그때는 Null이 돌아오므로, 계측기는 Start 이후에 만든다.
namespace MetricsLib
{
    enum class Mode
    {
        Off,
        Metrics,
        Profiling
    };

    const char* ToString(Mode mode);
    bool TryParseMode(std::string_view text, Mode& out); // "off" / "metrics" / "profiling" (대소문자 무시)

    struct MetricsConfig
    {
        Mode mode = Mode::Off;
        std::string bindAddress = "127.0.0.1:9100"; // 프로세스마다 다른 포트 (예: GameServer 9100, BotClient 9101)
        Labels constantLabels;                       // 모든 시계열에 붙는 라벨 (예: {"service", "gameserver"})
        std::vector<double> profileBuckets;          // 비어 있으면 1us ~ 약 1s 지수 버킷
    };

    class MetricsRuntime
    {
    public:
        MetricsRuntime();
        ~MetricsRuntime();

        MetricsRuntime(const MetricsRuntime&) = delete;
        MetricsRuntime& operator=(const MetricsRuntime&) = delete;

        // mode가 Off면 아무것도 열지 않고 true. 엔드포인트를 못 열면 false (LastError) 이고 Off로 남는다
        bool Start(const MetricsConfig& config);
        void Stop(); // 엔드포인트를 닫는다. 이미 만든 핸들은 계속 써도 안전하다 (내보내지지만 않음)

        Mode GetMode() const;
        const std::string& LastError() const;

        IMetrics& Metrics();
        IProfiler& Profiler();

    private:
        struct Impl;
        std::unique_ptr<Impl> _impl;
    };
}
