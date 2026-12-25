#include "BotResult.h"

#include "CoreMacro.h"

#include <algorithm>
#include <format>

using namespace ServerCore;

namespace Bot
{
const char* ToString(BotOutcome outcome)
{
    switch (outcome)
    {
    case BotOutcome::Succeeded:  return "Succeeded";
    case BotOutcome::Failed:     return "Failed";
    case BotOutcome::Incomplete: return "Incomplete";
    default:                     return "Unknown";
    }
}

void BotResultCollector::Report(BotResult result)
{
    {
        std::lock_guard guard(_lock);
        _results.push_back(std::move(result));
    }
    _cv.notify_all();
}

bool BotResultCollector::WaitFor(std::size_t expected, std::chrono::milliseconds timeout)
{
    std::unique_lock guard(_lock);
    return _cv.wait_for(guard, timeout, [&] { return _results.size() >= expected; });
}

std::vector<BotResult> BotResultCollector::Snapshot() const
{
    std::lock_guard guard(_lock);
    return _results;
}

BotRunSummary BotRunSummary::From(const std::vector<BotResult>& results)
{
    BotRunSummary summary;
    summary.total = static_cast<int>(results.size());

    std::chrono::milliseconds successSum{0};
    for (const auto& result : results)
    {
        switch (result.outcome)
        {
        case BotOutcome::Succeeded:
            ++summary.succeeded;
            successSum += result.elapsed;
            summary.maxSuccessElapsed = (std::max)(summary.maxSuccessElapsed, result.elapsed);
            continue;
        case BotOutcome::Failed:
            ++summary.failed;
            break;
        case BotOutcome::Incomplete:
            ++summary.incomplete;
            break;
        }
        ++summary.causes[std::format("{} at {}: {}", ToString(result.outcome), ToString(result.stage), result.reason)];
    }

    if (summary.succeeded > 0)
        summary.avgSuccessElapsed = successSum / summary.succeeded;
    return summary;
}

void BotRunSummary::Log(const ILoggerRef& logger) const
{
    SERVER_LOG_INFOF(logger, "===== Bot run summary =====");
    SERVER_LOG_INFOF(logger, "total={}, succeeded={}, failed={}, incomplete={}", total, succeeded, failed, incomplete);
    if (succeeded > 0)
        SERVER_LOG_INFOF(logger, "success elapsed: avg={}ms, max={}ms", avgSuccessElapsed.count(), maxSuccessElapsed.count());

    for (const auto& [cause, count] : causes)
        SERVER_LOG_WARNF(logger, "  {} x{}", cause, count);
}
} // namespace Bot
