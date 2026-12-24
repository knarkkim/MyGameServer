#pragma once
#include "SessionPool.h"
#include "IocpCore.h"
#include "NetAddress.h"
#include "Listener.h"
#include "SendBuffer.h"

#include <condition_variable>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <vector>

namespace ServerCore
{
	using std::map;
	using std::function;
	using std::mutex;
	using std::condition_variable;
	using std::vector;
	using SessionAllocator = function<SessionRef(void)>;

	enum class ServiceType : BYTE
	{
		Unknown,
		Server,
		Client,
	};

	class Listener;
	class Session;

	class Service : public std::enable_shared_from_this<Service>
	{
		friend class Listener;
		friend class Session;

	public:
		Service(ServiceType type, NetAddress address, IocpCoreRef iocp, SessionAllocator pfnAllocSession, int initSessionCount = 1024, ILoggerRef logger = nullptr);
		virtual ~Service();

		virtual bool Start() = 0;
		virtual bool CanStart();

		virtual void CloseService();
		
		void SetSessionFactory(SessionAllocator pfnAllocSession);

		void Broadcast(SendBufferRef sendBuffer);

		size_t GetCurrentSessionCount();
		int GetReservedAcceptCount() { return _reservedAcceptCount; }

	public:
		ServiceType const GetServiceType() const { return _type; }
		NetAddress GetNetAddress() const { return _netAddress; }
		IocpCoreRef const GetIocpCore() const { return _iocpCore; }

	protected:
		SessionRef CreateSession();

		bool BeginStart();
		void CompleteStart();

		bool BeginClose();
		void CloseSessionsAndPool();
		void CompleteClose();

		bool AddSession(SessionRef session);

	private:
		enum class SessionCleanupPolicy : BYTE
		{
			Recycle,
			Discard,
		};
		void CleanupSession(SessionRef session, SessionCleanupPolicy policy);

	protected:
		//USE_LOCK;
		mutex _lock;
		condition_variable _sessionDrained;

		ServiceType _type;
		NetAddress _netAddress = {};
		IocpCoreRef _iocpCore;

		// Session ----------
		SessionPool _sessionPool;
		struct ManagedSession
		{
			UINT64 connectionId;
			bool admitted = false;
		};

		map<SessionRef, ManagedSession> _sessions;
		// Server admission and session cleanup account for connections under _lock.
		size_t _admittedConnectionCount = 0;

		// 동시 호출될수 있으며, 매번 새로운 Inactive Session을 반환해야 한다.
		SessionAllocator _sessionAllocator;
		int _reservedAcceptCount = 0;

		// Service lifecycle. 모두 _lock으로 보호한다.
		bool _startRequested = false;
		bool _startInProgress = false;
		bool _isClosing = false;
		bool _closeStarted = false;
		bool _closeCompleted = false;

		size_t _creatingSessionCount = 0;
		size_t _sessionCleanupCount = 0;
		// > Session ----------

		ILoggerRef _logger;
	};

	class ClientService : public Service
	{
	public:
		ClientService(NetAddress targetAddress, IocpCoreRef iocpMng, SessionAllocator pfnAllocSession, int maxSessionCount = 1, ILoggerRef logger = nullptr);
		virtual ~ClientService() {}

		virtual bool Start() override;
	};

	struct ServerServiceOptions
	{
		int AcceptCount = 1024;
		int MaxSessions = (std::numeric_limits<int>::max)();
	};

	class ServerService : public Service
	{
		friend class Listener;

	public:
		ServerService(NetAddress targetAddress, IocpCoreRef iocpMng, SessionAllocator pfnAllocSession,
			ServerServiceOptions options, ILoggerRef logger = nullptr);
		virtual ~ServerService() {}
		bool IsAcceptFaulted();
		int GetLastAcceptError();
		size_t GetCurrentConnectionCount();

		bool CanStart() override;
		bool Start() override;
		void CloseService() override;

	private:
		enum class AdmissionResult
		{
			Accepted,
			AtCapacity,
			Closing,
		};

		AdmissionResult TryAdmitConnection(const SessionRef& session);

		const size_t _maxConnections;
		ListenerRef _listener = nullptr;
	};
}
