#pragma once

#include "BotState.h"
#include "Types.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace Bot
{
enum class BotOutcome : std::uint8_t
{
    Succeeded,
    Failed,
    Incomplete // 전체 실행 기한까지 끝나지 못함
};

const char* ToString(BotOutcome outcome);

// 봇 하나의 최종 결과. 봇마다 한 번만 만든다.
struct BotResult
{
    int botId = 0;
    BotOutcome outcome = BotOutcome::Incomplete;
    BotState stage = BotState::Connecting; // 끝난 단계 (실패면 실패한 단계)
    std::string reason;                    // 실패 원인. 요약에서 같은 원인끼리 묶이므로 봇마다 다른 값(id 등)은 넣지 않는다
    std::chrono::milliseconds elapsed{0};  // 시작부터 결과까지
};

// 봇들이 보고한 결과를 모은다. Report는 어느 스레드에서 불러도 된다.
class BotResultCollector
{
public:
    void Report(BotResult result);

    // expected개가 모이거나 timeout이 지날 때까지 기다린다. 다 모였으면 true
    bool WaitFor(std::size_t expected, std::chrono::milliseconds timeout);

    std::vector<BotResult> Snapshot() const;

private:
    mutable std::mutex _lock;
    std::condition_variable _cv;
    std::vector<BotResult> _results;
};

// 실행 전체 요약. 실패는 "단계: 원인"별로 센다.
struct BotRunSummary
{
    int total = 0;
    int succeeded = 0;
    int failed = 0;
    int incomplete = 0;
    std::chrono::milliseconds avgSuccessElapsed{0};
    std::chrono::milliseconds maxSuccessElapsed{0};
    std::map<std::string, int> causes;

    static BotRunSummary From(const std::vector<BotResult>& results);

    bool AllSucceeded() const { return total > 0 && succeeded == total; }
    void Log(const ServerCore::ILoggerRef& logger) const;
};
} // namespace Bot
