#pragma once

#include "IMetrics.h"
#include "Types.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

// 네트워크 계측: 보낸 패킷 수 / 바이트 (패킷 종류별), 연결된 세션 수.
namespace GameServer
{
    // 서버가 보내는 패킷을 종류별로 센다. 송신 큐에 넣는 시점(Send / TrySend 성공)에 센다.
    //   gameserver_sent_packets_total{packet="NTF_WORLD_SNAPSHOT"}
    //   gameserver_sent_bytes_total{packet="NTF_WORLD_SNAPSHOT"}   (헤더 포함 패킷 크기)
    // 브로드캐스트는 받는 사람 수만큼 센다 (같은 SendBuffer를 여러 명에게 보내도 전송은 그 수만큼 일어난다).
    //
    // 패킷 종류(PacketId)별 카운터는 생성자에서 전부 만들어 두고 이후에는 읽기만 한다 -> 여러 스레드에서 lock 없이 Count.
    class SendMetrics
    {
    public:
        explicit SendMetrics(MetricsLib::IMetrics& metrics);

        void Count(const ServerCore::SendBuffer& buffer) const;

    private:
        struct Counters
        {
            MetricsLib::CounterRef packets;
            MetricsLib::CounterRef bytes;
        };

        std::unordered_map<std::uint16_t, Counters> _byId; // key: PacketId
        Counters _unknown;                                  // PacketId에 없는 id
    };

    using SendMetricsRef = std::shared_ptr<const SendMetrics>;

    // GameSession(과 그 User)이 쓰는 계측 핸들. main에서 만들어 세션 팩토리로 넘긴다
    struct SessionInstruments
    {
        SendMetricsRef send;           // 비어 있으면 세지 않는다
        MetricsLib::GaugeRef sessions; // 연결된 세션 수 (OnConnected +1, OnDisconnected -1)
        MetricsLib::CounterRef sendCompletions; // 완료된 WSASend 호출 수
    };
}
