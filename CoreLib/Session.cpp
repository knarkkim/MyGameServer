// =============================================================================
// Session 동기화 및 수명 관리 규칙
// =============================================================================
//
// 1. _lock은 공유 상태 및 상태 전이의 일관성을 보호한다.
//
// 2. XXXLocked()처럼 Locked 접미사가 붙은 함수는 호출자가 _lock을 획득해야 한다.
//    내부에서 Lock을 획득하는 함수는 Lock 범위 내에서 호출하지 않는다.
//
// 3. Pending 상태의 Event 및 Buffer는 Completion 처리 전까지 유지한다.
//    Processing 상태에서는 해당 Pipeline의 처리자만 접근 및 변경한다.
//
// 4. 처리 권한 반납과 Finalize 권한 획득은 동일한 Lock에서 수행한다.
//    FinalizeDisconnect()는 권한을 획득한 스레드만 Lock 외부에서 호출한다.
//
// 5. 콘텐츠 콜백은 Lock 외부에서 실행하며, 실행 중에는 Finalize를 방지한다.
//
// 6. 처리 권한 반납 또는 이전 연결의 Pool 반환 이후에는
//    해당 연결의 상태에 접근하지 않는다.
//
// 7. SessionRef는 객체의 물리적 수명만 보장한다.
//    지연된 작업의 논리적 연결 유효성은 ConnectionId로 검증해야 한다.
// 
// =============================================================================

#include "pch.h"
#include "Session.h"
#include "SocketUtils.h"
#include "Service.h"
#include "SendBuffer.h"
#include "IocpEvent.h"
#include "PacketHeader.h"

#include <array>
#include <exception>
#include <limits>
#include <utility>
#include <ScopeGuard.hpp>

namespace ServerCore
{
	using std::lock_guard;
	using std::array;
	using std::vector;

	using CoreLib::PacketHeader;
	using CoreLib::MAX_PACKET_SIZE;

	atomic<UINT64> Session::_nextSessionId{1};
	atomic<UINT64> Session::_nextConnectionId{ 1 };

	constexpr uint MAX_SEND_BUFFER_SIZE = static_cast<uint>((std::numeric_limits<int>::max)() / MAX_WSABUF_COUNT);

	Session::Session()
		: _sessionId(GenerateSessionId()), _recvBuffer(BUFFER_SIZE)
	{
		_clientSocket = SocketUtils::CreateSocket();
		
		ASSERT(_clientSocket != INVALID_SOCKET);
	}

	Session::~Session()
	{
		SOCKET socketToClose = std::exchange(_clientSocket, INVALID_SOCKET);

		if (!SocketUtils::CloseSocket(socketToClose))
		{
			const int errorCode = WSAGetLastError();
			SERVER_LOG_FATALF(_logger, "Session destructor failed to close socket. SessionId={}, Socket={}, ErrorCode={}", _sessionId, socketToClose, errorCode);

			std::terminate();
		}
	}

	shared_ptr<Service> Session::GetService()
	{
		lock_guard<mutex> lock(_lock);
		return _service.lock();
	}

	void Session::SetService(shared_ptr<Service> service)
	{
		lock_guard<mutex> lock(_lock);
		_service = service;
	}

	NetAddress Session::GetAddress() const
	{
		lock_guard<mutex> guard(_lock);
		return _netAddress;
	}

	void Session::SetNetAddress(NetAddress address)
	{
		lock_guard<mutex> guard(_lock);
		_netAddress = address;
	}

	SessionState Session::GetSessionState() const
	{
		lock_guard<mutex> guard(_lock);

		return _sessionState;
	}

	/// <summary>
	/// 세션 최초 생성시에만 호출하고 이외에는 호출하지 말것.
	/// </summary>
	/// <param name="logger"></param>
	void Session::SetLogger(ILoggerRef logger)
	{
		lock_guard<mutex> guard(_lock);

		// Logger는 Active 상태 진입 전에만 설정한다.
		ASSERT(_sessionState == SessionState::Inactive);

		if (_sessionState != SessionState::Inactive)
			return;

		_logger = std::move(logger);
	}

	HANDLE Session::GetHandle()
	{
		return reinterpret_cast<HANDLE>(_clientSocket);
	}

	void Session::Dispatch(IocpEvent* iocpEvent, DWORD numOfBytes, bool success, DWORD errorCode)
	{
		switch (iocpEvent->GetEventType())
		{
		case EventType::Connect:
			ProcessConnect(success, errorCode);
			break;

		case EventType::Recv:
			ProcessRecv(numOfBytes, success, errorCode);
			break;

		case EventType::Send:
			ProcessSend(numOfBytes, success, errorCode);
			break;

		case EventType::Disconnect:
			ProcessDisconnect(success, errorCode);
			break;

		default:
			SERVER_LOG_FATALF(_logger, "Invalid session completion event. sessionId={}, eventType={}", GetSessionId(), static_cast<int>(iocpEvent->GetEventType()));

			ASSERT(false && "Invalid session event type.");
			std::terminate();
			break;
		}
	}

	bool Session::IsQuiescentLocked() const noexcept
	{
		return (_connectState.load() == ConnectState::Disconnected &&
				!_connectProcessing &&
				!_connectPending &&
				_recvState == IoState::Idle &&
				_sendState == IoState::Idle &&
				_disconnectState == IoState::Idle);
	}

	bool Session::Connect()
	{
		{
			lock_guard<mutex> guard(_lock);

			if(_sessionState != SessionState::Active)
				return false;

			if (_finalizeRequested)
				return false;

			if (_connectState.load() != ConnectState::Disconnected)
				return false;

			if (_connectProcessing)
				return false;

			_connectState.store(ConnectState::Connecting);

			_socketReusable = false;
			_connectProcessing = true;
		}

		SERVER_LOG_DEBUGF(_logger, "Session connection requested. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());

		if (!RegisterConnect()) {
			{
				lock_guard<mutex> guard(_lock);
				if (_connectState.load() != ConnectState::Connecting) {
					ASSERT(false && "Invalid connect registration failure state.");

					std::terminate();
				}

				_finalizeRequested = true;
				_socketReusable = false;

				_connectState.store(ConnectState::Disconnected);
			}



			FinishConnectProcessing();
			return false;
		}

		return true;
	}

	bool Session::RegisterConnect()
	{
		auto service = GetService();

		if (service == nullptr) {
			SERVER_LOG_ERRORF(_logger, "RegisterConnect failed. Service is null.");

			return false;
		}

		if (service->GetServiceType() != ServiceType::Client){
			SERVER_LOG_ERRORF(_logger, "RegisterConnect failed. Invalid service type.");

			return false;
		}

		if (!SocketUtils::SetReuseAddress(_clientSocket, true))
		{
			const int errorCode = WSAGetLastError();

			HandleError(errorCode, "SetReuseAddress");
			return false;
		}

		if (!SocketUtils::BindAnyAddress(_clientSocket, 0))
		{
			const int errorCode = WSAGetLastError();

			HandleError(errorCode, "BindAnyAddress");
			return false;
		}

		SOCKADDR_IN sockAddr =
			service->GetNetAddress().GetSockAddr();

		int errorCode = 0;

		{
			lock_guard<mutex> guard(_lock);

			if (_connectState.load() != ConnectState::Connecting || !_connectProcessing || _connectPending)
			{
				ASSERT(false && "Invalid connect registration state.");
				std::terminate();
			}

			if (_finalizeRequested) {
				return false;
			}

			_connectEvent.Init();
			_connectEvent.SetOwner(shared_from_this());
			_connectEvent.SetGeneration(_connectionId);

			DWORD numOfBytes = 0;

			const BOOL result = SocketUtils::ConnectEx(_clientSocket,
														reinterpret_cast<SOCKADDR*>(&sockAddr),
														sizeof(sockAddr),
														nullptr,
														0,
														&numOfBytes,
														&_connectEvent);

			if (result == FALSE) {
				errorCode = WSAGetLastError();
			}

			if (result != FALSE || errorCode == WSA_IO_PENDING) {
				_connectPending = true;
				return true;
			}

			_connectEvent.SetOwner(nullptr);
		}

		HandleError(errorCode, "ConnectEx");

		return false;
	}

	void Session::ProcessConnect(bool success, DWORD errorCode)
	{
		bool finalizeRequested = false;

		{
			lock_guard<mutex> guard(_lock);

			const UINT64 eventGeneration = _connectEvent.GetGeneration();

			if (eventGeneration != _connectionId)
			{
				ASSERT(false && "Connect completion generation mismatch.");
				std::terminate();
			}

			if (_connectState.load() != ConnectState::Connecting || !_connectProcessing || !_connectPending)
			{
				ASSERT(false && "Connect completion state mismatch.");
				std::terminate();
			}

			_connectPending = false;

			if (success) {
				if (!SocketUtils::SetUpdateConnectSocketContext(_clientSocket)) {
					success = false;
					errorCode = WSAGetLastError();
				}
			}

			_connectEvent.SetOwner(nullptr);

			if (!success)
			{
				_finalizeRequested = true;
				_socketReusable = false;
			}

			_connectState.store(success ? ConnectState::Connected : ConnectState::Disconnected);

			finalizeRequested = _finalizeRequested;
		}

		ScopeGuard finishGuard([this]()
			{
				FinishConnectProcessing();
			});

		if (!success) {
			HandleError(errorCode, "Connect completion");
			return;
		}

		SERVER_LOG_DEBUGF(_logger, "Session connected. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());

		try
		{
			// OnConnected가 먼저 실행되어야 항상 OnRecv보다 먼저 불릴수 있음.
			OnConnected();
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_ERRORF(_logger, "Exception in OnConnected. sessionId={}, connectionId={}, exception={}", GetSessionId(), GetConnectionId(), e.what());

			InternalDisconnect("Exception in OnConnected.");
			return;
		}
		catch (...)
		{
			SERVER_LOG_ERRORF(_logger, "Unknown Exception in OnConnected. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());

			InternalDisconnect("Unknown exception in OnConnected.");
			return;
		}

		if (finalizeRequested)
		{
			InternalDisconnect("Disconnect requested while connecting.");
			return;
		}

		// OnConnected() 내부에서 Disconnect()가 호출되었을 수도 있다.
		if (GetConnectState() != ConnectState::Connected)
			return;

		RegisterRecv();
	}

	bool Session::AcceptConnected()
	{
		auto service = GetService();
		if (!service)
			return false;

		if (service->GetServiceType() != ServiceType::Server)
			return false;

		{
			lock_guard<mutex> guard(_lock);

			if (_sessionState != SessionState::Active)
				return false;

			if (_finalizeRequested)
				return false;

			if (_connectProcessing)
				return false;

			if (_connectState.load() != ConnectState::Disconnected ||
				_recvState != IoState::Idle ||
				_sendState != IoState::Idle ||
				_disconnectState != IoState::Idle)
			{
				return false;
			}

			_socketReusable = false;

			_connectProcessing = true;

			_connectState.store(ConnectState::Connected);
		}

		SERVER_LOG_DEBUGF(_logger, "Session accepted. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());

		ScopeGuard finishGuard([this]()
			{
				FinishConnectProcessing();
			});

		try {
			// 컨텐츠 콜백 함수
			OnConnected();
		}
		catch (const std::exception& e)
		{
			// 콜백 예외는 연결 활성화 실패로 취급한다.
			SERVER_LOG_ERRORF(_logger, "Unknown Exception in OnConnected. sessionId={}, connectionId={}, what={}", GetSessionId(), GetConnectionId(), e.what());

			InternalDisconnect("Exception in OnConnected.");
			return true;
		} catch(...)
		{
			// 콜백 예외는 연결 활성화 실패로 취급한다.
			SERVER_LOG_ERRORF(_logger, "Unknown Exception in OnConnected. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());

			InternalDisconnect("Exception in OnConnected.");
			return true;
		}

		// OnConnected()에서 사용자가 Disconnect()를 호출했을 수 있다.
		if (GetConnectState() != ConnectState::Connected)
			return true;

		// 수신 등록
		RegisterRecv();

		return true;
	}

	void Session::FinishConnectProcessing()
	{
		bool needFinalize = false;

		{
			lock_guard lock(_lock);

			if (!_connectProcessing || _connectPending)
			{
				ASSERT(false && "Invalid connect processing state.");

				std::terminate();
			}

			_connectProcessing = false;

			needFinalize = TryBeginFinalizeLocked();
		}

		if (needFinalize) {
			FinalizeDisconnect();
		}
	}
	
	// connectionId를 통해 지연된 작업에서 이전 연결에 대한 접근을 방지한다.
	bool Session::TrySend(UINT64 expectedConnectionId, SendBufferRef sendBuffer)
	{
		if (expectedConnectionId == 0)
			return false;

		return InternalSend(
			std::move(sendBuffer),
			expectedConnectionId, false);
	}

	// connectionId를 통해 지연된 작업에서 이전 연결에 대한 접근을 방지한다.
	bool Session::TrySendImmediately(UINT64 expectedConnectionId, SendBufferRef sendBuffer)
	{
		if (expectedConnectionId == 0)
			return false;

		return InternalSend(
			std::move(sendBuffer),
			expectedConnectionId, true);
	}

	bool Session::InternalSend(SendBufferRef sendBuffer, UINT64 expectedConnectionId, bool immediately)
	{
		if (!sendBuffer ||
			!sendBuffer->IsClosed() ||
			sendBuffer->WriteSize() == 0 ||
			sendBuffer->WriteSize() > MAX_SEND_BUFFER_SIZE)
		{
			return false;
		}

		bool needSend = false;
		{
			lock_guard<mutex> guard(_lock);

			if (_sessionState != SessionState::Active)
				return false;

			if (expectedConnectionId != 0 && _connectionId != expectedConnectionId) {
				return false;
			}

			// Disconnect()와 Send() 사이의 race 방지.
			if (GetConnectState() != ConnectState::Connected)
				return false;

			if (_finalizeRequested)
				return false;

			_sendQueue.push(std::move(sendBuffer));

			if (!immediately)
				return true;

			// Idle -> Processing
			// 실제 WSASend 등록을 시작할 스레드를 결정한다.
			if (_sendState == IoState::Idle)
			{
				_sendState = IoState::Processing;
				needSend = true;
			}
		}

		if (needSend) {
			StartSend();
		}

		return true;
	}

	void Session::Send(SendBufferRef sendBuffer)
	{
		InternalSend(std::move(sendBuffer), 0, false);
	}

	void Session::SendImmediately(SendBufferRef sendBuffer)
	{
		InternalSend(std::move(sendBuffer), 0, true);
	}

	// Partial Send도 대응 가능. 보낼 데이터 없으면 SendEvent를 정리하고 IoState를 Idle로 전환.
	void Session::StartSend()
	{
		int errorCode = 0;
		bool needDisconnect = false;
		bool needFinalize = false;

		{
			lock_guard<mutex> guard(_lock);

			if (_sendState != IoState::Processing)
			{
				ASSERT(false && "Invalid send registration state.");
				std::terminate();
			}

			// Disconnect()가 먼저 시작된 경우
			if (_connectState.load() != ConnectState::Connected) {
				needFinalize = FinishSendProcessingLocked();
			} else {
				// 현재 SendEvent에 남아있는데이터가 없으면
				if (_sendEvent.IsBuffersEmpty()) {
					// SendQueue -> SendBuffer
					while (_sendQueue.empty() == false &&
						_sendEvent.GetBuffersCount() < MAX_WSABUF_COUNT)
					{
						SendBufferRef sendBuffer = std::move(_sendQueue.front());
						_sendQueue.pop();

						_sendEvent.AddBuffer(std::move(sendBuffer));
					}
				}

				// 더이상 보낼 데이터가 없음.
				if (_sendEvent.IsBuffersEmpty()) {
					needFinalize = FinishSendProcessingLocked();
				}
				else {
					_sendEvent.Init();
					_sendEvent.SetOwner(shared_from_this());
					_sendEvent.SetGeneration(_connectionId);

					array<WSABUF, MAX_WSABUF_COUNT> wsaBufs{};
					DWORD bufferCount = 0;

					if (!_sendEvent.BuildWsabufs(wsaBufs.data(), wsaBufs.size(), bufferCount))
					{
						ASSERT(false && "Failed to build WSABUF.");
						std::terminate();
					}

					DWORD numOfBytes = 0;

					if (SOCKET_ERROR == WSASend(_clientSocket,
												wsaBufs.data(),
												bufferCount,
												&numOfBytes,
												0,
												&_sendEvent,
												nullptr))
					{
						errorCode = WSAGetLastError();

						if (errorCode != WSA_IO_PENDING)
							needDisconnect = true;
					}

					if (!needDisconnect)
					{
						// Processing -> Pending
						_sendState = IoState::Pending;
						return;
					}
				}
			}
		}

		if (needDisconnect)
		{
			HandleError(errorCode, "WSASend");

			InternalDisconnect("WSASend registration failed.");

			FinishSendProcessing();
			return;
		}

		if (needFinalize) {
			FinalizeDisconnect();
		}
	}

	void Session::ProcessSend(DWORD numOfBytes, bool success, DWORD errorCode)
	{
		{
			lock_guard<mutex> guard(_lock);

			if (_sendEvent.GetGeneration() != _connectionId)
			{
				ASSERT(false && "Send completion generation mismatch.");
				terminate();
			}


			if (_sendState != IoState::Pending) {
				ASSERT(false && "Send completion state mismatch.");
				terminate();
			}

			// Pending -> Processing
			_sendState = IoState::Processing;
		}

		// Disconnect가 이미 시작된 경우
		if (_connectState.load() != ConnectState::Connected) {
			FinishSendProcessing();
			return;
		}

		if(!success) {
			HandleError(errorCode, "Send completion.");
			InternalDisconnect("Send completion failed.");

			FinishSendProcessing();
			return;
		}

		// 성공했지만 0Byte
		if (numOfBytes == 0) {
			SERVER_LOG_WARNF(_logger, "Send completed with zero bytes. sessionId={}", GetSessionId());
			InternalDisconnect("WSASend completed with 0 bytes.");

			FinishSendProcessing();
			return;
		}

		// 실제 전송한 만큼 SendBuffer의 readPos를 이동.
		const DWORD intMax = static_cast<DWORD>((std::numeric_limits<int>::max)());
		if (numOfBytes > intMax || !_sendEvent.ProcessSend(numOfBytes))
		{
			SERVER_LOG_ERRORF(_logger, "SendEvent processing failed. sessionId={}, connectionId={}, transferredBytes={}", GetSessionId(), GetConnectionId(), numOfBytes);
			InternalDisconnect("SendEvent processing failed.");

			FinishSendProcessing();
			return;
		}

		try
		{
			OnSend(numOfBytes);
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_ERRORF(_logger, "Exception in OnSend. sessionId={}, transferredBytes={}, what={}", GetSessionId(), numOfBytes, e.what());

			InternalDisconnect("Exception in OnSend.");

			FinishSendProcessing();
			return;
		}
		catch (...)
		{
			SERVER_LOG_ERRORF(_logger, "Unknown exception in OnSend. sessionId={}, transferredBytes={}", GetSessionId(), numOfBytes);

			InternalDisconnect("Unknown exception in OnSend.");

			FinishSendProcessing();
			return;
		}

		// Partial Send 또는 다음 SendBuffer 등록.
		// 데이터가 없으면 StartSend 내부에서 Idle로 전환한다.
		StartSend();
	}

	void Session::FinishSendProcessing()
	{
		bool needFinalize = false;

		{
			lock_guard lock(_lock);

			needFinalize = FinishSendProcessingLocked();
		}

		if (needFinalize) {
			FinalizeDisconnect();
		}
	}

	bool Session::FinishSendProcessingLocked()
	{
		if (_sendState != IoState::Processing)
		{
			ASSERT(false &&
				"Invalid send processing completion state.");

			std::terminate();
		}

		// 송신 대기 데이터 정리.
		while (!_sendQueue.empty())
			_sendQueue.pop();

		// SendEvent가 보유한 SendBuffer 참조 정리.
		_sendEvent.ClearBuffers();

		// SendEvent가 보유한 Session 참조 정리.
		_sendEvent.SetOwner(nullptr);

		// Processing -> Idle.
		_sendState = IoState::Idle;

		// 동일한 Lock 범위에서 Finalize 권한을 획득한다.
		return TryBeginFinalizeLocked();
	}

	bool Session::RegisterRecv()
	{
		int errorCode = 0;
		const char* errorOperation = "WSARecv";

		bool needDisconnect = false;
		bool needFinalize = false;

		{
			lock_guard<mutex> guard(_lock);

			// 최초 Recv 등록
			if (_recvState == IoState::Idle) {

				// 연결 초기화 작업에서만 최초 Recv 등록을 허용.
				if (!_connectProcessing)
				{
					ASSERT(false && "Initial recv registration without connect processing.");

					std::terminate();
				}

				// 연결 초기화 도중 Disconnect가 시작된 경우.
				if (_connectState.load() != ConnectState::Connected)
					return false;

				// Idle -> Processing.
				_recvState = IoState::Processing;
			} else if (_recvState != IoState::Processing) {
				ASSERT(false && "Invalid recv registration state.");

				std::terminate();
			}

			// Disconnect가 먼저 시작된 경우.
			if (_connectState.load() != ConnectState::Connected) {
				needFinalize = FinishRecvProcessingLocked();
			} else if (_clientSocket == INVALID_SOCKET) {
				errorCode = WSAENOTSOCK;
				errorOperation = "RegisterRecv: Invalid socket";

				needDisconnect = true;
			} else {
				WSABUF wsaBuf = {};
				wsaBuf.buf = reinterpret_cast<char*>(_recvBuffer.WritePos());
				wsaBuf.len = static_cast<ULONG>(_recvBuffer.FreeSize());

				if (wsaBuf.len == 0) {
					errorCode = WSAENOBUFS;
					errorOperation = "RegisterRecv: RecvBuffer exhausted";

					needDisconnect = true;
				} else {
					_recvEvent.Init();
					_recvEvent.SetOwner(shared_from_this());
					_recvEvent.SetGeneration(_connectionId);

					DWORD numOfBytes = 0;
					DWORD flags = 0;

					if (SOCKET_ERROR == WSARecv(_clientSocket,
												&wsaBuf,
												1,
												&numOfBytes,
												&flags,
												&_recvEvent,
												nullptr))
					{
						errorCode = WSAGetLastError();

						if (errorCode != WSA_IO_PENDING) {
							needDisconnect = true;
						}
					}

					if (!needDisconnect) {
						// Processing -> Pending
						_recvState = IoState::Pending;
						return true;
					}
				}
			}
		}

		if (needDisconnect)
		{
			HandleError(errorCode, errorOperation);

			// Processing 상태를 유지한 채 Disconnect를 먼저 시작한다.
			InternalDisconnect("WSARecv registration failed.");

			FinishRecvProcessing();
			return false;
		}

		if (needFinalize) {
			FinalizeDisconnect();
		}

		return false;
	}

	void Session::ProcessRecv(DWORD numOfBytes, bool success, DWORD errorCode)
	{
		{
			lock_guard<mutex> guard(_lock);

			if (_recvEvent.GetGeneration() != _connectionId)
			{
				ASSERT(false && "Recv completion generation mismatch.");

				terminate();
			}

			// 상태 전이 오류!!
			if (_recvState != IoState::Pending) {
				ASSERT(false && "Recv completion state mismatch.");

				terminate();
			}

			// Pending -> Processing
			_recvState = IoState::Processing;
		}

		// Disconnect()가 먼저 시작된 경우, 수신 완료를 무시하고 Disconnect 처리.
		if (GetConnectState() != ConnectState::Connected) {
			FinishRecvProcessing();
			return;
		}

		if (!success)
		{
			HandleError(errorCode, "Recv completion");

			InternalDisconnect("Recv completion failed.");

			FinishRecvProcessing();
			return;
		}


		if (numOfBytes == 0)
		{
			InternalDisconnect("Peer disconnected.");

			FinishRecvProcessing();
			return;
		}

		// 비정상적인 Completion 크기.
		if (numOfBytes > static_cast<DWORD>(_recvBuffer.FreeSize()))
		{
			SERVER_LOG_ERRORF(_logger, "Invalid recv completion size. sessionId={}, connectionId={}, receivedBytes={}, freeSize={}",
								GetSessionId(), GetConnectionId(), numOfBytes, _recvBuffer.FreeSize());

			InternalDisconnect("Invalid recv completion size.");

			FinishRecvProcessing();
			return;
		}

		if (!_recvBuffer.OnWrite(static_cast<int>(numOfBytes)))
		{
			SERVER_LOG_ERRORF(_logger, "RecvBuffer OnWrite failed. sessionId={}, connectionId={}, receivedBytes={}", GetSessionId(), GetConnectionId(), numOfBytes);

			InternalDisconnect("RecvBuffer OnWrite failed.");

			FinishRecvProcessing();
			return;
		}

		// 수신한 데이터에서 완성된 패킷을 순차적으로 처리한다.
		while (ProcessRecvPacket()) {
			if (GetConnectState() != ConnectState::Connected)
				break;
		}

		// 패킷 처리 도중 Disconnect가 시작된 경우.
		if (GetConnectState() != ConnectState::Connected) {
			FinishRecvProcessing();
			return;
		}

		// 소비된 공간을 정리하고 다음 수신 공간을 확보한다.
		_recvBuffer.Clean();
		
		// Processing 상태에서 재등록을 시도한다.
		// 성공하면 Pending, 실패하면 함수 내부에서 처리 권한을 반납한다.
		RegisterRecv();
	}

	bool Session::ProcessRecvPacket()
	{
		if (GetConnectState() != ConnectState::Connected)
			return false;

		int dataSize = _recvBuffer.DataSize();

		// Header를 전부 수신하지 못한 경우
		if(dataSize < sizeof(PacketHeader))
			return false;

		PacketHeader header{};

		memcpy(&header, _recvBuffer.ReadPos(), sizeof(PacketHeader));

		const auto packetSize = header._size;

		const auto sessionId = GetSessionId();
		const auto connectionId = GetConnectionId();

		// PacketHeader의 size 필드가 헤더 크기보다도 작은 경우
		if (packetSize < sizeof(PacketHeader)) {
			SERVER_LOG_WARNF(_logger, "Invalid packet size. sessionId={}, connectionId={}, packetSize={}, minimumSize={}", sessionId, connectionId, packetSize, sizeof(PacketHeader));

			InternalDisconnect("PacketHeader size underflow!", connectionId, DisconnectPolicy::Discard);
			return false;
		}

		// MAX_PACKET_SIZE 위반
		if (MAX_PACKET_SIZE < packetSize) {
			SERVER_LOG_WARNF(_logger, "Packet size exceeds limit. sessionId={}, connectionId={}, packetSize={}, maximumSize={}", sessionId, connectionId, packetSize, MAX_PACKET_SIZE);

			InternalDisconnect("Packet size overflow!", connectionId, DisconnectPolicy::Discard);
			return false;
		}

		// PacketHeader를 전부 수신했지만, Payload를 전부 수신하지 못한 경우
		if (dataSize < packetSize) {
			return false;
		}

		// 콘텐츠 콜백 실행 중 Service 객체의 수명을 유지한다.
		auto service = GetService();

		if(service == nullptr) {
			SERVER_LOG_DEBUGF(_logger, "Packet processing stopped. sessionId={}, connectionId={}, reason=Service unavailable", sessionId, connectionId);
			
			InternalDisconnect("Service is null!");
			return false;
		}

		try
		{
			OnRecv(reinterpret_cast<const char*>(_recvBuffer.ReadPos()), packetSize);
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_ERRORF(_logger, "Exception in OnRecv. sessionId={}, connectionId={}, packetSize={}, what={}", sessionId, connectionId, packetSize, e.what());

			InternalDisconnect("Exception in OnRecv.");
			return false;
		}
		catch (...)
		{
			SERVER_LOG_ERRORF(_logger, "Unknown exception in OnRecv. sessionId={}, connectionId={}, packetSize={}", sessionId, connectionId, packetSize);

			InternalDisconnect("Unknown exception in OnRecv.");
			return false;
		}

		// 콘텐츠 콜백에서 Disconnect가 호출되었는지 확인.
		if (GetConnectState() != ConnectState::Connected)
			return false;

		// Packet 하나 소비
		if (!_recvBuffer.OnRead(packetSize))
		{
			SERVER_LOG_ERRORF(_logger, "RecvBuffer OnRead failed. sessionId={}, connectionId={}, packetSize={}, dataSize={}", sessionId, connectionId, packetSize, dataSize);

			InternalDisconnect("RecvBuffer OnRead Overflow!");
			return false;
		}

		return true;
	}

	void Session::FinishRecvProcessing()
	{
		bool needFinalize = false;

		{
			lock_guard<mutex> guard(_lock);

			needFinalize = FinishRecvProcessingLocked();
		}

		if (needFinalize)
		{
			FinalizeDisconnect();
		}
	}

	bool Session::FinishRecvProcessingLocked()
	{
		if (_recvState != IoState::Processing)
		{
			ASSERT(false && "Invalid recv processing completion state.");

			std::terminate();
		}

		_recvEvent.SetOwner(nullptr);
		_recvState = IoState::Idle;

		// 처리 권한 반납과 Finalize 권한 획득은 원자적으로 수행.
		return TryBeginFinalizeLocked();
	}

	bool Session::TryDisconnect(UINT64 expectedConnectionId, const char* cause)
	{
		if (expectedConnectionId == 0)
			return false;

		return InternalDisconnect(cause, expectedConnectionId);
	}

	void Session::Disconnect(const char* cause)
	{
		InternalDisconnect(cause);
	}

	void Session::ProcessDisconnect(bool success, DWORD errorCode)
	{
		{
			lock_guard<mutex> guard(_lock);

			if (_disconnectEvent.GetGeneration() != _connectionId)
			{
				ASSERT(false &&
					"Disconnect completion generation mismatch.");

				std::terminate();
			}

			if (_disconnectState != IoState::Pending ||
				_connectState.load() != ConnectState::Disconnecting)
			{
				ASSERT(false &&
					"Disconnect completion state mismatch.");

				std::terminate();
			}

			// Pending -> Processing.
			_disconnectState = IoState::Processing;

			// DisconnectEx 성공 시에도 현재 DisconnectPolicy가 Discard이면 재사용하지 않는다.
			_socketReusable = success &&
				_disconnectPolicy == DisconnectPolicy::Recycle &&
				_clientSocket != INVALID_SOCKET;
		}

		if (success)
		{
			SERVER_LOG_DEBUGF(_logger, "Disconnect completed. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());
		}
		else
		{
			HandleError(errorCode, "Disconnect completion");

			// DisconnectEx Completion 실패 시에도
			// Socket 재사용을 포기하고 남은 I/O 종료를 유도한다.
			AbortSocketForDisconnect();
		}

		// Disconnect 처리 권한 반납.
		FinishDisconnectProcessing();
	}

	bool Session::InternalDisconnect(const char* cause, UINT64 expectedConnectionId, DisconnectPolicy policy)
	{
		int errorCode = 0;

		bool needFinalize = false;
		bool needAbortSocket = false;
		bool disconnectRegistered = false;

		// 처리 권한 반납 이후에도 안전하게 로그를 기록하기 위한 정보.
		ILoggerRef logger;

		UINT64 sessionId = 0;
		UINT64 connectionId = 0;

		{
			lock_guard<mutex> guard(_lock);

			if (_sessionState != SessionState::Active)
				return false;

			if (expectedConnectionId != 0 && _connectionId != expectedConnectionId)
			{
				return false;
			}

			// 유효성 검증.
			const ConnectState connectState = _connectState.load();
			if (expectedConnectionId != 0 && connectState == ConnectState::Disconnected)
			{
				return false;
			}

			// Discard 정책은 현재 연결이 종료될 때까지 유지한다.
			if (policy == DisconnectPolicy::Discard)
			{
				_disconnectPolicy = DisconnectPolicy::Discard;
				_socketReusable = false;
			}

			policy = _disconnectPolicy;

			switch (_connectState.load())
			{
			case ConnectState::Connecting:
			{
				if (_finalizeRequested)
					return true;

				// ConnectEx 완료 이후 연결 종료를 수행한다.
				_finalizeRequested = true;

				if (_connectPending)
				{
					if (!CancelIoEx(reinterpret_cast<HANDLE>(_clientSocket), &_connectEvent))
					{
						const DWORD cancelError = GetLastError();

						if (cancelError != ERROR_NOT_FOUND) {
							SERVER_LOG_ERRORF(_logger, "ConnectEx cancellation failed. sessionId={}, connectionId={}, errorCode={}", _sessionId, _connectionId, cancelError);
						}
					}
				}

				return true;
			}

			case ConnectState::Disconnected:
			{
				// 외부의 ConnectionId 기반 요청은 Accept 대기 Session을 직접 종료하지 않는다.
				if (expectedConnectionId != 0)
					return false;

				// 아직 연결을 시작하지 않았거나
				// 연결 초기화 실패 처리가 진행 중인 상태.
				_finalizeRequested = true;

				if (policy == DisconnectPolicy::Discard)
				{
					_socketReusable = false;

					if (_clientSocket != INVALID_SOCKET)
					{
						if (!SocketUtils::CloseSocket(_clientSocket))
						{
							const int errCode = WSAGetLastError();
							SERVER_LOG_FATALF(_logger, "Discard socket close failed. sessionId={}, connectionId={}, errorCode={}", _sessionId, _connectionId, errCode);

							std::terminate();
						}
					}
				}

				needFinalize = TryBeginFinalizeLocked();

				break;
			}

			// 다른 thread가 이미 DisconnectEx를 등록.
			case ConnectState::Disconnecting:
			{
				if (policy != DisconnectPolicy::Discard)
					return true;

				if (_disconnectState == IoState::Pending)
				{
					// Completion 처리 권한은 IOCP Worker에게 유지한다.
					if (_clientSocket != INVALID_SOCKET)
					{
						// 별도의 thread에서 Session정리 완료처리를 할 수 있으므로 lock을 유지한채로 Socket을 종료한다.
						if (!SocketUtils::CloseSocket(_clientSocket))
						{
							const int closeError = WSAGetLastError();

							SERVER_LOG_FATALF(_logger, "Pending disconnect socket close failed. sessionId={}, connectionId={}, errorCode={}", _sessionId, _connectionId, closeError);

							std::terminate();
						}

						SERVER_LOG_DEBUGF(_logger, "Pending disconnect escalated to discard. sessionId={}, connectionId={}", _sessionId, _connectionId);
					}

					return true;
				}

				if (_disconnectState == IoState::Processing)
				{
					// 기존 처리자가 종료 처리를 완료한다.
					return true;
				}

				ASSERT(false && "Invalid disconnecting state.");
				std::terminate();
			}

			case ConnectState::Connected:
			{
				if (_disconnectState != IoState::Idle)
				{
					ASSERT(false && "Invalid disconnect registration state.");

					std::terminate();
				}

				// Lock 내부이므로 ConnectionId Getter 대신
				// 보호된 멤버에 직접 접근한다.
				logger = _logger;

				sessionId = _sessionId;
				connectionId = _connectionId;

				_finalizeRequested = true;
				_socketReusable = false;

				_connectState.store(ConnectState::Disconnecting);

				// Disconnect 처리 권한 획득.
				_disconnectState = IoState::Processing;

				if (policy == DisconnectPolicy::Discard)
				{
					needAbortSocket = true;
					break;
				}

				_disconnectEvent.Init();

				_disconnectEvent.SetOwner(shared_from_this());

				_disconnectEvent.SetGeneration(_connectionId);

				const BOOL result = SocketUtils::DisconnectEx(_clientSocket,
															&_disconnectEvent,
															TF_REUSE_SOCKET,
															0);

				if (result == FALSE) {
					errorCode = WSAGetLastError();
				}

				if (result != FALSE || errorCode == WSA_IO_PENDING) {
					// Processing -> Pending.
					_disconnectState = IoState::Pending;

					disconnectRegistered = true;
				} else {
					// DisconnectEx 즉시 실패.
					//
					// Socket 강제 종료가 완료될 때까지
					// Processing 상태를 유지한다.
					needAbortSocket = true;
				}

				break;
			}
			}
		}

		// DisconnectEx 등록 성공.
		if (disconnectRegistered)
		{
			// 다른 Worker가 이미 연결을 종료했을 수 있으므로
			// Session 멤버에 직접 접근하지 않는다.
			if (cause == nullptr) {
				SERVER_LOG_INFOF(logger, "Session disconnect requested. sessionId={}, connectionId={}", sessionId, connectionId);
			} else {
				SERVER_LOG_INFOF(logger, "Session disconnect requested. sessionId={}, connectionId={}, cause={}", sessionId, connectionId, cause);
			}

			return true;
		}

		// DisconnectEx 즉시 실패.
		if (needAbortSocket)
		{
			if(policy == DisconnectPolicy::Discard) {
				if(cause == nullptr) {
					SERVER_LOG_INFOF(logger, "Session discard requested. sessionId={}, connectionId={}, errorCode={}", sessionId, connectionId, errorCode);
				} else {
					SERVER_LOG_INFOF(logger, "Session discard requested. sessionId={}, connectionId={}, cause={}", sessionId, connectionId, cause);
				}
			} else {
				if(cause == nullptr) {
					SERVER_LOG_ERRORF(logger, "DisconnectEx registration failed. sessionId={}, connectionId={}, errorCode={}", sessionId, connectionId, errorCode);
				} else {
					SERVER_LOG_ERRORF(logger, "DisconnectEx registration failed. sessionId={}, connectionId={}, errorCode={}, cause={}", sessionId, connectionId, errorCode, cause);
				}
			}

			// 남아 있는 Send/Recv I/O의 종료를 유도한다.
			AbortSocketForDisconnect();

			// Socket 종료 이후 처리 권한을 반납한다.
			FinishDisconnectProcessing();

			return true;
		}

		// 이미 Disconnected 상태였던 Session의 종료.
		if (needFinalize)
		{
			FinalizeDisconnect();
		}

		return true;
	}

	void Session::FinishDisconnectProcessing()
	{
		bool needFinalize = false;

		{
			lock_guard<mutex> guard(_lock);

			if (_disconnectState != IoState::Processing || _connectState.load() != ConnectState::Disconnecting)
			{
				ASSERT(false && "Invalid disconnect processing state.");
				std::terminate();
			}

			if (_disconnectPolicy == DisconnectPolicy::Discard)
			{
				_socketReusable = false;

				if (_clientSocket != INVALID_SOCKET)
				{
					if (!SocketUtils::CloseSocket(_clientSocket))
					{
						const int errorCode = WSAGetLastError();
						SERVER_LOG_FATALF(_logger, "Discard socket close failed. sessionId={}, connectionId={}, errorCode={}", _sessionId, _connectionId, errorCode);

						std::terminate();
					}
				}
			}

			needFinalize = FinishDisconnectProcessingLocked();
		}

		if (needFinalize)
		{
			FinalizeDisconnect();
		}
	}

	bool Session::FinishDisconnectProcessingLocked()
	{
		if (_disconnectState != IoState::Processing ||
			_connectState.load() != ConnectState::Disconnecting)
		{
			ASSERT(false &&
				"Invalid disconnect processing completion state.");

			std::terminate();
		}

		// Disconnect Event의 Session 참조 해제.
		_disconnectEvent.SetOwner(nullptr);

		// 연결 종료 상태 전환.
		_connectState.store(ConnectState::Disconnected);

		// Processing -> Idle.
		_disconnectState = IoState::Idle;

		// 동일한 Lock 범위에서 Finalize 권한 획득 시도.
		return TryBeginFinalizeLocked();
	}

	void Session::AbortSocketForDisconnect()
	{
		SOCKET socketToClose = INVALID_SOCKET;

		{
			lock_guard<mutex> guard(_lock);

			// DisConnect 처리 권한 검사.
			if (_disconnectState != IoState::Processing ||
				_connectState.load() != ConnectState::Disconnecting)
			{
				ASSERT(false && "Invalid socket abort state.");

				std::terminate();
			}

			_socketReusable = false;

			socketToClose = std::exchange(_clientSocket, INVALID_SOCKET);
		}

		if (!SocketUtils::CloseSocket(socketToClose))
		{
			const int errorCode = WSAGetLastError();
			const auto sessionId = GetSessionId();
			const auto connectionId = GetConnectionId();

			SERVER_LOG_FATALF(_logger, "Socket abort failed. SessionId={}, ConnectionId={}, Socket={}, ErrorCode={}", sessionId, connectionId, socketToClose, errorCode);

			std::terminate();
		}
	}

	bool Session::TryBeginFinalizeLocked() noexcept
	{
		if (_sessionState != SessionState::Active)
			return false;

		// 현재 연결에 대한 명시적인 종료 요청이 있어야 한다.
		if (!_finalizeRequested)
			return false;

		if (!IsQuiescentLocked()) {
			return false;
		}

		return TryTransitionStateLocked(SessionState::Finalizing);
	}

	void Session::FinalizeDisconnect()
	{
		bool socketReusable = false;

		{
			lock_guard<mutex> guard(_lock);

			if (_sessionState != SessionState::Finalizing ||
				!_finalizeRequested ||
				!IsQuiescentLocked())
			{
				ASSERT(false && "Invalid session finalization state.");
				std::terminate();
			}

			socketReusable = _socketReusable && _disconnectPolicy == DisconnectPolicy::Recycle && _clientSocket != INVALID_SOCKET;
		}

		auto self = GetSessionRef();
		auto service = GetService();

		try
		{
			OnDisconnected();
		}
		catch (const std::exception& e)
		{
			SERVER_LOG_ERRORF(_logger, "Exception in OnDisconnected. sessionId={}, connectionId={}, what={}", GetSessionId(), GetConnectionId(), e.what());
			socketReusable = false;
		}
		catch (...)
		{
			SERVER_LOG_ERRORF(_logger, "Unknown exception in OnDisconnected. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());
			socketReusable = false;
		}

		if (!service)
		{
			SERVER_LOG_DEBUGF(_logger, "Closing session. sessionId={}, connectionId={}, reason=Service unavailable", GetSessionId(), GetConnectionId());

			CloseSocket();
			return;
		}

		// 소켓 재사용이 보장되지않은 세션은 재사용하지 않는다.
		if (socketReusable == false)
		{
			SERVER_LOG_DEBUGF(_logger, "Discarding session. sessionId={}, connectionId={}, reason=Socket not reusable", GetSessionId(), GetConnectionId());

			service->CleanupSession(self, Service::SessionCleanupPolicy::Discard);
			return;
		}

		if (ResetForReuse() == false)
		{
			SERVER_LOG_ERRORF(_logger, "Discarding session. sessionId={}, connectionId={}, reason=ResetForReuse failed", GetSessionId(), GetConnectionId());

			service->CleanupSession(self, Service::SessionCleanupPolicy::Discard);
			return;
		}

		SERVER_LOG_DEBUGF(_logger, "Releasing reusable session. sessionId={}, connectionId={}", GetSessionId(), GetConnectionId());

		// Session을 풀로 반환. 이후로는 연결 상태에 접근하지 말 것.
		service->CleanupSession(self, Service::SessionCleanupPolicy::Recycle);
	}

	bool Session::IsValidTransition(SessionState current, SessionState next) noexcept
	{
		switch (current)
		{
		case SessionState::Inactive:
			return next == SessionState::Active ||
				next == SessionState::Closed;

		case SessionState::Active:
			return next == SessionState::Finalizing ||
				next == SessionState::Closed;

		case SessionState::Finalizing:
			return next == SessionState::Pooled ||
				next == SessionState::Closed;

		case SessionState::Pooled:
			return next == SessionState::Active ||
				next == SessionState::Closed;

		case SessionState::Closed:
			return false;
		}

		return false;
	}

	bool Session::TryTransitionStateLocked(SessionState next) noexcept
	{
		if (!IsValidTransition(_sessionState, next))
			return false;

		_sessionState = next;
		return true;
	}

	// 종료되어 이미 정리된 세션의 소켓 닫기
	void Session::CloseSocket() noexcept
	{
		SOCKET socketToClose = INVALID_SOCKET;

		{
			lock_guard<mutex> guard(_lock);

			if (_sessionState == SessionState::Closed)
				return;

			if (!IsQuiescentLocked())
			{
				SERVER_LOG_FATALF(_logger, "Closing session with active I/O. sessionId={}, connectionId={}", _sessionId, _connectionId);

				std::terminate();
			}

			if (!TryTransitionStateLocked(SessionState::Closed))
			{
				SERVER_LOG_FATALF(_logger, "Invalid session close state. sessionId={}, connectionId={}", _sessionId, _connectionId);

				std::terminate();
			}

			_socketReusable = false;

			socketToClose = std::exchange(_clientSocket, INVALID_SOCKET);
			_service.reset();
		}

		if (socketToClose == INVALID_SOCKET) {
			return;
		}
		
		if (!SocketUtils::CloseSocket(socketToClose)) {
			int errorCode = WSAGetLastError();

			SERVER_LOG_FATALF(_logger, "CloseSocket failed. sessionId={}, connectionId={}, Socket={} errorCode={}", GetSessionId(), GetConnectionId(), socketToClose, errorCode);

			std::terminate();
		}
	}

	bool Session::ResetForReuse()
	{
		lock_guard<mutex> guard(_lock);

		if (_sessionState != SessionState::Finalizing)
			return false;

		if (!_finalizeRequested)
			return false;

		if (!IsQuiescentLocked())
			return false;

		if (!_socketReusable ||
			_clientSocket == INVALID_SOCKET)
		{
			return false;
		}

		_connectEvent.SetOwner(nullptr);
		_disconnectEvent.SetOwner(nullptr);
		_recvEvent.SetOwner(nullptr);
		_sendEvent.SetOwner(nullptr);

		while (!_sendQueue.empty())
			_sendQueue.pop();

		_sendEvent.ClearBuffers();
		_recvBuffer.Reset();

		_netAddress = {};

		return true;
	}

	bool Session::TryChangeStateActivate()
	{
		lock_guard<mutex> guard(_lock);

		if (_sessionState != SessionState::Inactive &&
			_sessionState != SessionState::Pooled)
		{
			return false;
		}

		if (!IsQuiescentLocked())
			return false;

		if (_clientSocket == INVALID_SOCKET)
			return false;

		if (_service.expired()) {
			return false;
		}

		if (_sessionState == SessionState::Pooled &&
			!_socketReusable)
		{
			return false;
		}

		if (!TryTransitionStateLocked(SessionState::Active)) {
			return false;
		}

		// 새로운 논리적 연결의 시작.
		_finalizeRequested = false;
		_socketReusable = false;
		_disconnectPolicy = DisconnectPolicy::Recycle;

		_connectionId = GenerateConnectionId();

		return true;
	}

	bool Session::TryChangeStatePooled() {
		lock_guard<mutex> guard(_lock);

		if (_sessionState != SessionState::Finalizing)
			return false;

		if (!_finalizeRequested)
			return false;

		if (!IsQuiescentLocked())
			return false;

		if (!_socketReusable || _clientSocket == INVALID_SOCKET)
		{
			return false;
		}

		return TryTransitionStateLocked(SessionState::Pooled);
	}

	void Session::HandleError(int errorCode, const char* operation)
	{
		switch (errorCode)
		{
		case WSAECONNRESET:
		case WSAECONNABORTED: {
			SERVER_LOG_WARNF(_logger, "Connection terminated. sessionId={}, operation={}, errorCode={}", GetSessionId(), operation, errorCode);
			break;
		}
		case WSAENOTSOCK:
		case WSAEINVAL:
			SERVER_LOG_ERRORF(_logger, "Socket operation failed. sessionId={},operation={}, errorCode={}", GetSessionId(), operation, errorCode);
			break;

		default:
			SERVER_LOG_ERRORF(_logger, "Socket operation failed. sessionId={},operation={}, errorCode={}", GetSessionId(), operation, errorCode);
			break;
		}
	}

	UINT64 Session::GenerateSessionId() noexcept
	{
		UINT64 current =_nextSessionId.load(std::memory_order_relaxed);

		while (true)
		{
			if (current == (std::numeric_limits<UINT64>::max)())
			{
				ASSERT(false && "Session ID exhausted.");

				std::terminate();
			}

			if (_nextSessionId.compare_exchange_weak(current,
													current + 1,
													std::memory_order_relaxed,
													std::memory_order_relaxed))
			{
				return current;
			}
		}
	}

	UINT64 Session::GenerateConnectionId() noexcept
	{
		UINT64 current = _nextConnectionId.load(std::memory_order_relaxed);

		while (true)
		{
			if (current == (std::numeric_limits<UINT64>::max)())
			{
				ASSERT(false && "Session ID exhausted.");

				std::terminate();
			}

			if (_nextConnectionId.compare_exchange_weak(current,
														current + 1,
														std::memory_order_relaxed,
														std::memory_order_relaxed))
			{
				return current;
			}
		}
	}
}