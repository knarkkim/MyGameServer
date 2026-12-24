#pragma once
#include <cstdint>

namespace CoreLib
{
	constexpr uint16_t MAX_PACKET_SIZE = 65535; // Maximum size for a packet (2^16 - 1) - 4
	constexpr uint16_t MAX_PAYLOAD_SIZE = 65531; // MAX_PACKET_SIZE - 4

	struct PacketHeader
	{
		uint16_t _size;
		uint16_t _id;
	};

	static_assert(sizeof(PacketHeader) == 4);
}