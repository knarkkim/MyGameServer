#pragma once
#include "framework.h"
#include "Types.h"

namespace ServerCore {
#pragma region forwardDeclarations
	class NetAddress;
#pragma endregion

	class SocketUtils
	{
	public:
		static LPFN_CONNECTEX		ConnectEx;
		static LPFN_DISCONNECTEX	DisconnectEx;
		static LPFN_ACCEPTEX		AcceptEx;

	public:
		static bool Init() noexcept;
		static bool Clear() noexcept;

		static bool IsInitialized() noexcept { return _initialized; };

		static SOCKET CreateSocket() noexcept;

		static bool IsSocketValid(SOCKET socket) noexcept { return socket != INVALID_SOCKET; };

		static bool SetLinger(SOCKET socket, ushort onoff, ushort linger) noexcept;
		static bool SetReuseAddress(SOCKET socket, BOOL flag) noexcept;
		static bool SetExclusiveAddress(SOCKET socket, BOOL flag) noexcept;
		static bool SetRecvBufferSize(SOCKET socket, int size) noexcept;
		static bool SetSendBufferSize(SOCKET socket, int size) noexcept;
		static bool SetTcpNoDelay(SOCKET socket, BOOL flag) noexcept;
		static bool SetUpdateConnectSocketContext(SOCKET sock) noexcept;
		static bool SetUpdateAcceptSocketContext(SOCKET dest, SOCKET source) noexcept;

		static bool Bind(SOCKET socket, NetAddress netAddr);
		static bool BindAnyAddress(SOCKET socket, ushort port);
		static bool Listen(SOCKET socket, int backlog = SOMAXCONN) noexcept;
		[[nodiscard]]
		static bool CloseSocket(SOCKET& socket) noexcept;

	private:
		static bool BindWindowsFunction(SOCKET socket, GUID guid, LPVOID* fn, DWORD functionSize) noexcept;

		static bool _initialized;
	};
}