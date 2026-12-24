#pragma once

#include "framework.h"
#include <string>

namespace ServerCore
{
	class NetAddress
	{
	public:
		NetAddress() = default;
		NetAddress(SOCKADDR_IN sockAddr);
		NetAddress(std::wstring ip);
		NetAddress(ushort port);
		NetAddress(std::wstring ip, ushort port);

		SOCKADDR_IN& GetSockAddr() { return _sockAddr; }
		const std::wstring GetIpAddress() const;
		ushort GetPort() const { return ntohs(_sockAddr.sin_port); }

	public:
		static IN_ADDR ip2Address(const WCHAR* ip);

	private:
		SOCKADDR_IN _sockAddr = {};
	};
} // namespace ServerCore