#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace Bot
{
using Seconds = std::chrono::seconds;

// 단계별 응답 기한. 그 단계에 들어간 뒤 기한 안에 다음 단계로 못 가면 그 봇은 실패로 끝난다.
struct BotTimeouts
{
    Seconds connect{5};
    Seconds login{5};
    Seconds enterRoom{5};
    Seconds waitGameStart{60}; // 방 입장 후 게임 시작까지. 서버의 시작 최소 인원보다 봇이 적으면 여기서 실패한다
    Seconds play{240};         // 게임 시작 후 종료까지. 서버 기본 경기 시간은 3분

    Seconds Total() const { return connect + login + enterRoom + waitGameStart + play; }
};

// 실행 설정. main에서 한 번 만들고, 실행 중에는 읽기만 한다.
// 옵션을 추가할 때: 여기에 필드를 추가하고 BotConfig.cpp의 옵션 표에 한 줄 등록한다.
struct BotConfig
{
    int botCount = 1;
    std::string host = "127.0.0.1";
    std::uint16_t port = 7777;
    int workerCount = 2;
    int jobWorkerCount = 1;              // Job 워커 스레드 수 (받은 패킷 처리, 봇 판단)
    std::uint64_t accountIdBase = 10000; // 봇 계정 = base + 봇 번호
    int spawnRate = 0;                   // 초당 접속을 시작하는 봇 수. 0이면 한꺼번에

    BotTimeouts timeouts;
    Seconds runTimeout{0}; // 전체 실행 기한. 0이면 단계 기한의 합 + 여유
    Seconds stopTimeout{2};

    Seconds EffectiveRunTimeout() const;
};

struct BotConfigParseResult
{
    std::optional<BotConfig> config; // 비어 있으면 실행하지 않는다
    std::string error;               // 비어 있지 않으면 잘못된 인자
};

// 사용법: BotClient [봇 수] [--옵션=값 ...]
// 모르는 옵션이나 잘못된 값은 무시하지 않고 오류로 돌려준다. --help면 config와 error가 모두 비어 있다.
BotConfigParseResult ParseBotConfig(int argc, char* argv[]);
std::string BotConfigUsage();
} // namespace Bot
