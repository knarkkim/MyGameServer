#pragma once
#include <string>
#include <utility>
#include <source_location>
#include <chrono>
#include <thread>

namespace ServerCore
{
    enum class LogLevel
    {
        Trace,
        Debug,
        Info,
        Warn,
        Error,
        Fatal,
        Off
    };

    struct LogMessage
    {
        LogLevel _level = LogLevel::Debug;
        std::string _message;
        std::source_location _location = std::source_location::current();
        std::chrono::system_clock::time_point _timestamp = std::chrono::system_clock::now();
        std::thread::id _threadId = std::this_thread::get_id();

        LogMessage() = default;

        LogMessage(LogLevel level, std::string message, std::source_location location = std::source_location::current())
            : _level(level), _message(std::move(message)), _location(location)
        {
        }
    };

    constexpr const char* LogLevelToString(LogLevel level) noexcept
    {
        switch (level)
        {
        case LogLevel::Trace:   return "Trace";
        case LogLevel::Debug:   return "Debug";
        case LogLevel::Info:    return "Info";
        case LogLevel::Warn:    return "Warn";
        case LogLevel::Error:   return "Error";
        case LogLevel::Fatal:   return "Fatal";
        default:                return "Unknown";
        }
    }
}