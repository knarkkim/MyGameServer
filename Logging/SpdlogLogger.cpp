#include "SpdlogLogger.h"

#include <spdlog/async.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

namespace Logging
{
namespace
{
using ServerCore::LogLevel;

spdlog::level::level_enum ToSpdlog(LogLevel level)
{
    switch (level)
    {
    case LogLevel::Trace: return spdlog::level::trace;
    case LogLevel::Debug: return spdlog::level::debug;
    case LogLevel::Info:  return spdlog::level::info;
    case LogLevel::Warn:  return spdlog::level::warn;
    case LogLevel::Error: return spdlog::level::err;
    case LogLevel::Fatal: return spdlog::level::critical;
    default:              return spdlog::level::off;
    }
}

LogLevel FromSpdlog(spdlog::level::level_enum level)
{
    switch (level)
    {
    case spdlog::level::trace:    return LogLevel::Trace;
    case spdlog::level::debug:    return LogLevel::Debug;
    case spdlog::level::info:     return LogLevel::Info;
    case spdlog::level::warn:     return LogLevel::Warn;
    case spdlog::level::err:      return LogLevel::Error;
    case spdlog::level::critical: return LogLevel::Fatal;
    default:                      return LogLevel::Off;
    }
}
} // namespace

SpdlogLogger::SpdlogLogger(const std::string& name)
{
    // 비동기 로거가 쓰는 전역 큐(8192개)와 백엔드 스레드(1개). 프로세스에서 한 번만 만든다.
    if (!spdlog::thread_pool())
        spdlog::init_thread_pool(8192, 1);

    // block: 큐가 가득 차면 호출 스레드가 기다린다(로그 유실 없음).
    // 프로파일링 단계에서 overrun_oldest(오래된 로그 버림)와 비교해 볼 것.
    _logger = std::make_shared<spdlog::async_logger>(
        name, std::make_shared<spdlog::sinks::stdout_color_sink_mt>(), spdlog::thread_pool(),
        spdlog::async_overflow_policy::block);

    _logger->set_pattern("[%H:%M:%S.%e] [%^%l%$] [%n] [t%t] %v (%s:%#)");
    _logger->set_level(spdlog::level::info);
}

SpdlogLogger::~SpdlogLogger()
{
    Flush();
}

bool SpdlogLogger::IsEnabled(LogLevel level) const
{
    return level != LogLevel::Off && _logger->should_log(ToSpdlog(level));
}

void SpdlogLogger::Log(LogLevel level, std::string message, std::source_location location)
{
    const spdlog::source_loc loc{location.file_name(), static_cast<int>(location.line()), location.function_name()};
    _logger->log(loc, ToSpdlog(level), message);
}

void SpdlogLogger::SetLevel(LogLevel level)
{
    _logger->set_level(ToSpdlog(level));
}

LogLevel SpdlogLogger::GetLevel() const
{
    return FromSpdlog(_logger->level());
}

void SpdlogLogger::Flush()
{
    _logger->flush();
}

void SpdlogLogger::Shutdown()
{
    Flush();
    _logger->set_level(spdlog::level::off);
}
} // namespace Logging
