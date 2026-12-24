#include "pch.h"
#include "NetAddress.h"

namespace ServerCore
{
	NetAddress::NetAddress(SOCKADDR_IN sockAddr)
		: _sockAddr(sockAddr) {
	}


	NetAddress::NetAddress(std::wstring ip) {
		memset(&_sockAddr, 0, sizeof(_sockAddr));
		_sockAddr.sin_family = AF_INET;
		_sockAddr.sin_addr = ip2Address(ip.c_str());
		_sockAddr.sin_port = 0;
	}

	NetAddress::NetAddress(ushort port) {
		memset(&_sockAddr, 0, sizeof(_sockAddr));
		_sockAddr.sin_family = AF_INET;
		_sockAddr.sin_addr.s_addr = INADDR_ANY;
		_sockAddr.sin_port = htons(port);
	}

	NetAddress::NetAddress(std::wstring ip, ushort port) {
		memset(&_sockAddr, 0, sizeof(_sockAddr));
		_sockAddr.sin_family = AF_INET;
		_sockAddr.sin_addr = ip2Address(ip.c_str());
		_sockAddr.sin_port = htons(port);
	}

	const std::wstring NetAddress::GetIpAddress() const {
		WCHAR buffer[100];
		InetNtopW(AF_INET, &_sockAddr.sin_addr, buffer, static_cast<int>(sizeof(buffer) / sizeof(buffer[0])));
		return std::wstring(buffer);
	}

	IN_ADDR NetAddress::ip2Address(const WCHAR* ip) {
		IN_ADDR address = {};
		InetPtonW(AF_INET, ip, &address);
		return address;
	}
}