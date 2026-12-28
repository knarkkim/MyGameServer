#include "NetworkMetrics.h"

#include "PacketHeader.h"
#include "SendBuffer.h"
#include "game_protocol.pb.h"

#include <cstring>
#include <string>

namespace GameServer
{
    namespace
    {
        constexpr const char* PACKETS_NAME = "gameserver_sent_packets_total";
        constexpr const char* PACKETS_HELP = "Packets queued for send, by packet type";
        constexpr const char* BYTES_NAME = "gameserver_sent_bytes_total";
        constexpr const char* BYTES_HELP = "Bytes queued for send (header included), by packet type";
    }

    SendMetrics::SendMetrics(MetricsLib::IMetrics& metrics)
    {
        // proto의 PacketId enum을 훑어 종류마다 카운터를 만든다 (패킷을 추가해도 여기는 고칠 필요가 없다)
        const auto* descriptor = protocol::PacketId_descriptor();
        for (int i = 0; i < descriptor->value_count(); ++i)
        {
            const auto* value = descriptor->value(i);
            // protobuf 22 이상은 name()이 (absl::)string_view를 돌려준다 -> std::string으로 명시 변환
            const MetricsLib::Labels labels{{"packet", std::string(value->name())}};
            _byId[static_cast<std::uint16_t>(value->number())] = Counters{
                metrics.Counter(PACKETS_NAME, PACKETS_HELP, labels),
                metrics.Counter(BYTES_NAME, BYTES_HELP, labels),
            };
        }

        const MetricsLib::Labels unknown{{"packet", "UNKNOWN"}};
        _unknown = Counters{metrics.Counter(PACKETS_NAME, PACKETS_HELP, unknown), metrics.Counter(BYTES_NAME, BYTES_HELP, unknown)};
    }

    void SendMetrics::Count(const ServerCore::SendBuffer& buffer) const
    {
        const auto size = buffer.WriteSize();
        if (size < sizeof(CoreLib::PacketHeader))
            return;

		MetricsLib::CounterRef sendCompletions;

        CoreLib::PacketHeader header{};
        std::memcpy(&header, buffer.Data(), sizeof(header));

        const auto it = _byId.find(header._id);
        const Counters& counters = it != _byId.end() ? it->second : _unknown;
        counters.packets->Increment();
        counters.bytes->Increment(static_cast<double>(size));
    }
}
