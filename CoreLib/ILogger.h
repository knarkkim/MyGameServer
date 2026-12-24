#pragma once

#include "LogMessage.hpp"

#include <format>
#include <string>
#include <utility>
#include <source_location>

namespace ServerCore
{
    using std::string;
    using std::format_string;
    using std::source_location;

    class ILogger
    {
    public:
        virtual ~ILogger() = default;

        virtual bool IsEnabled(LogLevel level) const = 0;

        // Thread-safe 해야 함.
        // IOCP Worker Thread에서 장시간 block하지 않도록 구현할 것.
        virtual void Log(LogLevel level, string message, source_location location = source_location::current()) = 0;

        // Thread-safe contract.
        virtual void SetLevel(LogLevel level) = 0;
        virtual LogLevel GetLevel() const = 0;

        // Logger lifecycle.
        virtual void Flush() = 0;
        virtual void Shutdown() = 0;

        // Convenience API.
        void Trace(string message, source_location location = source_location::current()) noexcept
        {
            Log(LogLevel::Trace, std::move(message), location);
        }

        void Debug(string message, source_location location = source_location::current()) noexcept
        {
            Log(LogLevel::Debug, std::move(message), location);
        }

        void Info(string message, source_location location = source_location::current()) noexcept
        {
            Log(LogLevel::Info, std::move(message), location);
        }

        void Warn(string message, source_location location = source_location::current()) noexcept
        {
            Log(LogLevel::Warn, std::move(message), location);
        }

        void Error(string message, source_location location = source_location::current()) noexcept
        {
            Log(LogLevel::Error, std::move(message), location);
        }

        void Fatal(string message, source_location location = source_location::current()) noexcept
        {
            Log(LogLevel::Fatal, std::move(message), location);
        }

        // Formatted logging.
        // Disabled log level은 format 작업을 수행하지 않는다.
        template<typename... Args>
        void Logf(LogLevel level, source_location location, format_string<Args...> format, Args&&... args) noexcept
        {
            try
            {
                if (!IsEnabled(level))
                    return;

                Log(level, std::format(format, std::forward<Args>(args)...), location);
            }
            catch (...)
            {
                // TODO : Exception control while logging.
            }
        }

    private:
        void SafeLog(LogLevel level, string message, source_location location) noexcept
        {
            try
            {
                if (!IsEnabled(level))
                    return;

                Log(level, std::move(message), location);
            }
            catch (...)
            {
            }
        }
    };
}
