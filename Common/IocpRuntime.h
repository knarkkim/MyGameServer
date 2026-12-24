#pragma once

#include "GlobalJobQueue.h"
#include "GlobalTimer.h"
#include "IocpCore.h"
#include "ThreadManager.h"
#include "Types.h"

#include <chrono>

namespace Common
{
// 프로세스 단위 실행 환경: Winsock 초기화 + IocpCore + IOCP 워커 스레드 + 전역 타이머 + 전역 Job 큐.
//
// 사용 순서:
//   Start() -> Core()로 Service 생성/시작 -> ... -> 모든 Service CloseService() -> Stop()
class IocpRuntime
{
public:
    IocpRuntime(ServerCore::ILoggerRef logger, int workerCount, int jobWorkerCount = 1,
        GlobalJobQueue::Clock::duration jobTimeSlice = std::chrono::milliseconds(10));
    ~IocpRuntime();

    IocpRuntime(const IocpRuntime&) = delete;
    IocpRuntime& operator=(const IocpRuntime&) = delete;

    bool Start();
    void Stop(); // 타이머 종료 -> Job 워커 종료 -> IOCP 워커 종료 -> Winsock 정리. 여러 번 호출해도 안전하다.

    ServerCore::IocpCoreRef Core() const { return _core; }
    GlobalTimer& Timer() { return _timer; }
    // JobQueue 생성 시 넘긴다: std::make_shared<Room>(runtime.Jobs())
    GlobalJobQueueRef Jobs() const { return _jobs; }

private:
    void WorkerLoop();

    ServerCore::ILoggerRef _logger;
    const int _workerCount;

    ServerCore::IocpCoreRef _core;
    ServerCore::ThreadManager _threads;
    GlobalTimer _timer;
    GlobalJobQueueRef _jobs;
    bool _socketInitialized = false;
};
} // namespace Common
