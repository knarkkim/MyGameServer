#pragma once

#include "BotConfig.h"
#include "BotFlow.h"
#include "BotModule.h"
#include "BotResult.h"
#include "BotState.h"
#include "GameConnection.h"
#include "GlobalTimer.h"
#include "JobQueue.h"
#include "LatestPacketSlots.h"
#include "Types.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <vector>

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

// 봇 하나. 기능 모듈들과 연결, 흐름, 진행 단계, 결과 보고를 가진 호스트.
// 기능별 패킷 처리와 상태는 각 BotModule에, 순서는 BotFlow에 있다.
//
// JobQueue를 상속하므로 모든 처리가 "한 번에 하나씩" 실행된다.
// -> 봇마다 상태가 독립적이고, 상태 변수에 lock이 없다.
// -> 네트워크 콜백 / 타이머 스레드는 Job만 넣고 바로 돌아간다.
//
// 응답을 기다리는 단계는 ChangeState(next, 기한)으로 들어간다. 기한 안에 다음 단계로 못 가면 Fail.
// 끝은 Complete(성공) 또는 Fail(실패) 중 하나로, 결과는 봇마다 정확히 한 번 BotResultCollector에 보고된다.
class BotContext : public Common::JobQueue
{
public:
    BotContext(const BotEnvironment& env, int botId);
    ~BotContext() override;

    // ---- 어느 스레드에서 호출해도 된다 ----
    int GetId() const { return _botId; }
    void Start(); // 접속 시작 직후 BotManager가 부른다 (접속 기한을 건다)
    void PostConnected(ServerCore::SessionRef session, std::uint64_t connectionId);
    void PostDisconnected(std::uint64_t connectionId);

    // connectionId 연결로 받은 패킷을 TModule이 처리하도록 Job으로 넣는다. 지난 연결의 패킷이면 버린다.
    template <typename TModule, typename Func>
    void PostToModule(std::uint64_t connectionId, Func&& func);

    // 최신 하나만 의미 있는 패킷용 (LatestPacketSlots). key 종류의 칸에 payload를 덮어쓰고,
    // 처리 Job이 대기 중이 아니면 하나 넣는다. Job은 실행 시점의 최신 payload로 func(bot, module, payload)를 부른다.
    template <typename TModule, typename Func>
    void PostLatestToModule(int key, std::uint64_t connectionId, const char* payload, int size, Func&& func);

    bool IsDisconnected() const { return _disconnected.load(); }
    BotState GetPublishedState() const { return _publishedState.load(); }

    // ---- 아래는 이 봇의 Job 안에서만 (모듈, BotFlow에서) 호출한다 ----
    const BotConfig& Config() const { return _config; }
    const ServerCore::ILoggerRef& Log() const { return _log; }
    GameConnection& Connection() { return _connection; }
    BotFlow& Flow() { return _flow; }
    Common::GlobalTimer& Timer() { return *_env.timer; } // 모듈의 주기 행동용. 콜백에서는 Job만 넣는다

    template <typename TModule>
    TModule& Get();

    BotState GetState() const { return _state; }
    // 단계를 바꾸고 이전 기한을 취소한다. timeout을 주면 새 단계의 기한을 건다.
    void ChangeState(BotState next, std::optional<Seconds> timeout = std::nullopt);

    // 결과를 한 번 보고하고 연결을 닫는다. 이미 끝났으면 아무것도 하지 않는다.
    void Complete();
    void Fail(std::string reason);

private:
    void OnStart();
    void OnConnected(ServerCore::SessionRef session, std::uint64_t connectionId);
    void OnDisconnected(std::uint64_t connectionId);
    void OnStateTimeout(std::uint64_t stateSerial);

    void ArmStateTimeout(Seconds timeout);
    void CancelStateTimeout();
    void Finish(BotOutcome outcome, std::string reason);

    std::shared_ptr<BotContext> SharedThis() { return std::static_pointer_cast<BotContext>(shared_from_this()); }

    const int _botId;
    const BotEnvironment _env;
    const BotConfig& _config;
    ServerCore::ILoggerRef _log;

    GameConnection _connection;
    BotFlow _flow;
    std::vector<std::unique_ptr<BotModule>> _modules;
    std::unordered_map<std::type_index, BotModule*> _moduleByType;

    BotState _state = BotState::Connecting;
    std::uint64_t _stateSerial = 0; // 단계가 바뀔 때마다 증가. 지난 단계의 타이머를 걸러낸다
    Common::GlobalTimer::TimerId _stateTimerId = Common::GlobalTimer::INVALID_TIMER_ID;
    Clock::time_point _startedAt{};
    bool _reported = false; // 결과를 보고했는지 (Complete / Fail은 한 번만)

    LatestPacketSlots _latestPackets; // IOCP 워커가 쓰고 Job이 가져간다 (내부에 lock)

    std::atomic<bool> _disconnected{false};
    std::atomic<BotState> _publishedState{BotState::Connecting};
};

using BotContextRef = std::shared_ptr<BotContext>;

template <typename TModule, typename Func>
void BotContext::PostToModule(std::uint64_t connectionId, Func&& func)
{
    DoAsync([self = SharedThis(), connectionId, func = std::forward<Func>(func)]() mutable {
        // 지난 연결의 패킷이거나, 이미 끝난 봇이면 처리하지 않는다
        if (!self->_connection.IsCurrent(connectionId) || self->_reported)
            return;
        func(self->Get<TModule>());
    });
}

template <typename TModule, typename Func>
void BotContext::PostLatestToModule(int key, std::uint64_t connectionId, const char* payload, int size, Func&& func)
{
    if (!_latestPackets.Store(key, connectionId, payload, size))
        return; // 처리 Job이 이미 대기 중이다. 그 Job이 방금 덮어쓴 패킷을 가져간다

    DoAsync([self = SharedThis(), key, func = std::forward<Func>(func)]() mutable {
        std::uint64_t latestConnectionId = 0;
        std::string latest;
        if (!self->_latestPackets.Take(key, latestConnectionId, latest))
            return;
        // 지난 연결의 패킷이거나, 이미 끝난 봇이면 처리하지 않는다
        if (!self->_connection.IsCurrent(latestConnectionId) || self->_reported)
            return;
        func(*self, self->Get<TModule>(), std::string_view(latest));
    });
}

template <typename TModule>
TModule& BotContext::Get()
{
    // 모듈은 생성자에서 전부 만들어지므로 없으면 BotModules.cpp 등록 누락이다.
    // 표(_moduleByType)는 생성 뒤 바뀌지 않으므로 찾기 자체는 어느 스레드에서 해도 된다
    // (패킷 필터처럼 Job 밖에서 부를 때는 모듈의 atomic 값만 읽는다)
    return *static_cast<TModule*>(_moduleByType.at(std::type_index(typeid(TModule))));
}
} // namespace Bot
