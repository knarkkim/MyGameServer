#pragma once

#include "ILogger.h"

#include <cstddef>
#include <memory>
#include <string>

namespace spdlog
{
class logger;
}

namespace Logging
{
// 출력 대상(sink)별 설정. 기본값은 콘솔 + 파일 모두 Info 이상.
struct SpdlogLoggerOptions
{
    ServerCore::LogLevel consoleLevel = ServerCore::LogLevel::Info;

    // 파일: <fileDirectory>/<이름>_<시작시각>_<pid>.log, 크기가 넘으면 .1.log, .2.log ... 로 순환
    bool fileEnabled = true;
    std::string fileDirectory = "logs"; // 실행 위치 기준
    ServerCore::LogLevel fileLevel = ServerCore::LogLevel::Info;
    std::size_t maxFileSizeBytes = 50 * 1024 * 1024; // 파일 하나 50MB
    std::size_t maxFiles = 5;                        // 순환 보관 개수 (현재 파일 + 이전 4개)
};

// CoreLib의 ILogger를 spdlog 비동기 로거로 구현한 어댑터.
// 포맷팅과 출력(콘솔, 파일)은 spdlog 백엔드 스레드에서 처리되어 IOCP 워커를 오래 붙잡지 않는다.
//
// - 레벨은 두 단계다: 로거 레벨(SetLevel, 전체 문턱) -> sink 레벨(콘솔 / 파일 각각).
//   예: 대량 테스트에서는 consoleLevel = Warn, fileLevel = Info로 콘솔 출력 비용을 줄인다.
// - 파일은 1초마다, 그리고 Warn 이상은 즉시 flush한다 (서버가 죽어도 직전 로그가 남게).
// - 파일을 만들지 못하면(권한, 경로) 콘솔만으로 동작하고 경고를 남긴다.
class SpdlogLogger final : public ServerCore::ILogger
{
public:
    explicit SpdlogLogger(const std::string& name, const SpdlogLoggerOptions& options = {});
    ~SpdlogLogger() override;

    bool IsEnabled(ServerCore::LogLevel level) const override;
    void Log(ServerCore::LogLevel level, std::string message, std::source_location location) override;

    void SetLevel(ServerCore::LogLevel level) override;
    ServerCore::LogLevel GetLevel() const override;

    void Flush() override;
    void Shutdown() override;

    // 실제로 쓰고 있는 로그 파일 경로 (파일 출력이 꺼졌거나 실패했으면 빈 문자열)
    const std::string& FilePath() const { return _filePath; }

private:
    std::shared_ptr<spdlog::logger> _logger;
    std::string _filePath;
};
} // namespace Logging
