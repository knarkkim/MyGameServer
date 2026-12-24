#pragma once

#include "framework.h"
#include "Types.h"
#include <memory>
#include <vector>
#include <string_view>

namespace ServerCore {
	using std::vector;
	using std::move;
	using std::shared_ptr;
	using std::string_view;

	#pragma region forwardDeclarations
	class SendBuffer;
	class IocpObject;
	class Session;
	#pragma endregion

	enum class EventType : BYTE
	{
		Connect,
		Disconnect,
		Accept,
		Recv,
		Send
	};

	struct IocpEvent : public OVERLAPPED {
	public:
		IocpEvent(EventType type);

	public:
		void Init();
		IocpObjectRef GetOwner() const { return _owner; }
		EventType GetEventType() const { return _eventType; }
		string_view GetEventTypeString() const;
		void SetEventType(EventType type) { _eventType = type; }
		void SetOwner(IocpObjectRef owner) { this->_owner = std::move(owner); }
		UINT64 GetGeneration() const { return _generation; }
		void SetGeneration(UINT64 generation) { _generation = generation; }

	protected:
		IocpObjectRef _owner = nullptr;

		EventType _eventType;		
		UINT64 _generation = 0; // I/O 이벤트의 generation 식별용.
	};

	struct ConnectEvent : public IocpEvent
	{
	public:
		ConnectEvent() :IocpEvent(EventType::Connect) {}
	};

	struct DisconnectEvent : public IocpEvent
	{
	public:
		DisconnectEvent() :IocpEvent(EventType::Disconnect) {}
	};

	struct AcceptEvent : public IocpEvent
	{
	public:
		AcceptEvent() :IocpEvent(EventType::Accept) {}

		const SessionRef& GetSession() const { return _session; }
		void SetSession(SessionRef session) { this->_session = session; }

	protected:
		SessionRef _session = nullptr;
	};

	struct RecvEvent : public IocpEvent
	{
	public:
		RecvEvent() :IocpEvent(EventType::Recv) {}
	};

	struct SendEvent : public IocpEvent
	{
	public:
		explicit SendEvent(size_t reservedBufferCount)
			: IocpEvent(EventType::Send)
		{
			_sendBuffers.reserve(reservedBufferCount);
		}

		bool IsBuffersEmpty() const noexcept { return _sendBuffers.empty(); }
		size_t GetBuffersCount() const noexcept { return _sendBuffers.size();}

		void AddBuffer(SendBufferRef sendBuffer);
		bool ProcessSend(int numOfBytes);
		bool BuildWsabufs(WSABUF* buffers, size_t capacity, DWORD& bufferCount) const noexcept;

		void ClearBuffers() noexcept { _sendBuffers.clear(); }

	private:
		struct SendBufferEntry
		{
			SendBufferRef buffer;
			uint offset = 0;
		};

		// Send Pipeline 처리 권한을 가진 스레드만 접근한다.
		vector<SendBufferEntry> _sendBuffers;
	};
}