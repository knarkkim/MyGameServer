#pragma once

#include "GameTypes.h"
#include "Types.h"

#include <atomic>
#include <cstdint>
#include <memory>

// 게임 안의 플레이어. 연결(Session) 하나당 접속할 때 하나씩 만들어진다.
//
// Session은 풀에서 재사용되므로 Player는 "만들어질 때의 연결"을 기억한다:
//   - Session은 weak_ptr로만 잡는다 (Room -> Player -> Session 으로 Session을 붙잡지 않도록)
//   - 보낼 때는 TrySend(connectionId)로, 이미 끊기고 재사용된 연결이면 보내지 않는다
//
// 상태(위치/방향 Transform, 능력치 Stat)는 그 Player가 속한 Room의 Job 안에서만 읽고 쓴다 -> lock 없음.

namespace GameServer {
        class Player
        {
        public:
            Player(const ServerCore::SessionRef& session, std::uint64_t connectionId);
        
            Player(const Player&) = delete;
            Player& operator=(const Player&) = delete;
        
            std::uint64_t GetId() const { return _id; }
        
            // 이 플레이어의 연결로 전송. 연결이 끊겼거나 다른 연결로 재사용됐으면 false
            bool Send(ServerCore::SendBufferRef buffer) const;
        
            // ---- Room Job 안에서만 호출 ----
            const Transform& GetTransform() const { return _transform; }
            Transform& MutableTransform() { return _transform; }
        
            const Stat& GetStat() const { return _stat; }
            Stat& MutableStat() { return _stat; }
        
        private:
            static std::uint64_t GenerateId();
        
            const std::uint64_t _id;
            const std::weak_ptr<ServerCore::Session> _session;
            const std::uint64_t _connectionId;
        
            // 게임 로직용 자체 타입. 패킷으로 보낼 때는 ProtoConvert.h의 ToProto로 변환
            Transform _transform;
            Stat _stat;
        };
        
        using PlayerRef = std::shared_ptr<Player>;
}
