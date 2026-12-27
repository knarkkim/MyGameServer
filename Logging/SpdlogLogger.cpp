#include "SpdlogLogger.h"

#include <spdlog/async.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <process.h> // _getpid

#include <chrono>
#include <ctime>
#include <exception>
#include <filesystem>
#include <format>
#include <vector>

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

constexpr const char* PATTERN = "[%H:%M:%S.%e] [%^%l%$] [%n] [t%t] %v (%s:%#)";

// <dir>/<name>_<YYYYMMDD_HHMMSS>_<pid>.log : 실행마다 새 파일, 같은 이름의 여러 프로세스(봇 여러 개)도 겹치지 않는다
std::filesystem::path MakeLogFilePath(const std::string& directory, const std::string& name)
{
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
    localtime_s(&local, &now);

    char stamp[32]{};
    std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local);

    return std::filesystem::path(directory) / std::format("{}_{}_{}.log", name, stamp, _getpid());
}
} // namespace

SpdlogLogger::SpdlogLogger(const std::string& name, const SpdlogLoggerOptions& options)
{
    // 비동기 로거가 쓰는 전역 큐(8192개)와 백엔드 스레드(1개). 프로세스에서 한 번만 만든다.
    if (!spdlog::thread_pool())
        spdlog::init_thread_pool(8192, 1);

    std::vector<spdlog::sink_ptr> sinks;

    auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console->set_level(ToSpdlog(options.consoleLevel));
    sinks.push_back(console);

    std::string fileError;
    if (options.fileEnabled)
    {
        try
        {
            const auto path = MakeLogFilePath(options.fileDirectory, name);
            std::filesystem::create_directories(path.parent_path());

            auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                path.string(), options.maxFileSizeBytes, options.maxFiles);
            file->set_level(ToSpdlog(options.fileLevel));
            sinks.push_back(file);

            std::error_code ec;
            _filePath = std::filesystem::absolute(path, ec).string();
        }
        catch (const std::exception& e)
        {
            fileError = e.what(); // 로거를 만든 뒤에 경고로 남긴다
        }
    }

    // block: 큐가 가득 차면 호출 스레드가 기다린다(로그 유실 없음).
    // 프로파일링 단계에서 overrun_oldest(오래된 로그 버림)와 비교해 볼 것.
    _logger = std::make_shared<spdlog::async_logger>(
        name, sinks.begin(), sinks.end(), spdlog::thread_pool(), spdlog::async_overflow_policy::block);

    _logger->set_pattern(PATTERN); // 파일 sink에서는 색 표시(%^ %$)가 무시된다

    // 로거 레벨 = 두 sink 중 더 낮은 쪽 (그보다 낮은 로그는 큐에 넣지도 않는다)
    const auto consoleLevel = ToSpdlog(options.consoleLevel);
    const auto fileLevel = _filePath.empty() ? spdlog::level::off : ToSpdlog(options.fileLevel);
    _logger->set_level((std::min)(consoleLevel, fileLevel));

    // Warn 이상은 즉시, 나머지는 1초마다 디스크로 (flush_every는 등록된 로거에만 적용된다)
    _logger->flush_on(spdlog::level::warn);
    if (!spdlog::get(name))
        spdlog::register_logger(_logger);
    spdlog::flush_every(std::chrono::seconds(1));

    const spdlog::source_loc here{__FILE__, __LINE__, SPDLOG_FUNCTION};
    if (!_filePath.empty())
        _logger->log(here, spdlog::level::info, "Log file: {}", _filePath);
    else if (!fileError.empty())
        _logger->log(here, spdlog::level::warn, "Log file disabled: {}", fileError);
}

SpdlogLogger::~SpdlogLogger()
{
    Flush();
    if (spdlog::get(_logger->name()) == _logger)
        spdlog::drop(_logger->name()); // 레지스트리가 로거를 붙잡지 않게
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
