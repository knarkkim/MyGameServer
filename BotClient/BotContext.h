#pragma once

#include "BotConfig.h"
#include "BotEvent.h"
#include "BotResult.h"
#include "BotState.h"
#include "GlobalTimer.h"
#include "JobQueue.h"
#include "Types.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace Bot
{
// 모든 봇이 함께 쓰는 의존성 묶음. BotManager가 만들고, 봇보다 오래 산다.
// 새 공용 의존성(예: 플랫폼 HTTP 클라이언트)은 여기에 필드로 추가한다 -> 생성자 시그니처가 바뀌지 않는다.
struct BotEnvironment
{
    std::weak_ptr<Common::GlobalJobQueue> jobs;
    Common::GlobalTimer* timer = nullptr;
    std::shared_ptr<const BotConfig> config;
    std::shared_ptr<BotResultCollector> results;
    ServerCore::ILoggerRef logger;
};

// 봇 하나의 상태와 행동.
//
// JobQueue를 상속하므로 Post로 넣은 이벤트가 "한 번에 하나씩" 처리된다.
// -> 봇마다 상태가 독립적이고, 상태 변수에 lock이 없다.
// -> 네트워크 콜백 / 타이머 스레드는 이벤트만 넣고 바로 돌아간다.
//
// 응답을 기다리는 단계는 ChangeState(next, 기한)으로 들어간다. 기한 안에 다음 단계로 못 가면 Fail.
// 끝은 Complete(성공) 또는 Fail(실패) 중 하나로, 결과는 봇마다 정확히 한 번 BotResultCollector에 보고된다.
class BotContext : public Common::JobQueue
{
public:
    BotContext(const BotEnvironment& env, int botId);

    int GetId() const { return _botId; }

    // 아래는 어느 스레드에서 호출해도 된다.
    void Start(); // 접속 시작 직후 BotManager가 부른다 (접속 기한을 건다)
    void Post(BotEvent event);

    // BotManager가 다른 스레드에서 확인할 때 쓴다.
    bool IsDisconnected() const { return _disconnected.load(); }
    BotState GetPublishedState() const { return _publishedState.load(); }

private:
    // ---- 아래는 모두 이 BotContext의 Job 안에서만 실행된다 ----
    void OnStart();
    void Handle(BotEvent event);
    void OnEvent(const ConnectedEvent& event);
    void OnEvent(const DisconnectedEvent& event);
    void OnEvent(const StateTimeoutEvent& event);
    void OnEvent(const PongEvent& event);
    void OnEvent(const LogInResultEvent& event);
    void OnEvent(const EnterRoomResultEvent& event);
    void OnEvent(const PlayerEnteredEvent& event);
    void OnEvent(const PlayerLeftEvent& event);
    void OnEvent(const CountdownEvent& event);
    void OnEvent(const GameStartEvent& event);
    void OnEvent(const GameEndEvent& event);

    void SendPing();
    void SendLogIn();
    void SendEnterRoom();
    bool Send(ServerCore::SendBufferRef buffer);

    // 단계를 바꾸고 이전 기한을 취소한다. timeout을 주면 새 단계의 기한을 건다.
    void ChangeState(BotState next, std::optional<Seconds> timeout = std::nullopt);
    void ArmStateTimeout(Seconds timeout);
    void CancelStateTimeout();

    // 결과를 한 번 보고하고 연결을 닫는다. 이미 끝났으면 아무것도 하지 않는다.
    void Complete();
    void Fail(std::string reason);
    void Finish(BotOutcome outcome, std::string reason);

    const int _botId;
    const BotEnvironment _env;
    const BotConfig& _config;
    ServerCore::ILoggerRef _log;

    BotState _state = BotState::Connecting;
    std::uint64_t _stateSerial = 0; // 단계가 바뀔 때마다 증가. 지난 단계의 타이머를 걸러낸다
    Common::GlobalTimer::TimerId _stateTimerId = Common::GlobalTimer::INVALID_TIMER_ID;
    Clock::time_point _startedAt{};

    // Session은 풀에서 재사용되므로 weak_ptr + 연결 번호로 "이번 연결"에만 보낸다
    std::weak_ptr<ServerCore::Session> _session;
    std::uint64_t _connectionId = 0;

    // Ping
    std::uint64_t _nextRequestId = 1;
    std::uint64_t _pendingRequestId = 0;
    Clock::time_point _pingSentAt{};

    // 로그인 / 방 / 게임
    std::uint64_t _accountId = 0;
    std::uint64_t _playerId = 0;
    protocol::Team _team = protocol::TEAM_NONE;
    int _roomPlayerCount = 0;
    std::uint64_t _gameId = 0;

    bool _reported = false; // 결과를 보고했는지 (Complete / Fail은 한 번만)

    std::atomic<bool> _disconnected{false};
    std::atomic<BotState> _publishedState{BotState::Connecting};
};

using BotContextRef = std::shared_ptr<BotContext>;
} // namespace Bot
