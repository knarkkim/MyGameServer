#pragma once

#include "IocpCore.h"
#include "ThreadManager.h"
#include "Types.h"

namespace Common
{
// 프로세스 단위 네트워크 실행 환경: Winsock 초기화 + IocpCore + IOCP 워커 스레드.
//
// 사용 순서:
//   Start() -> Core()로 Service 생성/시작 -> ... -> 모든 Service CloseService() -> Stop()
class IocpRuntime
{
public:
    IocpRuntime(ServerCore::ILoggerRef logger, int workerCount);
    ~IocpRuntime();

    IocpRuntime(const IocpRuntime&) = delete;
    IocpRuntime& operator=(const IocpRuntime&) = delete;

    bool Start();
    void Stop(); // 워커 종료 -> Winsock 정리. 여러 번 호출해도 안전하다.

    ServerCore::IocpCoreRef Core() const { return _core; }

private:
    void WorkerLoop();

    ServerCore::ILoggerRef _logger;
    const int _workerCount;

    ServerCore::IocpCoreRef _core;
    ServerCore::ThreadManager _threads;
    bool _socketInitialized = false;
};
} // namespace Common
