#include "pch.h"
#include "SocketUtils.h"
#include "NetAddress.h"

#include <exception>

namespace ServerCore
{
	namespace {
		template<typename T>
		static inline bool SetSocketOpt(SOCKET socket, int level, int optName, const T optval)
		{
			return SOCKET_ERROR != setsockopt(socket, level, optName, reinterpret_cast<const char*>(&optval), sizeof(T));
		}
	}

	LPFN_CONNECTEX		SocketUtils::ConnectEx = nullptr;
	LPFN_DISCONNECTEX	SocketUtils::DisconnectEx = nullptr;
	LPFN_ACCEPTEX		SocketUtils::AcceptEx = nullptr;

	bool SocketUtils::_initialized = false;

	// WSAStartup 및 Winsock 확장함수 포인터를 가져오므로 프로그램 시작 직후 1회만 호출할 것.
	[[nodiscard]]
	bool SocketUtils::Init() noexcept
	{
		if(_initialized) {
			return true;
		}

		WSAData wsaData{};
		int result = WSAStartup(MAKEWORD(2, 2), &wsaData );
		if (result != 0) {
			WSASetLastError(result);
			return false;
		}

		const auto failInit = [](int errorCode) noexcept
			{
				if (WSACleanup() == SOCKET_ERROR)
					std::terminate();

				WSASetLastError(errorCode);
				return false;
			};

		if (wsaData.wVersion != MAKEWORD(2, 2))
			return failInit(WSAVERNOTSUPPORTED);

		// 확장 Winsock 함수 포인터 가져오기
		SOCKET dummy = CreateSocket();

		if (dummy == INVALID_SOCKET) {
			return failInit(WSAGetLastError());
		}

		LPFN_CONNECTEX connectEx = nullptr;
		LPFN_DISCONNECTEX disconnectEx = nullptr;
		LPFN_ACCEPTEX acceptEx = nullptr;

		const bool bindResult = BindWindowsFunction(dummy, WSAID_CONNECTEX, reinterpret_cast<LPVOID*>(&connectEx), sizeof(connectEx)) &&
			BindWindowsFunction(dummy, WSAID_DISCONNECTEX, reinterpret_cast<LPVOID*>(&disconnectEx), sizeof(disconnectEx)) &&
			BindWindowsFunction(dummy, WSAID_ACCEPTEX, reinterpret_cast<LPVOID*>(&acceptEx), sizeof(acceptEx));

		int errorCode = bindResult ? 0 : WSAGetLastError();

		if(!CloseSocket(dummy)) {
			std::terminate();
		}

		if(!bindResult) {
			return failInit(errorCode);
		}

		if (!connectEx || !disconnectEx || !acceptEx) {
			return failInit(WSAEFAULT);
		}

		ConnectEx = connectEx;
		DisconnectEx = disconnectEx;
		AcceptEx = acceptEx;

		_initialized = true;

		return true;
	}

	[[nodiscard]]
	bool SocketUtils::Clear() noexcept
	{
		if (!_initialized)
			return true;

		if (::WSACleanup() == SOCKET_ERROR)
			return false;

		ConnectEx = nullptr;
		DisconnectEx = nullptr;
		AcceptEx = nullptr;

		_initialized = false;

		return true;
	}

	SOCKET SocketUtils::CreateSocket() noexcept
	{
		return WSASocketW(
			AF_INET,
			SOCK_STREAM,
			IPPROTO_TCP,
			NULL,
			0,
			WSA_FLAG_OVERLAPPED);
	}

	bool SocketUtils::SetLinger(SOCKET socket, ushort onoff, ushort linger) noexcept
	{
		LINGER option = {};
		option.l_onoff = onoff;
		option.l_linger = linger;
		return SetSocketOpt(socket, SOL_SOCKET, SO_LINGER, option);
	}

	bool SocketUtils::SetReuseAddress(SOCKET socket, BOOL flag) noexcept
	{
		return SetSocketOpt(socket, SOL_SOCKET, SO_REUSEADDR, flag);
	}

	bool SocketUtils::SetExclusiveAddress(SOCKET socket, BOOL flag) noexcept
	{
		return SetSocketOpt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, flag);
	}

	bool SocketUtils::SetRecvBufferSize(SOCKET socket, int size) noexcept
	{
		return SetSocketOpt(socket, SOL_SOCKET, SO_RCVBUF, size);
	}

	bool SocketUtils::SetSendBufferSize(SOCKET socket, int size) noexcept
	{
		return SetSocketOpt(socket, SOL_SOCKET, SO_SNDBUF, size);
	}

	bool SocketUtils::SetTcpNoDelay(SOCKET socket, BOOL flag) noexcept
	{
		return SetSocketOpt(socket, IPPROTO_TCP, TCP_NODELAY, flag);
	}

	bool SocketUtils::SetUpdateConnectSocketContext(SOCKET sock) noexcept
	{
		return setsockopt(sock, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, nullptr, 0) != SOCKET_ERROR;
	}

	bool SocketUtils::SetUpdateAcceptSocketContext(SOCKET clientSocket, SOCKET listenSocket) noexcept
	{
		return SetSocketOpt(clientSocket, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT, listenSocket);
	}

	bool SocketUtils::Bind(SOCKET socket, NetAddress netAddress)
	{
		return bind(socket, reinterpret_cast<const SOCKADDR*>(&netAddress.GetSockAddr()), sizeof(SOCKADDR_IN)) != SOCKET_ERROR;
	}

	bool SocketUtils::BindAnyAddress(SOCKET socket, ushort port)
	{
		SOCKADDR_IN address{};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_ANY);
		address.sin_port = htons(port);

		return Bind(socket, address);
	}

	bool SocketUtils::Listen(SOCKET socket, int backlog) noexcept
	{
		return SOCKET_ERROR != listen(socket, backlog);
	}

	[[nodiscard]]
	bool SocketUtils::CloseSocket(SOCKET& socket) noexcept
	{
		if(socket == INVALID_SOCKET) {
			return true;
		}

		if(closesocket(socket) == SOCKET_ERROR) {
			return false;
		}

		socket = INVALID_SOCKET;

		return true;
	}

	bool SocketUtils::BindWindowsFunction(SOCKET socket, GUID guid, LPVOID* fn, DWORD functionSize) noexcept
	{
		DWORD bytes = 0;
		if (SOCKET_ERROR == WSAIoctl(socket, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid), fn, functionSize, OUT & bytes, NULL, NULL)) {
			return false;
		}

		if (bytes != functionSize)
		{
			WSASetLastError(WSAEFAULT);
			return false;
		}


		return true;
	}
}