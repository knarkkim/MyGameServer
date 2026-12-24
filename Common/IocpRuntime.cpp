#include "IocpRuntime.h"

#include "CoreMacro.h"
#include "SocketUtils.h"

#include <memory>

using namespace ServerCore;

namespace Common
{
IocpRuntime::IocpRuntime(ILoggerRef logger, int workerCount, int jobWorkerCount,
    GlobalJobQueue::Clock::duration jobTimeSlice)
    : _logger(logger), _workerCount(workerCount), _threads(logger), _timer(logger),
      _jobs(std::make_shared<GlobalJobQueue>(logger, jobWorkerCount, jobTimeSlice))
{
}

IocpRuntime::~IocpRuntime()
{
    Stop();
}

bool IocpRuntime::Start()
{
    if (!SocketUtils::Init())
    {
        SERVER_LOG_FATALF(_logger, "SocketUtils::Init failed");
        return false;
    }
    _socketInitialized = true;

    _core = std::make_shared<IocpCore>(_logger);
    if (!_core->IsValid())
    {
        SERVER_LOG_FATALF(_logger, "IocpCore creation failed");
        Stop();
        return false;
    }

    // Service를 Start하기 전에 워커가 떠 있어야 Accept/Connect 완료를 처리할 수 있다.
    for (int i = 0; i < _workerCount; ++i)
        _threads.Launch(ThreadRole::IocpWorker, [this] { WorkerLoop(); });

    if (!_jobs->Start())
    {
        SERVER_LOG_FATALF(_logger, "GlobalJobQueue start failed");
        Stop();
        return false;
    }

    // Global Timer
    if (!_timer.Start())
    {
        SERVER_LOG_FATALF(_logger, "GlobalTimer start failed");
        Stop();
        return false;
    }

    SERVER_LOG_INFOF(_logger, "IocpRuntime started. workers={}", _workerCount);
    return true;
}

void IocpRuntime::Stop()
{
    // 타이머 콜백이 Service나 Session을 건드릴 수 있으니 가장 먼저 멈춘다.
    _timer.Stop();

    // Job이 Session::Send 등을 호출할 수 있으니 IOCP 워커보다 먼저 멈춘다.
    _jobs->Stop();

    if (_core && _threads.GetThreadCount() > 0)
    {
        _core->PostShutdownPackets(static_cast<DWORD>(_threads.GetThreadCount()));
        _threads.JoinAll();
    }

    // IocpCore는 이를 참조하는 Service가 모두 사라질 때 파괴된다.
    _core.reset();

    if (_socketInitialized)
    {
        SocketUtils::Clear();
        _socketInitialized = false;
    }
}

void IocpRuntime::WorkerLoop()
{
    for (;;)
    {
        const DispatchResult result = _core->Dispatch(INFINITE);
        if (result == DispatchResult::Shutdown)
            return;
        if (result == DispatchResult::Error)
        {
            SERVER_LOG_ERRORF(_logger, "IOCP dispatch error");
            return;
        }
    }
}
} // namespace Common
