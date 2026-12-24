#pragma once  // Ensure the file is included only once during compilation

#include "framework.h"
#include "Types.h"
#include "IocpEvent.h"
#include <vector>
#include <memory>
#include <limits>

namespace ServerCore
{
#pragma region forwardDeclarations
	class Session;
#pragma endregion

	class IocpObject : public std::enable_shared_from_this<IocpObject>
	{
	public:
		IocpObject() = default;
		virtual ~IocpObject() = default;

		IocpObject(const IocpObject&) = delete;
		IocpObject& operator=(const IocpObject&) = delete;

		IocpObject(IocpObject&&) = delete;
		IocpObject& operator=(IocpObject&&) = delete;

	public:
		virtual HANDLE GetHandle() = 0;
		virtual void Dispatch(IocpEvent* iocpEvent, DWORD numOfBytes, bool success, DWORD errorCode) = 0;
	};

	struct ShutdownPostResult
	{
		DWORD postedCount = 0;
		DWORD errorCode = ERROR_SUCCESS;

		bool IsSuccess() const noexcept
		{
			return errorCode == ERROR_SUCCESS;
		}
	};

	enum class DispatchResult : BYTE
	{
		Success,	// Completion 처리 완료
		Timeout,    // 대기 시간 초과
		Shutdown,   // Shutdown 패킷 수신
		Error       // IOCP 처리 오류
	};

	// 모든 Service 및 Worker 종료 이후 파괴할 것
	class IocpCore : public std::enable_shared_from_this<IocpCore>
	{
	public:
		explicit IocpCore(ILoggerRef logger = nullptr);
		~IocpCore();

#pragma region PreventCopyAndMove
		IocpCore(const IocpCore&) = delete;
		IocpCore& operator=(const IocpCore&) = delete;
		IocpCore(IocpCore&&) = delete;
		IocpCore& operator=(IocpCore&&) = delete;
#pragma endregion

	public:
		HANDLE GetHandle() const noexcept { return _handle; }
		bool IsValid() const noexcept { return _handle != nullptr && _handle != INVALID_HANDLE_VALUE; }

		bool Register(IocpObjectRef iocpObj);
		DispatchResult Dispatch(uint timeoutMs = INFINITE);
		ShutdownPostResult PostShutdownPackets(DWORD count);

	private:
		static constexpr ULONG_PTR SHUTDOWN_KEY = (std::numeric_limits<ULONG_PTR>::max)();

	protected:
		HANDLE _handle = nullptr;
		ILoggerRef _logger;
	};

}  // namespace ServerCore