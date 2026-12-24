#include "pch.h"

#include "ThreadContext.h"
#include "Listener.h"
#include "SocketUtils.h"
#include "IocpEvent.h"
#include "Session.h"
#include "Service.h"
#include "ScopeGuard.hpp"

namespace ServerCore
{
	using std::make_shared;
	using std::make_unique;
	using std::unique_lock;
	using std::lock_guard;

	Listener::Listener(ILoggerRef logger)
		:_logger(std::move(logger))
	{
	}

	Listener::~Listener()
	{
		// Stop() 및 WaitForPendingAcceptsToDrain()이 선행되어야 한다.
		ASSERT(_starting == false);
		ASSERT(_isStopping);
		ASSERT(_stopCompleted);

		ASSERT(_registeringAcceptCounts == 0);
		ASSERT(_pendingAcceptCounts == 0);
		ASSERT(_activatingAcceptCounts == 0);

		ASSERT(_listenSocket == INVALID_SOCKET);
		ASSERT(_service == nullptr);

		ASSERT(!_retryThread.joinable());
		ASSERT(_retryAcceptEvents.empty());

		for (AcceptEvent* event : _acceptEvents) {
			ASSERT(event->GetSession() == nullptr);
			ASSERT(event->GetOwner() == nullptr);

			delete event;
		}

		_acceptEvents.clear();
	}

	bool Listener::IsAcceptFaulted()
	{
		lock_guard<mutex> guard(_lock);
		return _acceptFaulted;
	}

	int Listener::GetLastAcceptError()
	{
		lock_guard<mutex> guard(_lock);
		return _lastAcceptError;
	}

	// 내부에서 WaitForPendingAcceptsToDrain()를 호출하므로 Iocp Worker Thread에서 호출하면 안됨.
	void Listener::Stop()
	{
		if(ThreadContext::IsIocpWorker() || ThreadContext::IsInIocpDispatch()) {
			SERVER_LOG_FATALF(_logger, "Blocking network shutdown invoked from an IOCP worker or dispatch.");
			std::terminate();
		}


		SOCKET listenSocket = INVALID_SOCKET;
		{
			unique_lock<mutex> guard(_lock);

			if (_isStopping) {
				_acceptDrained.wait(guard, [this]()
				{
					return _stopCompleted;
				});

				return;
			}

			_isStopping = true;

			// Retry Worker의 신규 등록을 중단한다.
			_retryWorkerStopping = true;

			// 아직 등록되지 않은 AcceptEvent는 재시도하지 않는다.
			_retryAcceptEvents.clear();

			_acceptDrained.notify_all();
		}

		_retryCondition.notify_all();

		{
			unique_lock<mutex> guard(_lock);

			// StartAccept() 및 진행 중인 Listen Socket 사용이 끝날 때까지 대기.
			_acceptDrained.wait(
				guard,
				[this]()
				{
					return !_starting &&
						_registeringAcceptCounts == 0 &&
						_activatingAcceptCounts == 0;
				});
		}

		// Retry Worker가 RegisterAccept()에서 완전히 빠져나올 때까지 대기.
		if (_retryThread.joinable())
		{
			_retryThread.join();
		}

		{
			lock_guard<mutex> guard(_lock);

			listenSocket = _listenSocket;
			_listenSocket = INVALID_SOCKET;
		}

		if (!SocketUtils::CloseSocket(listenSocket))
		{
			const int errorCode = WSAGetLastError();
			SERVER_LOG_FATALF(_logger, "Failed to close listen socket. Socket={}, ErrorCode={}", listenSocket, errorCode);

			std::terminate();
		}

		// 이미 등록된 AcceptEx의 완료 패킷을 모두 처리한다.
		WaitForPendingAcceptsToDrain();

		{
			lock_guard<mutex> guard(_lock);

			_stopCompleted = true;
		}
		_acceptDrained.notify_all();
	}

	bool Listener::TryAcquireListenSocket(SOCKET& outSocket)
	{
		lock_guard<mutex> guard(_lock);

		if (_isStopping)
			return false;

		if (!_service)
			return false;

		if (_listenSocket == INVALID_SOCKET)
			return false;

		++_registeringAcceptCounts;
		outSocket = _listenSocket;
		return true;
	}

	void Listener::ReleaseListenSocket()
	{
		{
			lock_guard<std::mutex> guard(_lock);

			if (_registeringAcceptCounts == 0)
			{
				ASSERT(false && "registeringAccept count underflow.");
				std::terminate();
			}

			--_registeringAcceptCounts;
		}

		_acceptDrained.notify_all();
	}

	HANDLE Listener::GetHandle()
	{
		lock_guard<mutex> guard(_lock);

		return reinterpret_cast<HANDLE>(_listenSocket);
	}

	void Listener::Dispatch(IocpEvent* iocpEvent, DWORD numOfBytes, bool success, DWORD errorCode)
	{
		AcceptEvent* acceptEvent = static_cast<AcceptEvent*>(iocpEvent);
		if (acceptEvent == nullptr)
			return;

		// 새 AcceptEx 등록 또는 Retry 예약 이후 현재 완료 건을 감소시킨다.
		auto completeAcceptGuard = ScopeGuard([this]()
			{
				CompleteAccept();
			});

		bool shouldRegisterAgain = false;

		try
		{
			shouldRegisterAgain = ProcessAccept(acceptEvent, success, errorCode);
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_ERRORF(_logger, "Listener::Dispatch exception. what={}", e.what());

			HandleAcceptException(acceptEvent);

			lock_guard<mutex> guard(_lock);
			_acceptFaulted = true;
			return;
		}
		catch (...)
		{
			SERVER_LOG_ERRORF(_logger, "Listener::Dispatch unknown exception.");

			HandleAcceptException(acceptEvent);

			lock_guard<mutex> guard(_lock);
			_acceptFaulted = true;
			return;
		}

		if (!shouldRegisterAgain)
			return;

		// ProcessAccept와 다음 등록을 분리.
		AcceptRegisterReturn result{ AcceptRegisterResult::Fatal, 0 };

		try
		{
			result = RegisterAccept(acceptEvent);
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_ERRORF(_logger, "Listener::Dispatch RegisterAccept exception. what={}", e.what());

			HandleAcceptException(acceptEvent);

			lock_guard<mutex> guard(_lock);
			_acceptFaulted = true;
			return;
		}
		catch (...)
		{
			SERVER_LOG_ERRORF(_logger, "Listener::Dispatch RegisterAccept unknown exception.");

			HandleAcceptException(acceptEvent);

			lock_guard<mutex> guard(_lock);
			_acceptFaulted = true;
			return;
		}

		switch (result.result)
		{
			case AcceptRegisterResult::Registered:
				break;

			case AcceptRegisterResult::Retry:
				ScheduleAcceptRetry(acceptEvent);
				break;

			case AcceptRegisterResult::Stopped:
				break;

			case AcceptRegisterResult::Fatal:
			{
				{
					lock_guard<mutex> guard(_lock);
					_acceptFaulted = true;
					_lastAcceptError = result.errorCode;
				}

				SERVER_LOG_ERRORF(_logger, "AcceptEx registration fatal error. errorCode={}", result.errorCode);
				break;
			}
		}
	}

	bool Listener::StartAccept(ServerServiceRef service)
	{
		if(service == nullptr)
			return false;

		if(service->GetIocpCore() == nullptr)
			return false;

		{
			lock_guard<mutex> guard(_lock);

			if (_isStopping || _service != nullptr)
				return false;

			_service = service;
			_starting = true;
		}
		
		bool startFinished = false;

		auto finishStart = [this, &startFinished]()
			{
				if(startFinished)
					return;

				{
					lock_guard<mutex> guard(_lock);
					_starting = false;
					startFinished = true;
				}

				_acceptDrained.notify_all();
			};

		auto finishStartGuard = ScopeGuard(finishStart);

		auto failStart = [this, &finishStart]()
			{
				// Stop()이 _starting 해제를 기다릴 수 있으므로 먼저 해제한다.
				finishStart();

				Stop();
				return false;
			};

		SOCKET listenSocket = SocketUtils::CreateSocket();
		if (listenSocket == INVALID_SOCKET)
		{
			HandleError(WSAGetLastError());
			return failStart();
		}
		SERVER_LOG_DEBUGF(_logger, "Listen socket created.");

		// Stop()이 시작된 경우 생성한 소켓을 바로 정리하고 종료.
		bool rejected = false;
		{
			lock_guard<mutex> guard(_lock);

			if (_isStopping || _listenSocket != INVALID_SOCKET)
			{
				rejected = true;
			}
			else
			{
				_listenSocket = listenSocket;
			}
		}

		if (rejected)
		{
			if (!SocketUtils::CloseSocket(listenSocket))
			{
				const int errorCode = ::WSAGetLastError();
				SERVER_LOG_FATALF(_logger, "Failed to close rejected listen socket. Socket={}, ErrorCode={}", listenSocket, errorCode);

				std::terminate();
			}

			finishStart();
			return false;
		}
		try {
			if (_service->GetIocpCore()->Register(shared_from_this()) == false)
				return failStart();

			// 같은 주소·포트에 다른 소켓이 바인드되지 않도록 독점 사용을 요청한다.
			if (SocketUtils::SetExclusiveAddress(_listenSocket, true) == false)
				return failStart();

			if (SocketUtils::SetLinger(_listenSocket, 0, 0) == false)
				return failStart();

			if (SocketUtils::Bind(_listenSocket, _service->GetNetAddress()) == false)
				return failStart();

			if (SocketUtils::Listen(_listenSocket) == false)
				return failStart();

			const int acceptCount = _service->GetReservedAcceptCount();

			if (acceptCount <= 0)
			{
				SERVER_LOG_WARNF(_logger, "Invalid reserved accept count. acceptCount={}", acceptCount);
				return failStart();
			}

			// 재시도 큐 용량 확보.
			_retryAcceptEvents.reserve(static_cast<size_t>(acceptCount));

			for (int i = 0; i < acceptCount; ++i)
			{
				auto acceptEvent = make_unique<AcceptEvent>();

				acceptEvent->SetOwner(shared_from_this());

				AcceptEvent* pEvent = acceptEvent.get();

				// Listener가 AcceptEvent의 수명을 관리한다.
				_acceptEvents.push_back(pEvent);
				acceptEvent.release();

				// 초기 등록 실패는 서버 시작 실패로 처리한다.
				const AcceptRegisterReturn result = RegisterAccept(pEvent);

				if (result.result != AcceptRegisterResult::Registered)
				{
					SERVER_LOG_ERRORF(_logger, "Initial AcceptEx registration failed. result={}", result.errorCode);

					return failStart();
				}
			}

			SERVER_LOG_INFOF(_logger, "Initial AcceptEx registration completed. acceptCount={}", acceptCount);

			// 초기 AcceptEx 등록이 모두 성공한 이후 Worker를 시작한다.
			{
				lock_guard<mutex> guard(_lock);

				if (!_isStopping)
				{
					_retryWorkerStopping = false;
					_retryThread = thread(&Listener::RetryAcceptWorker, this);
				}
			}
		} catch (...) {
			failStart();
			throw;
		}

		bool started = false;

		{
			lock_guard<mutex> guard(_lock);

			started = !_isStopping;
			_starting = false;
			startFinished = true;
		}

		_acceptDrained.notify_all();

		return started;
	}

	AcceptRegisterReturn Listener::RegisterAccept(AcceptEvent* acceptEvent)
	{
		if (acceptEvent == nullptr) {
			return {
				AcceptRegisterResult::Fatal,
				ERROR_INVALID_PARAMETER
			};
		}
		ServerServiceRef service;
		{
			lock_guard<mutex> guard(_lock);

			if (_isStopping)
				return { AcceptRegisterResult::Stopped, 0 };

			if(_service == nullptr)
				return { AcceptRegisterResult::Fatal, 0 };

			service = _service;
		}

		// Session 생성.
		SessionRef session = service->CreateSession();
		if (session == nullptr)
		{
			SERVER_LOG_WARNF(_logger, "RegisterAccept failed to create session.");
			return { AcceptRegisterResult::Retry, 0 };
		}

		// 이 함수가 끝날 때까지 등록되지 않은 Session을 정리한다.
		auto discardSession = ScopeGuard([&]()
			{
				if (session)
				{
					service->CleanupSession(session, Service::SessionCleanupPolicy::Discard);
					session = nullptr;
				}
			});

		if (session->GetSocket() == INVALID_SOCKET)
		{
			return { AcceptRegisterResult::Fatal, 0 };
		}

		// 리스닝 소켓 사용을 예약하고 핸들을 복사한다.
		SOCKET listenSocket = INVALID_SOCKET;

		if (!TryAcquireListenSocket(listenSocket))
		{
			BOOL isStopping = false;
			{
				lock_guard<mutex> guard(_lock);
				isStopping = _isStopping;
			}

			if (isStopping) {
				return { AcceptRegisterResult::Stopped, 0 };
			} else {
				return { AcceptRegisterResult::Retry, 0 };
			}
		}

		auto releaseListenSocket = ScopeGuard([this]()
			{
				//  모든 경우(성공 / 즉시 실패 / 종료 거부)에 예약을 한번만 해제.
				ReleaseListenSocket();
			});

		bool pendingCounted = false;
		bool acceptPending = false;

		auto rollbackAccept = ScopeGuard([&]()
			{
				if (acceptPending)
					return;

				acceptEvent->SetSession(nullptr);

				if (pendingCounted)
				{
					CompleteAccept();
				}
			});

		bool registeredPending = false;
		int errorCode = 0;

		// AcceptEx를 등록.
		// Stop()은 registering count가 0이 될 때까지 소켓을 닫지 않는다.
		{
			lock_guard<mutex> guard(_lock);

			if (_isStopping || _listenSocket == INVALID_SOCKET)
				return { AcceptRegisterResult::Stopped, 0 };

			acceptEvent->Init();
			acceptEvent->SetSession(session);

			constexpr int AcceptAddressBufferSize =
				(sizeof(SOCKADDR_IN) + 16) * 2;

			auto& recvBuffer = session->GetRecvBuffer();

			if (recvBuffer.DataSize() != 0 ||
				recvBuffer.FreeSize() < AcceptAddressBufferSize)
			{
				ASSERT(false && "Invalid AcceptEx output buffer.");
				std::terminate();
			}

			// 실제 AcceptEx 요청을 등록하기 직전에 증가시킨다.
			++_pendingAcceptCounts;
			pendingCounted = true;

			DWORD bytesReceived = 0;

			const BOOL result = SocketUtils::AcceptEx(
				listenSocket,
				session->GetSocket(),
				recvBuffer.WritePos(),
				0,
				sizeof(SOCKADDR_IN) + 16,
				sizeof(SOCKADDR_IN) + 16,
				&bytesReceived,
				static_cast<LPOVERLAPPED>(acceptEvent));

			if (result)
			{
				// 현재 설정에서는 IOCP 완료 패킷으로 처리한다.
				registeredPending = true;
			} else {
				errorCode = WSAGetLastError();

				if (errorCode == WSA_IO_PENDING) {
					registeredPending = true;
				}
			}
		}

		// 등록하지 못한 Session 정리.
		if (!registeredPending)
		{			
			HandleError(errorCode);

			return { ClassifyAcceptRegisterError(errorCode), errorCode };
		}
			
		// Session 소유권이 AcceptEvent로 넘어갔다.
		acceptPending = true;

		// AcceptEvent가 Session을 소유하므로 local ownership 해제.
		session = nullptr;

		return { AcceptRegisterResult::Registered, 0 };
	}

	AcceptRegisterResult Listener::ClassifyAcceptRegisterError(int errorCode) const
	{
		{
			lock_guard<mutex> guard(_lock);

			if (_isStopping)
				return AcceptRegisterResult::Stopped;
		}

		switch (errorCode)
		{
		case WSAENOBUFS:
			// 시스템 네트워크 버퍼 부족.
			// 자원이 회복되면 재등록할 수 있다.
			return AcceptRegisterResult::Retry;

		case WSAEINTR:
			// 호출이 인터럽트된 경우.
			return AcceptRegisterResult::Retry;

		case WSAENOTSOCK:
		case WSAEINVAL:
		case WSAEFAULT:
		case WSAEOPNOTSUPP:
			// 잘못된 소켓, 인자 또는 지원하지 않는 작업.
			// 반복 재시도로 해결할 수 없는 오류로 취급한다.
			return AcceptRegisterResult::Fatal;

		default:
			// 분류하지 않은 오류를 무조건 재시도하지 않는다.
			return AcceptRegisterResult::Fatal;
		}
	}

	/// <summary>
	/// Accept 처리
	/// </summary>
	/// <returns> Accept를 재등록 할지 여부 </returns>
	bool Listener::ProcessAccept(AcceptEvent* acceptEvent, bool success, DWORD errorCode)
	{
		SessionRef session = acceptEvent->GetSession();

		// 세션이 있어야함.
		if (session == nullptr) {
			SERVER_LOG_FATALF(_logger, "Accept completion has no session.");

			ASSERT(false && "Missing accept session.");
			std::terminate();
		}

		ServerServiceRef service;
		bool isStopping = false;
		{
			lock_guard<mutex> guard(_lock);

			service = _service;
			isStopping = _isStopping;
		}

		if(!service) {
			SERVER_LOG_FATALF(_logger, "Accept completion has no service.");
			
			std::terminate();
		}

		// I/O를 시작하지 못한 Session을 정리.
		auto discardSession = [&]()
		{
			acceptEvent->SetSession(nullptr);

			service->CleanupSession(session, Service::SessionCleanupPolicy::Discard);
		};

		// 종료 중이면 Session은 정리하되 재등록하지 않는다.
		if (isStopping)
		{
			discardSession();
			return false;
		}

		// Accept 실패면 Session을 정리한뒤 재시도.
		if (!success)
		{
			HandleError(static_cast<int>(errorCode));

			discardSession();

			return true;
		}

		SOCKET listenSocket = INVALID_SOCKET;

		if(!TryAcquireListenSocket(listenSocket)) {
			
			discardSession();
			return true;
		}

		// 리스닝 소켓을 참조하는 동안 Stop()이 닫지 못하도록 보호.
		bool stoppedBeforeUpdate = false;
		bool updateFailed = false;
		int updateError = 0;

		{
			auto releaseListenSocket = ScopeGuard([this]()
				{
					ReleaseListenSocket();
				});

			lock_guard<mutex> guard(_lock);

			if (_isStopping || _listenSocket == INVALID_SOCKET)
			{
				stoppedBeforeUpdate = true;
			}
			else if (!SocketUtils::SetUpdateAcceptSocketContext(session->GetSocket(), listenSocket))
			{
				updateFailed = true;
				updateError = WSAGetLastError();
			}
		}

		if (stoppedBeforeUpdate)
		{
			discardSession();
			return false;
		}

		if (updateFailed)
		{
			HandleError(updateError);
			discardSession();

			return true;
		}

		if(!SocketUtils::SetTcpNoDelay(session->GetSocket(), listenSocket)) {
			SERVER_LOG_WARNF(_logger, "Failed to Set TcpNoDelay.");
		}

		SOCKADDR_IN address = {};
		int addressSize = sizeof(address);

		if (getpeername(
			session->GetSocket(),
			reinterpret_cast<SOCKADDR*>(&address),
			&addressSize) == SOCKET_ERROR)
		{
			HandleError(WSAGetLastError());

			discardSession();

			return true;
		}

		// 활성화하기 직전에 종료 상태를 다시 확인한다.
		{
			lock_guard<mutex> guard(_lock);

			if (_isStopping) {
				isStopping = true;
			} else {
				// 정상적인 연결이므로, 활성화 카운트를 증가시킨다.
				++_activatingAcceptCounts;
			}
		}

		if (isStopping) {
			discardSession();
			return false;
		}

		auto finishActivation = ScopeGuard([this]()
			{
				CompleteAcceptActivation();
			});

		// 정상적인 연결.
		session->SetNetAddress(NetAddress(address));

		const auto admission = service->TryAdmitConnection(session);
		if (admission != ServerService::AdmissionResult::Accepted)
		{
			discardSession();
			return admission == ServerService::AdmissionResult::AtCapacity;
		}

		// 현재 AcceptEvent에서 이전 Session 참조를 제거.
		acceptEvent->SetSession(nullptr);

		bool accepted = false;

		try
		{
			accepted = session->AcceptConnected();
		}
		catch (...)
		{
			SERVER_LOG_FATALF(_logger, "Unknown exception during AcceptConnected.");
			std::terminate();
		}

		if (!accepted)
		{
			service->CleanupSession(session, Service::SessionCleanupPolicy::Discard);
			return true;
		}

		return true;
	}

	// AcceptEx()가 완료되면 _pendingAcceptCounts를 감소시키고, 0이 되면 _acceptDrained를 notify한다.
	void Listener::CompleteAccept()
	{
		{
			lock_guard<mutex> guard(_lock);

			if (_pendingAcceptCounts == 0)
			{
				ASSERT(false && "pendingAccept count underflow.");
				std::terminate();
			}

			--_pendingAcceptCounts;
		}

		_acceptDrained.notify_all();
	}

	// AcceptConnected() 호출이 끝난뒤 한번만 호출.
	void Listener::CompleteAcceptActivation()
	{
		{
			lock_guard<mutex> guard(_lock);

			if (_activatingAcceptCounts == 0)
			{
				ASSERT(false && "activatingAccept count underflow.");
				std::terminate();
			}

			--_activatingAcceptCounts;
		}

		_acceptDrained.notify_all();
	}

	// Iocp Worker Thread에서 호출 되지 않도록 주의. 별도의 종료 담당 스레드에서 호출 할 것.
	void Listener::WaitForPendingAcceptsToDrain()
	{
		unique_lock<mutex> guard(_lock);

		ASSERT(_isStopping);

		_acceptDrained.wait(guard, [this]()
			{
				return _registeringAcceptCounts == 0 &&
					_pendingAcceptCounts == 0 &&
					_activatingAcceptCounts == 0;
			});

		// 모든 AcceptEx 완료 처리가 끝났으므로,
		// 이벤트가 Listener를 계속 소유하지 않도록 순환 참조를 해제한다.
		for (AcceptEvent* event : _acceptEvents)
		{
			event->SetSession(nullptr);
			event->SetOwner(nullptr);
		}

		_service = nullptr;
	}

	void Listener::HandleAcceptException(AcceptEvent* acceptEvent) noexcept
	{
		try
		{
			if (acceptEvent == nullptr)
				return;

			SessionRef session = acceptEvent->GetSession();

			if (!session)
				return;

			ServerServiceRef service;

			{
				lock_guard<mutex> guard(_lock);
				service = _service;
			}

			if (!service)
			{
				ASSERT(false && "Missing service during HandleAcceptException.");
				std::terminate();
			}

			acceptEvent->SetSession(nullptr);
			service->CleanupSession(session, Service::SessionCleanupPolicy::Discard);
		}
		catch (...)
		{
			// Dispatch의 완료 카운터 감소를 방해하지 않도록 한다.
			SERVER_LOG_FATALF(_logger, "Exception during accept session cleanup.");

			std::terminate();
		}
	}

	void Listener::HandleError(int errorCode)
	{
		SERVER_LOG_ERRORF(_logger, "Listener error. errorCode={}", errorCode);
	}
	
	void Listener::ScheduleAcceptRetry(AcceptEvent* acceptEvent)
	{
		if (acceptEvent == nullptr)
			return;

		{
			lock_guard<mutex> guard(_lock);

			if (_isStopping || _retryWorkerStopping)
				return;

			// 동일 이벤트가 중복 등록되는 것을 방지한다.
			const auto it = std::find_if(_retryAcceptEvents.begin(), _retryAcceptEvents.end(),
				[acceptEvent](const AcceptRetryEntry& entry) {
					return entry.event == acceptEvent;
				});

			if (it != _retryAcceptEvents.end())
				return;

			// StartAccept()에서 AcceptEvent 개수만큼 reserve했으므로
			// 정상적인 운영 중에는 추가 할당이 발생하지 않는다.
			ASSERT(_retryAcceptEvents.size() < _retryAcceptEvents.capacity());

			_retryAcceptEvents.push_back(AcceptRetryEntry
				{
					.event = acceptEvent,
					.retryAt = steady_clock::now() + AcceptRetryDelay
				});
		}

		_retryCondition.notify_one();
	}

	void Listener::RetryAcceptWorker()
	{
		while (true)
		{
			AcceptEvent* acceptEvent = nullptr;

			{
				unique_lock<mutex> guard(_lock);

				while (true) {
					if (_retryWorkerStopping)
						return;

					if (_retryAcceptEvents.empty())
					{
						_retryCondition.wait(guard);
						continue;
					}

					auto earliest = std::min_element(_retryAcceptEvents.begin(), _retryAcceptEvents.end(),
													[](const AcceptRetryEntry& lhs, const AcceptRetryEntry& rhs)
													{
														return lhs.retryAt < rhs.retryAt;
													});

					const auto retryAt = earliest->retryAt;
					const auto now = steady_clock::now();

					if (retryAt > now)
					{
						_retryCondition.wait_until(guard, retryAt);
						continue;
					}

					acceptEvent = earliest->event;
					_retryAcceptEvents.erase(earliest);

					break;
				}
			}

			AcceptRegisterReturn acceptResult = { AcceptRegisterResult::Fatal, 0 };

			try
			{
				acceptResult = RegisterAccept(acceptEvent);
			}
			catch (const std::exception& e)
			{
				SERVER_LOG_ERRORF(_logger, "RetryAcceptWorker exception. what={}", e.what());
				
				// 예외 발생시 Session등이 정리되었는지 보장할 수 없으므로 재사용하지 않는다.
				lock_guard<mutex> guard(_lock);
				_acceptFaulted = true;
				continue;
			}
			catch (...)
			{
				SERVER_LOG_ERRORF(_logger, "RetryAcceptWorker unknown exception.");

				// 예외 발생시 Session등이 정리되었는지 보장할 수 없으므로 재사용하지 않는다.
				lock_guard<mutex> guard(_lock);
				_acceptFaulted = true;
				continue;
			}

			switch (acceptResult.result)
			{
			case AcceptRegisterResult::Registered:
				// 정상적으로 AcceptEx가 등록되었다.
				break;

			case AcceptRegisterResult::Retry:
			{
				ScheduleAcceptRetry(acceptEvent);
				break;
			}

			case AcceptRegisterResult::Stopped:
				return;

			case AcceptRegisterResult::Fatal:
			{
				{
					lock_guard<mutex> guard(_lock);
					_acceptFaulted = true;
					_lastAcceptError = acceptResult.errorCode;
				}

				SERVER_LOG_ERRORF(_logger, "Fatal AcceptEx registration error. errorCode={}", acceptResult.errorCode);

				// 이 이벤트는 재시도하지 않는다.
				// 다른 AcceptEvent의 등록과 처리는 계속 진행한다.
				break;
			}
			}
		}
	}
}