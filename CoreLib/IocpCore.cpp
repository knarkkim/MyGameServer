#include "pch.h"

#include "IocpCore.h"
#include "ILogger.h"
#include "IocpEvent.h"
#include "ThreadContext.h"

#include <exception>
#include <limits>
#include <utility>

namespace ServerCore
{
    IocpCore::IocpCore(ILoggerRef logger)
        : _logger(std::move(logger))
    {
        _handle = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 0);
        if (!IsValid()) {
            const DWORD errorCode = GetLastError();

            SERVER_LOG_FATALF(_logger, "CreateIoCompletionPort failed. ErrorCode={}", errorCode);
            return;
        }

        SERVER_LOG_INFOF(_logger, "IOCP core Initialized.");
    }

    IocpCore::~IocpCore() {
        if (!IsValid())
            return;

        SERVER_LOG_INFOF(_logger, "IOCP core shutting down.");

        if (!CloseHandle(_handle)) {
            const DWORD errorCode = GetLastError();

			SERVER_LOG_FATALF(_logger, "CloseHandle failed. ErrorCode={}", errorCode);
            std::terminate();
        }

        _handle = nullptr;

        SERVER_LOG_INFOF(_logger, "IOCP core shutdown completed.");
    }

    ShutdownPostResult IocpCore::PostShutdownPackets(DWORD count)
    {
        if(count == 0) {
            SERVER_LOG_WARNF(_logger, "PostShutdownPackets called with count=0.");
            return ShutdownPostResult{ 0, ERROR_INVALID_PARAMETER };
		}

        if(!IsValid()) {
            SERVER_LOG_ERRORF(_logger, "PostShutdownPackets failed: IOCP handle is invalid.");
            return ShutdownPostResult{ 0, ERROR_INVALID_HANDLE };
		}

        for (DWORD i = 0; i < count; ++i)
        {
            if (!PostQueuedCompletionStatus(
                _handle,
                0,
                SHUTDOWN_KEY,
                nullptr))
            {
                const DWORD errorCode = GetLastError();

                SERVER_LOG_ERRORF(_logger, "PostQueuedCompletionStatus failed. PostedCount={}, RequestedCount={}, ErrorCode={}", i, count, errorCode);

                return {i, errorCode};
            }
        }

        SERVER_LOG_DEBUGF(_logger, "Shutdown packets posted. Count={}", count);

        return { count, ERROR_SUCCESS };
    }

    bool IocpCore::Register(IocpObjectRef iocpObject)
    {
        if (iocpObject == nullptr) {
            SERVER_LOG_WARNF(_logger, "IOCP Register failed: object is null.");
            return false;
        }

        if (!IsValid()) {
            SERVER_LOG_ERRORF(_logger, "IOCP Register failed: IOCP handle is invalid.");
            return false;
        }

        const auto handle = iocpObject->GetHandle();

        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            SERVER_LOG_WARNF(_logger, "IOCP Register failed: object handle is invalid.");
            return false;
        }

        HANDLE result = CreateIoCompletionPort(handle, _handle, /*key*/0, 0);

        if (result == nullptr)
        {
            const DWORD errorCode = GetLastError();

            SERVER_LOG_ERRORF(_logger, "CreateIoCompletionPort association failed. ErrorCode={}", errorCode);

            return false;
        }

        SERVER_LOG_TRACEF(_logger, "IOCP object registered. Handle={}", reinterpret_cast<UINT_PTR>(handle));

        return true;
    }

    DispatchResult IocpCore::Dispatch(uint timeoutMs)
    {
        ThreadContext::IocpDispatchScope dispatchScope;
        if (!IsValid()) {
            SERVER_LOG_ERRORF(_logger, "IOCP Dispatch failed: IOCP handle is invalid.");

            return DispatchResult::Error;
        }

        DWORD numOfBytes = 0;
        ULONG_PTR key = 0;
        OVERLAPPED* overlapped = nullptr;

		auto result = GetQueuedCompletionStatus(_handle, &numOfBytes, &key, &overlapped, timeoutMs);

        const bool success = result != FALSE;

        const DWORD errorCode = success ? ERROR_SUCCESS : ::GetLastError();

        if(overlapped == nullptr) {
            // Shutdown Packet.
            if (success) {
                if (key == SHUTDOWN_KEY) {
                    SERVER_LOG_DEBUGF(_logger, "IOCP shutdown packet received.");

                    return DispatchResult::Shutdown;
                }

                SERVER_LOG_ERRORF(_logger, "Unexpected IOCP packet received. CompletionKey={}", key);

                return DispatchResult::Error;
            }

            if (errorCode == WAIT_TIMEOUT) {
                return DispatchResult::Timeout;
            }

            SERVER_LOG_ERRORF(_logger, "GetQueuedCompletionStatus failed. ErrorCode={}", errorCode);

            return DispatchResult::Error;
		}

        IocpEvent* iocpEvent = static_cast<IocpEvent*>(overlapped);
        // Return까지 객체의 수명을 유지한다.
        IocpObjectRef iocpObj = iocpEvent->GetOwner(); // Session or Listener

        if(iocpObj == nullptr) {
            SERVER_LOG_FATALF(_logger, "IOCP completion has no owner. BytesTransferred={}, Success={}, ErrorCode={}", numOfBytes, result, errorCode);
            
			std::terminate();
		}

        const auto eventType = iocpEvent->GetEventTypeString();

        const UINT64 generation = iocpEvent->GetGeneration();

        if (numOfBytes > static_cast<DWORD>((std::numeric_limits<int>::max)()))
        {
            SERVER_LOG_FATALF(_logger, "IOCP completion size exceeds supported range. EventType={}, Generation={}, BytesTransferred={}", eventType, generation, numOfBytes);

            std::terminate();
        }

        if (!success) {
            SERVER_LOG_DEBUGF(_logger, "I/O completion failed. EventType={}, generation={}, BytesTransferred={}, ErrorCode={}", iocpEvent->GetEventTypeString(), generation, numOfBytes, errorCode);
        }

        try
        {
		    iocpObj->Dispatch(iocpEvent, numOfBytes, success, errorCode);
        }
        catch (const std::exception& e)
        {
            SERVER_LOG_FATALF(_logger, "Unhandled IOCP dispatch exception. EventType={}, Generation={}, Exception={}", eventType, generation, e.what());

            std::terminate();
        }
        catch (...)
        {
            SERVER_LOG_FATALF(_logger, "Unknown IOCP dispatch exception. EventType={}, Generation={}", eventType, generation);

            std::terminate();
        }
        
        return DispatchResult::Success;
    }
}  // namespace ServerCore