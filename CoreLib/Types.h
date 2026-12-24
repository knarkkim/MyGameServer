#pragma once

#include <memory>

using BYTE		= unsigned char;
using ushort	= unsigned __int16;
using uint		= unsigned __int32;
using ulong		= unsigned __int64;

namespace ServerCore
{
#pragma region SharedPtr
	using ILoggerRef			= std::shared_ptr<class ILogger>;
	using IocpCoreRef			= std::shared_ptr<class IocpCore>;
	using IocpObjectRef			= std::shared_ptr<class IocpObject>;
	using SessionRef			= std::shared_ptr<class Session>;
	using ListenerRef			= std::shared_ptr<class Listener>;
	using ServerServiceRef		= std::shared_ptr<class ServerService>;
	using ClientServiceRef		= std::shared_ptr<class ClientService>;
	using SendBufferRef			= std::shared_ptr<class SendBuffer>;
	using SendBufferChunkRef	= std::shared_ptr<class SendBufferChunk>;
#pragma endregion
}