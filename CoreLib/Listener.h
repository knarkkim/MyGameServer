// =============================================================================
// Listener / AcceptEvent lifetime 규칙
//
// 1. Listener가 _acceptEvents의 소유자다.
// 2. AcceptEvent는 Listener가 소멸하기 전까지 살아있다.
// 3. Pending AcceptEx가 존재하는 동안 AcceptEvent를 삭제하지 않는다.
// 4. AcceptEvent는 하나의 AcceptEx만 담당한다.
// 5. AcceptEx completion 이후에만 같은 AcceptEvent를 재사용한다.
// 6. RegisterAccept()는 AcceptEx 하나를 등록하고 반환한다.
//    ㄴ 실패 시 재귀적으로 RegisterAccept()를 호출하지 않는다.
// =============================================================================

#pragma once
#include "IocpCore.h"
#include "Types.h"
#include "NetAddress.h"
#include "ILogger.h"
#include <windows.h>
#include <algorithm>

namespace ServerCore
{
	using std::vector;
	using std::atomic;
	using std::mutex;
	using std::shared_ptr;
	using std::thread;
	using std::condition_variable;
	using std::chrono::steady_clock;

	#pragma region forwardDeclarations
	class ServerService;
	struct AcceptEvent;
	#pragma endregion

	enum class AcceptRegisterResult
	{
		Registered,  // AcceptEx 등록 성공
		Retry,       // 일시적인 실패, 재시도 가능
		Stopped,     // Listener 종료 중
		Fatal        // 재시도로 회복할 수 없는 오류
	};

	struct AcceptRegisterReturn
	{
		AcceptRegisterResult result = AcceptRegisterResult::Fatal;
		int errorCode = 0;
	};

	class Listener : public IocpObject
	{
		static constexpr auto AcceptRetryDelay = std::chrono::milliseconds(100);

		struct AcceptRetryEntry{
			AcceptEvent* event = nullptr;
			steady_clock::time_point retryAt{};
		};

	public:
		explicit Listener(ILoggerRef logger = nullptr);
		~Listener();

	public:
		/* 외부에서 사용 */
		bool IsAcceptFaulted();
		int	GetLastAcceptError();
		bool StartAccept(ServerServiceRef service);
		// IOCP Woker Thread에서 호출하면 안 됨.
		void Stop();

	private:
		bool TryAcquireListenSocket(SOCKET& outSocket);
		void ReleaseListenSocket();

		void CompleteAccept();
		void CompleteAcceptActivation();
		void WaitForPendingAcceptsToDrain();

		void HandleAcceptException(AcceptEvent* acceptEvent) noexcept;
		void HandleError(int errorCode);

	private:
		// AcceptEx 재등록 실패 복구
		void RetryAcceptWorker();
		void ScheduleAcceptRetry(AcceptEvent* acceptEvent);

	public:
		/* 인터페이스 구현 */
		virtual HANDLE GetHandle() override;
		virtual void Dispatch(IocpEvent* iocpEvent, DWORD numOfBytes, bool success, DWORD errorCode) override;

	protected:
		/* 수신 관련 */
		AcceptRegisterReturn RegisterAccept(AcceptEvent* acceptEvent);
		AcceptRegisterResult ClassifyAcceptRegisterError(int errorCode) const;
		bool ProcessAccept(AcceptEvent* acceptEvent, bool success, DWORD errCode);

	protected:
		mutable mutex _lock;
		std::condition_variable _acceptDrained;
		
		// ---- lock 안에서만 사용
		// StartAccept() 진행중인지 여부
		bool _starting = false;
		// Listener가 종료 중임을 나타냄. true면 새로운 Accept등록과 새 연결 활성화를 차단할 것.
		bool _isStopping = false;

		uint32_t _registeringAcceptCounts = 0;
		// pending / processing 상태의 AcceptEx 개수.
		uint32_t _pendingAcceptCounts = 0;
		uint32_t _activatingAcceptCounts = 0;
		// 등록중인 모든 소켓과 pending Event들까지 모두 종료됨.
		bool _stopCompleted = false;
		//> ----

		// Accept 재시도
		condition_variable _retryCondition;
		vector<AcceptRetryEntry> _retryAcceptEvents;
		thread _retryThread;
		bool _acceptFaulted = false;
		int _lastAcceptError = 0;

		bool _retryWorkerStopping = false;
		//>

		SOCKET _listenSocket = INVALID_SOCKET;
		vector<AcceptEvent*> _acceptEvents;
		ServerServiceRef _service;

	private:
		ILoggerRef _logger;
	};
}