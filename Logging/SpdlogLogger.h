#pragma once

#include "ILogger.h"

#include <memory>
#include <string>

namespace spdlog
{
class logger;
}

namespace Logging
{
// CoreLib의 ILogger를 spdlog 비동기 로거로 구현한 어댑터.
// 포맷팅과 콘솔 출력은 spdlog 백엔드 스레드에서 처리되어 IOCP 워커를 오래 붙잡지 않는다.
class SpdlogLogger final : public ServerCore::ILogger
{
public:
    explicit SpdlogLogger(const std::string& name);
    ~SpdlogLogger() override;

    bool IsEnabled(ServerCore::LogLevel level) const override;
    void Log(ServerCore::LogLevel level, std::string message, std::source_location location) override;

    void SetLevel(ServerCore::LogLevel level) override;
    ServerCore::LogLevel GetLevel() const override;

    void Flush() override;
    void Shutdown() override;

private:
    std::shared_ptr<spdlog::logger> _logger;
};
} // namespace Logging
