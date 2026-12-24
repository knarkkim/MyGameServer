#pragma once
#include "ILogger.h"

#include <atomic>
#include <mutex>
#include <vector>
#include <iostream>
#include <source_location>

namespace CoreTests {
    class TestLogger final : public ServerCore::ILogger
    {
        using Level = ServerCore::LogLevel;

    public:
        bool IsEnabled(Level level) const override
        {
            return level >= level_.load() && level != Level::Off;
        }

        void Log(Level level, std::string message, std::source_location location) override
        {
            if (!IsEnabled(level))
                return;

            std::lock_guard lock(mutex_);

            std::cerr
                << "[" << static_cast<int>(level) << "] "
                << message
                << " | "
                << location.function_name()
                << ":"
                << location.line()
                << std::endl;

            messages_.emplace_back(level, std::move(message), location);
        }

        Level GetLevel() const override { return level_.load(); }
        void SetLevel(Level level) override { level_.store(level); }

        void Flush() override {}
        void Shutdown() override { SetLevel(Level::Off); }
        auto Snapshot() const
        {
            std::lock_guard lock(mutex_);
            return messages_;
        }

    private:
        std::atomic<Level> level_{Level::Trace};
        mutable std::mutex mutex_;
        std::vector<ServerCore::LogMessage> messages_;
    };
}
