#pragma once

#include "IocpCore.h"
#include "NetAddress.h"
#include "RecvBuffer.h"
#include "IocpEvent.h"
#include "Service.h"
#include <memory>
#include <queue>
#include <atomic>
#include <mutex>

namespace ServerCore
{
	using std::weak_ptr;
	using std::atomic;
	using std::mutex;
	using std::lock_guard;
	using std::queue;

	constexpr int MAX_WSABUF_COUNT = 16; // WSASend()에 넘길 수 있는 WSABUF의 최대 개수

	enum struct ConnectState : BYTE
	{
		Disconnected,  // 연결 종료 상태
		Connecting,    // 연결 초기화 진행 중
		Connected,     // 연결 완료
		Disconnecting  // 연결 종료 처리 중
	};

	enum class SessionState : BYTE
	{
		Inactive,   // 생성 직후, Service에 할당되기 전
		Active,     // Service에 할당되어 사용 중
		Finalizing, // 연결 종료 및 모든 I/O 완료 후 최종 정리 중
		Pooled,     // SessionPool에 보관 중
		Closed      // 소켓이 닫혔으며 재사용 불가능
	};

	enum struct IoState : BYTE
	{
		Idle,       // I/O 처리 권한 없음
		Pending,    // I/O 등록 완료, Completion 대기
		Processing, // I/O 등록 또는 완료 처리 중
	};

	class Session : public IocpObject
	{
		friend class Listener;
		friend class Service;
		friend class SessionPool;

		enum
		{
			BUFFER_SIZE = 0x10000, // 64KB
		};

	private:
		enum class DisconnectPolicy
		{
			Recycle,
			Discard
		};

	public:
		Session();
		virtual ~Session();
		
	public:
		UINT64 GetSessionId() const noexcept { return _sessionId; }
		// lock을 획득한 상태에서 호출하지 않도록 주의.
		UINT64 GetConnectionId() const noexcept {
			lock_guard<mutex> guard(_lock);
			return _connectionId;
		}

		shared_ptr<Service> GetService();
		void SetService(shared_ptr<Service> service);

		NetAddress GetAddress() const;
		void SetNetAddress(NetAddress address);

		const ConnectState GetConnectState() const { return _connectState; }
		SessionRef GetSessionRef() { return std::static_pointer_cast<Session>(shared_from_this()); }
		SessionState GetSessionState() const;

		void SetLogger(ILoggerRef logger);

	public:

		bool Connect();
		bool TrySend(UINT64 expectedConnectionId, SendBufferRef sendBuffer);
		bool TrySendImmediately(UINT64 expectedConnectionId, SendBufferRef sendBuffer);
		// SendQueue에 push만 하고 WSASend는 호출하지 않음
		void Send(SendBufferRef sendBuffer);
		void SendImmediately(SendBufferRef sendBuffer);
		bool TryDisconnect(UINT64 expectedConnectionId, const char* cause);
		void Disconnect(const char* cause);

	protected:
		// 인터페이스 구현
		virtual HANDLE GetHandle() override;
		virtual void Dispatch(IocpEvent* iocpEvent, DWORD numOfBytes, bool success, DWORD errorCode) override;

	private:
		bool IsQuiescentLocked() const noexcept;

		SOCKET GetSocket() const { return _clientSocket; }
		RecvBuffer& GetRecvBuffer() { return _recvBuffer; }
		const RecvBuffer& GetRecvBuffer() const { return _recvBuffer; }

		bool RegisterConnect();
		void ProcessConnect(bool success, DWORD errorCode);
		bool AcceptConnected();
		void FinishConnectProcessing();

		void StartSend();
		void ProcessSend(DWORD numOfBytes, bool success, DWORD errorCode);
		bool InternalSend(SendBufferRef sendBuffer, UINT64 expectedConnectionId, bool immediately);
		void FinishSendProcessing();
		bool FinishSendProcessingLocked();

		bool RegisterRecv();
		void ProcessRecv(DWORD numOfBytes, bool success, DWORD errorCode);
		bool ProcessRecvPacket();
		void FinishRecvProcessing();
		bool FinishRecvProcessingLocked();


		void ProcessDisconnect(bool success, DWORD errorCode);
		bool InternalDisconnect(const char* cause, UINT64 expectedConnectionId = 0, DisconnectPolicy policy = DisconnectPolicy::Recycle);
		void FinishDisconnectProcessing();
		bool FinishDisconnectProcessingLocked();
		void AbortSocketForDisconnect();

		bool TryBeginFinalizeLocked() noexcept;
		void FinalizeDisconnect();

		void CloseSocket() noexcept;
		bool ResetForReuse();

		bool TryChangeStateActivate();
		bool TryChangeStatePooled();

		void HandleError(int errorCode, const char* operation = "Unknown");

	protected:
		// 컨텐츠 코드에서 오버로딩
		// 서로 다른 I/O Pipeline의 콜백은 동시에 실행될 가능성이 있다.
		// OnDisconnected는 모든 I/O 처리 종료 후 호출된다.
		virtual void OnConnected() {}
		virtual void OnSend(int /*numOfBytes*/) {}
		// 수신 패킷 처리 콜백.
		//
		// data는 RecvBuffer 내부 메모리를 참조하며,
		// OnRecv()가 실행되는 동안에만 유효하다.
		//
		// 비동기 작업에서 데이터를 사용해야 하는 경우
		// 별도의 메모리에 복사하거나 역직렬화된 객체의
		// 소유권을 전달해야 한다.
		virtual void OnRecv(const char* /*data*/, int /*len*/) {}
		virtual void OnDisconnected() {}

	private:
		static atomic<UINT64> _nextSessionId;
		static atomic<UINT64> _nextConnectionId;

		static UINT64 GenerateSessionId() noexcept;
		static UINT64 GenerateConnectionId() noexcept;


	private:
		const UINT64 _sessionId;
		UINT64 _connectionId = 0;

		mutable mutex _lock;
		weak_ptr<Service> _service;
		SOCKET _clientSocket = INVALID_SOCKET;
		NetAddress _netAddress = {};

		atomic<ConnectState> _connectState = ConnectState::Disconnected;
		bool _connectPending = false;
		bool _connectProcessing = false;

		bool _socketReusable = false;
		bool _finalizeRequested = false;

		DisconnectPolicy _disconnectPolicy = DisconnectPolicy::Recycle;

		SessionState _sessionState = SessionState::Inactive;

		ILoggerRef _logger;

	private:
		//USE_LOCK;
		/* 수신 관련 */
		RecvBuffer _recvBuffer;

		/* 송신 관련 */
		queue<SendBufferRef> _sendQueue;

	private:
		IoState _recvState			= IoState::Idle;
		IoState _sendState			= IoState::Idle;
		IoState _disconnectState	= IoState::Idle;

	private:
		/* IocpEvent 재사용 */
		ConnectEvent _connectEvent;
		DisconnectEvent _disconnectEvent;
		RecvEvent _recvEvent;
		SendEvent _sendEvent{MAX_WSABUF_COUNT};

	private:
		static bool IsValidTransition(SessionState current, SessionState next) noexcept;

		bool TryTransitionStateLocked(SessionState next) noexcept;
	};
}