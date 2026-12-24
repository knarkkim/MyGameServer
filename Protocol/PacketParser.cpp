#include "PacketParser.h"

#include "PacketHeader.h"

#include <cstring>

namespace protocol
{
bool PacketParser::Split(const char* data, int len, PacketView& out)
{
    if (data == nullptr || len < static_cast<int>(sizeof(CoreLib::PacketHeader)))
        return false;

    CoreLib::PacketHeader header{};
    std::memcpy(&header, data, sizeof(header));

    if (header._size != len)
        return false;

    out.id = static_cast<PacketId>(header._id);
    out.payload = data + sizeof(header);
    out.payloadSize = len - static_cast<int>(sizeof(header));
    return true;
}

bool PacketParser::Parse(const PacketView& packet, google::protobuf::MessageLite& out)
{
    return out.ParseFromArray(packet.payload, packet.payloadSize);
}
} // namespace protocol
