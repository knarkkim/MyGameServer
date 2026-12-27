#pragma once

#include "GameRule.h"
#include "MetricsRuntime.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

// GameServer 실행 설정. 시작 시 JSON 파일(기본 config/GameServer.json)에서 한 번 읽고, 실행 중에는 읽기만 한다.
//
// - 파일에 없는 항목은 아래 기본값을 쓴다 (일부만 적어도 된다).
// - 모르는 키, 타입이 다른 값, 범위를 벗어난 값은 무시하지 않고 오류로 돌려준다 (오타가 조용히 기본값이 되지 않게).
// - JSON 안에 // 주석을 써도 된다.
//
// 새 항목을 추가할 때: 아래 구조체에 필드(기본값 포함) -> ServerConfig.cpp의 해당 섹션 파서에 한 줄 -> config/GameServer.json 예시
namespace GameServer
{
    struct NetworkConfig
    {
        std::string bindAddress = "127.0.0.1"; // IPv4
        std::uint16_t port = 7777;
        int iocpWorkerCount = 2;
        int jobWorkerCount = 1;        // Job 워커 스레드 수 (Room 틱, 패킷 처리 Job을 실행)
        int acceptCount = 16;          // 미리 걸어 두는 AcceptEx 수 (동시에 받아 줄 수 있는 접속 대기)
        std::size_t maxUsers = 10000;  // 동시 로그인 상한
    };

    // 게임 틱 (고정 스텝). Room이 쓴다
    struct TickConfig
    {
        int tickRate = 30;        // 초당 틱
        int maxCatchUpSteps = 5;  // 한 번 깨어났을 때 따라잡는 최대 스텝 수. 넘는 만큼은 버린다 (spiral of death 방지)

        // 타이머 주기 (30Hz = 33.3ms)
        std::chrono::nanoseconds Interval() const { return std::chrono::nanoseconds(1'000'000'000LL / tickRate); }

        // 시간 -> 틱 수 (반올림, 최소 1). 예: 30Hz에서 200ms = 6틱
        template <typename Rep, typename Period>
        std::uint64_t TicksFor(std::chrono::duration<Rep, Period> duration) const
        {
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
            const auto ticks = (static_cast<long double>(ns) * tickRate) / 1'000'000'000.0L;
            const auto rounded = static_cast<std::uint64_t>(ticks + 0.5L);
            return rounded == 0 ? 1 : rounded;
        }
    };

    // Metrics / Profiling (MetricsLib). 켜면 bindAddress에서 /metrics를 연다 -> Prometheus가 긁어 간다
    struct MetricsSettings
    {
        MetricsLib::Mode mode = MetricsLib::Mode::Off; // "off" / "metrics" / "profiling"(= metrics + 구간 측정)
        std::string bindAddress = "127.0.0.1:9100";   // host:port
    };

    struct ServerConfig
    {
        NetworkConfig network;
        TickConfig tick;
        GameRuleConfig game;
        MetricsSettings metrics;
        std::string gameResultPath = "results/game_results.jsonl"; // 실행 위치 기준. 빈 문자열이면 기록하지 않는다
    };

    struct ServerConfigLoadResult
    {
        std::optional<ServerConfig> config; // 비어 있으면 error에 이유
        std::string error;
    };

    // 파일을 읽어 기본값 위에 덮어쓴다. 파일이 없거나 형식이 틀리면 config가 비어 있다
    ServerConfigLoadResult LoadServerConfig(const std::filesystem::path& path);

    // 로그용 한 줄 요약
    std::string Describe(const ServerConfig& config);
}
