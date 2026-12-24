// =============================================================================
// Service 동기화 및 수명 관리 규칙
//
// 1. _lock은 Service 상태, Session 목록 및 작업 카운터를 보호한다.
//
// 2. Session, SessionPool, Listener 작업은 Service Lock 외부에서 수행한다.
//
// 3. 종료 시 Session 생성 및 정리 작업이 모두 완료될 때까지 대기한다.
//
// 4. CloseService()는 IOCP Worker 및 콘텐츠 콜백에서 호출하지 않는다.
// =============================================================================

#include "pch.h"

#include "ThreadContext.h"
#include "Service.h"
#include "Session.h"
#include "Listener.h"

#include "ScopeGuard.hpp"

namespace ServerCore
{
	using std::lock_guard;
	using std::vector;
	using std::exception;
	using std::make_shared;

	Service::Service(ServiceType type, NetAddress address, IocpCoreRef iocp, SessionAllocator sessionAllocator, int initSessionCount, ILoggerRef logger)
		: _type(type), _netAddress(address), _iocpCore(iocp), _sessionAllocator(std::move(sessionAllocator)), _reservedAcceptCount(initSessionCount), _logger(std::move(logger))
	{
	}

	// Service 종료 시점에는 CloseService()가 완료되어야 함.
	Service::~Service()
	{
		ASSERT(_closeStarted);
		ASSERT(_isClosing);
		ASSERT(_closeCompleted);

		ASSERT(!_startInProgress);
		ASSERT(_sessions.empty());
		ASSERT(_admittedConnectionCount == 0);
		ASSERT(_creatingSessionCount == 0);
		ASSERT(_sessionCleanupCount == 0);
	}

	// IOCP Worker 및 콘텐츠 콜백에서 호출하면 안 된다.
	// 종료 완료까지 Iocp Worker가 실행중이어야 한다.
	void Service::CloseService()
	{
		if(ThreadContext::IsIocpWorker() || ThreadContext::IsInIocpDispatch()) {
			SERVER_LOG_FATALF(_logger, "Blocking network shutdown invoked from an IOCP worker or dispatch.");
			std::terminate();
		}


		try
		{
			if (!BeginClose())
				return;

			SERVER_LOG_INFOF(_logger, "Server service shutdown started.");

			CloseSessionsAndPool();

			SERVER_LOG_INFOF(_logger, "Server service shutdown completed.");

			CompleteClose();
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_FATALF(_logger, "Exception during server service shutdown. what={}", e.what());
			std::terminate();
		}
		catch (...)
		{
			SERVER_LOG_FATALF(_logger, "Unknown exception during server service shutdown.");
			std::terminate();
		}
	}

	bool Service::BeginClose()
	{
		std::unique_lock<mutex> guard(_lock);

		if (_closeStarted)
		{
			_sessionDrained.wait(guard, [this]()
				{
					return _closeCompleted;
				});

			return false;
		}

		_closeStarted = true;
		_isClosing = true;

		// 종료 시작 이전에 진입한 CreateSession 작업이 모두 끝날 때까지 대기.
		_sessionDrained.wait(guard, [this]()
			{
				return !_startInProgress &&
					_creatingSessionCount == 0;
			});

		return true;
	}

	void Service::CloseSessionsAndPool()
	{
		std::vector<SessionRef> sessions;

		// _sessions Snapshot
		{
			lock_guard<mutex> guard(_lock);

			sessions.reserve(_sessions.size());

			for (const auto& [session, entry] : _sessions)
				sessions.push_back(session);
		}

		SERVER_LOG_DEBUGF(_logger, "Disconnecting managed sessions. count={}", sessions.size());

		// Session Lock 및 Service Lock을 잡지 않은 상태에서 Disconnect.
		for (const SessionRef& session : sessions) {
			session->InternalDisconnect("Service shutdown.", 0, Session::DisconnectPolicy::Discard);
		}

		// 활성 Session 및 Session 정리 작업이 모두 끝날 때까지 대기.
		{
			std::unique_lock<mutex> guard(_lock);

			_sessionDrained.wait(guard, [this]()
				{
					return _sessions.empty() &&
						_creatingSessionCount == 0 &&
						_sessionCleanupCount == 0;
				});
		}

		// 이제 활성 Session과 반환 중인 Session이 없으므로 Pool 종료.
		auto pooledSessions = _sessionPool.Shutdown();

		const size_t pooledSessionCount = pooledSessions.size();

		for (const SessionRef& session : pooledSessions)
		{
			session->CloseSocket();
		}

		pooledSessions.clear();

		SERVER_LOG_DEBUGF(_logger, "Session pool shutdown completed. count={}", pooledSessionCount);
	}

	void Service::CompleteClose()
	{
		{
			lock_guard<mutex> guard(_lock);

			if (!_closeStarted ||
				!_isClosing ||
				_closeCompleted ||
				_startInProgress ||
				!_sessions.empty() ||
				_admittedConnectionCount != 0 ||
				_creatingSessionCount != 0 ||
				_sessionCleanupCount != 0)
			{
				ASSERT(false && "Invalid service shutdown state.");
				std::terminate();
			}

			_closeCompleted = true;
		}

		_sessionDrained.notify_all();
	}

	void Service::SetSessionFactory(SessionAllocator sessionAllocator)
	{
		lock_guard<mutex> guard(_lock);

		ASSERT(!_startRequested);
		ASSERT(!_isClosing);

		if (_startRequested || _isClosing)
			return;

		_sessionAllocator = move(sessionAllocator);
	}

	void Service::Broadcast(SendBufferRef sendBuffer)
	{
		if (!sendBuffer || !sendBuffer->IsClosed() || sendBuffer->WriteSize() == 0)
			return;

		vector<std::pair<SessionRef, UINT64>> sessions;

		{
			lock_guard<mutex> guard(_lock);

			if (_isClosing)
				return;

			sessions.reserve(_sessions.size());

			for (const auto& [session, entry] : _sessions)
				sessions.emplace_back(session, entry.connectionId);
		}

		for (const auto& [session, connectionId] : sessions)
		{
			session->TrySend(connectionId, sendBuffer);
		}
	}

	SessionRef Service::CreateSession()
	{
		SessionAllocator allocator;
		try {
			{
				lock_guard<mutex> guard(_lock);

				if (_isClosing || _sessionAllocator == nullptr)
					return nullptr;

				allocator = _sessionAllocator;
				++_creatingSessionCount;
			}
		} catch (const exception& e) {
			SERVER_LOG_ERRORF(_logger, "Exception while preparing CreateSession. what={}", e.what());

			return nullptr;
		} catch (...) {
			SERVER_LOG_ERRORF(_logger, "Unknown exception while preparing CreateSession.");

			return nullptr;
		}

		ScopeGuard finishCreation([this]()
			{
				{
					lock_guard<mutex> guard(_lock);

					if (_creatingSessionCount == 0)
					{
						ASSERT(false && "Session creation count underflow.");
						std::terminate();
					}

					--_creatingSessionCount;
				}

				_sessionDrained.notify_all();
			});


		SessionRef session;
		bool isNew = false;

		try {
			auto result = _sessionPool.Acquire(allocator);
			session = std::move(result.session);
			isNew = result.isNew;

			if (!session) {
				SERVER_LOG_WARNF(_logger, "Failed to acquire session from pool.");
				return nullptr;
			}

			// 새로 생성된 세션이면 IocpCore에 등록.
			if (isNew) {
				// 세션 최초 생성시 Logger 설정
				session->SetLogger(_logger);

				if (!_iocpCore || !_iocpCore->Register(session)) {
					SERVER_LOG_ERRORF(_logger, "Failed to register session to IOCP. sessionId={}", session->GetSessionId());

					session->CloseSocket();
					return nullptr;
				}
			}

			// Service 연결
			session->SetService(shared_from_this());

			if (!session->TryChangeStateActivate()) {
				SERVER_LOG_ERRORF(_logger, "Failed to activate session. sessionId={}", session->GetSessionId());

				session->CloseSocket();
				return nullptr;
			}

			if (!AddSession(session)) {
				SERVER_LOG_DEBUGF(_logger, "Failed to add session to service. sessionId={}, connectionId={}", session->GetSessionId(), session->GetConnectionId());

				session->CloseSocket();

				return nullptr;
			}
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_ERRORF(_logger, "Exception in CreateSession. what={}", e.what());

			if (session) {
				session->CloseSocket();
			}

			return nullptr;
		}
		catch (...)
		{
			SERVER_LOG_ERRORF(_logger, "Unknown exception in CreateSession.");

			if (session) {
				session->CloseSocket();
			}

			return nullptr;
		}

		SERVER_LOG_TRACEF(_logger, "Session acquired. sessionId={}, connectionId={}, isNew={}", session->GetSessionId(), session->GetConnectionId(), isNew);

		return session;
	}

	bool Service::AddSession(SessionRef session)
	{
		if (!session)
			return false;

		const UINT64 connectionId = session->GetConnectionId();

		if (connectionId == 0)
		{
			ASSERT(false && "Invalid connection id.");
			std::terminate();
		}

		{
			lock_guard<mutex> guard(_lock);

			if (_isClosing)
				return false;

			const auto [it, inserted] =_sessions.emplace(session, ManagedSession{connectionId});

			if (!inserted)
			{
				ASSERT(false && "Duplicate session registration.");
				std::terminate();
			}

		}

		return true;
	}

	void Service::CleanupSession(SessionRef session, SessionCleanupPolicy policy)
	{
		if (!session) {
			ASSERT(false && "Invalid cleanup session.");
			std::terminate();
		}

		bool tryRecycle = false;
		UINT64 connectionId = 0;

		{
			lock_guard<mutex> guard(_lock);

			const auto it = _sessions.find(session);

			if (it == _sessions.end())
			{
				ASSERT(false && "Session cleanup without ownership.");
				std::terminate();
			}

			connectionId = it->second.connectionId;
			if (it->second.admitted)
			{
				if (_admittedConnectionCount == 0)
				{
					ASSERT(false && "Connection count underflow.");
					std::terminate();
				}
				--_admittedConnectionCount;
			}

			_sessions.erase(it);

			++_sessionCleanupCount;

			tryRecycle = (policy == SessionCleanupPolicy::Recycle) && !_isClosing;
		}

		ScopeGuard finishCleanup([this]()
			{
				{
					lock_guard<mutex> guard(_lock);

					if (_sessionCleanupCount == 0)
					{
						ASSERT(false && "Session cleanup count underflow.");
						std::terminate();
					}

					--_sessionCleanupCount;
				}

				_sessionDrained.notify_all();
			});

		// 정리 전에 연결 정보 미리 획득.
		const UINT64 sessionId = session->GetSessionId();

		if (tryRecycle)
		{
			bool returned = false;

			try
			{
				returned = _sessionPool.Return(session);
			}
			catch (const std::exception& e)
			{
				SERVER_LOG_ERRORF(_logger, "Exception while returning session to pool. sessionId={}, connectionId={}, what={}", sessionId, connectionId, e.what());
			}
			catch (...)
			{
				SERVER_LOG_ERRORF(_logger, "Unknown exception while returning session to pool. sessionId={}, connectionId={}", sessionId, connectionId);
			}

			if (returned)
			{
				SERVER_LOG_TRACEF(_logger, "Session returned to pool. sessionId={}, connectionId={}", sessionId, connectionId);

				return;
			}

			SERVER_LOG_WARNF(_logger, "Session pool return failed. sessionId={}, connectionId={}", sessionId, connectionId);
		}

		if (tryRecycle) {
			SERVER_LOG_DEBUGF(_logger, "Closing session because of SessionPool return failed. sessionId={}, connectionId={}", sessionId, connectionId);
		}
		else if(policy == SessionCleanupPolicy::Discard) {
			SERVER_LOG_DEBUGF(_logger, "Closing session because of Discard requested. sessionId={}, connectionId={}", sessionId, connectionId);
		}
		else {
			SERVER_LOG_DEBUGF(_logger, "Closing session because of Service closing. sessionId={}, connectionId={}", sessionId, connectionId);
		}

		session->CloseSocket();
	}

	size_t Service::GetCurrentSessionCount()
	{
		lock_guard<mutex> guard(_lock);
		return _sessions.size();
	}

	ClientService::ClientService(NetAddress targetAddress, IocpCoreRef iocp, SessionAllocator sessionAllocator, int initSessionCount, ILoggerRef logger)
		:Service(ServiceType::Client, targetAddress, std::move(iocp), std::move(sessionAllocator), initSessionCount, std::move(logger))
	{
	}

	bool ClientService::Start()
	{
		if (!BeginStart())
			return false;

		ScopeGuard finishStart([this]()
			{
				CompleteStart();
			});

		if (!CanStart()) {
			SERVER_LOG_ERRORF(_logger, "Client service cannot start. Invalid configuration.");
			return false;
		}

		SERVER_LOG_INFOF(_logger, "Starting client service.");

		SessionRef session = CreateSession();

		if (session == nullptr) {
			SERVER_LOG_ERRORF(_logger, "Failed to create client session.");

			return false;
		}

		if (!session->Connect())
		{
			SERVER_LOG_ERRORF(_logger, "Failed to initiate client connection.");

			return false;
		}

		SERVER_LOG_INFOF(_logger, "Client connection initiated.");

		return true;
	}

	bool Service::BeginStart()
	{
		lock_guard<mutex> guard(_lock);

		if (_isClosing || _startRequested)
			return false;

		_startRequested = true;
		_startInProgress = true;

		return true;
	}

	void Service::CompleteStart()
	{
		{
			lock_guard<mutex> guard(_lock);

			ASSERT(_startInProgress);
			_startInProgress = false;
		}

		_sessionDrained.notify_all();
	}

	bool Service::CanStart()
	{
		lock_guard<mutex> guard(_lock);

		return !_isClosing &&
			_sessionAllocator != nullptr &&
			_iocpCore != nullptr &&
			_iocpCore->IsValid() &&
			_reservedAcceptCount > 0 &&
			(_type == ServiceType::Server || _type == ServiceType::Client);
	}

	ServerService::ServerService(NetAddress address, IocpCoreRef core, SessionAllocator sessionAllocator,
		ServerServiceOptions options, ILoggerRef logger)
		: Service(ServiceType::Server, address, std::move(core), std::move(sessionAllocator), options.AcceptCount, std::move(logger)),
		_maxConnections(options.MaxSessions > 0 ? static_cast<size_t>(options.MaxSessions) : 0)
	{
	}

	bool ServerService::CanStart()
	{
		return _maxConnections > 0 && Service::CanStart();
	}

	size_t ServerService::GetCurrentConnectionCount()
	{
		lock_guard<mutex> guard(_lock);
		return _admittedConnectionCount;
	}

	ServerService::AdmissionResult ServerService::TryAdmitConnection(const SessionRef& session)
	{
		const UINT64 connectionId = session->GetConnectionId();
		lock_guard<mutex> guard(_lock);
		if (_isClosing)
			return AdmissionResult::Closing;

		const auto entry = _sessions.find(session);
		if (entry == _sessions.end() || entry->second.connectionId != connectionId || entry->second.admitted)
		{
			ASSERT(false && "Invalid server connection admission.");
			std::terminate();
		}
		if (_admittedConnectionCount >= _maxConnections)
			return AdmissionResult::AtCapacity;

		entry->second.admitted = true;
		++_admittedConnectionCount;
		return AdmissionResult::Accepted;
	}

	bool ServerService::IsAcceptFaulted()
	{
		ListenerRef listener;

		{
			lock_guard<mutex> guard(_lock);
			listener = _listener;
		}

		return listener && listener->IsAcceptFaulted();
	}

	int ServerService::GetLastAcceptError()
	{
		ListenerRef listener;

		{
			lock_guard<mutex> guard(_lock);
			listener = _listener;
		}

		return listener
			? listener->GetLastAcceptError()
			: 0;
	}

	bool ServerService::Start()
	{
		if (!BeginStart())
			return false;

		ScopeGuard finishStart([this]()
			{
				CompleteStart();
			});

		if (!CanStart()) {
			SERVER_LOG_ERRORF(_logger, "Server service cannot start. Invalid configuration.");

			return false;
		}

		SERVER_LOG_INFOF(_logger, "Starting server service. reservedAcceptCount={}", _reservedAcceptCount);
		
		ListenerRef listener = make_shared<Listener>(_logger);

		{
			lock_guard<mutex> guard(_lock);
			_listener = listener;
		}

		if (!listener->StartAccept(
			static_pointer_cast<ServerService>(shared_from_this())))
		{
			SERVER_LOG_ERRORF(_logger, "Failed to start listener.");
			return false;
		}

		SERVER_LOG_INFOF(_logger, "Server service started.");

		return true;
	}

	// IOCP Worker 및 서버 콜백 함수 내에서 호출하지 않도록 주의.
	void ServerService::CloseService()
	{
		if(ThreadContext::IsIocpWorker() || ThreadContext::IsInIocpDispatch()) {
			SERVER_LOG_FATALF(_logger, "Blocking network shutdown invoked from an IOCP worker or dispatch.");
			std::terminate();
		}


		try {
			if (!BeginClose())
				return;

			ListenerRef listener;
			{
				lock_guard<mutex> guard(_lock);
				listener = _listener;
			}

			if (listener)
			{
				SERVER_LOG_DEBUGF(_logger, "Stopping listener.");

				listener->Stop();

				{
					lock_guard<mutex> guard(_lock);
					_listener.reset();
				}

				listener.reset();

				SERVER_LOG_DEBUGF(_logger, "Listener stopped.");
			}

			CloseSessionsAndPool();

			SERVER_LOG_INFOF(
				_logger,
				"Server service shutdown completed.");

			CompleteClose();
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_FATALF(_logger, "Exception during server service shutdown. what={}", e.what());
			std::terminate();
		}
		catch (...)
		{
			SERVER_LOG_FATALF(_logger, "Unknown exception during server service shutdown.");
			std::terminate();
		}
	}
}