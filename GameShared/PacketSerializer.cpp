#include "PacketSerializer.h"

#include "PacketHeader.h"
#include "SendBuffer.h"

#include <cstring>
#include <memory>

namespace protocol
{
ServerCore::SendBufferRef PacketSerializer::Serialize(PacketId id, const google::protobuf::MessageLite& message)
{
    const size_t payloadSize = message.ByteSizeLong();
    if (payloadSize > CoreLib::MAX_PAYLOAD_SIZE)
        return nullptr;

    const auto packetSize = static_cast<uint16_t>(sizeof(CoreLib::PacketHeader) + payloadSize);

    auto buffer = std::make_shared<ServerCore::SendBuffer>(packetSize);
    BYTE* dest = buffer->WritePos();
    if (dest == nullptr)
        return nullptr;

    const CoreLib::PacketHeader header{packetSize, static_cast<uint16_t>(id)};
    std::memcpy(dest, &header, sizeof(header));

    // payload는 헤더 바로 뒤에 직접 직렬화한다(중간 복사 없음)
    if (!message.SerializeToArray(dest + sizeof(header), static_cast<int>(payloadSize)))
        return nullptr;

    if (!buffer->Close(packetSize))
        return nullptr;

    return buffer;
}
} // namespace protocol
