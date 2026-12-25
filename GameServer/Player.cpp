#include "Player.h"

#include "Session.h"

using namespace ServerCore;

namespace GameServer {
    Player::Player(const SessionRef& session, std::uint64_t connectionId)
        : _id(GenerateId()), _session(session), _connectionId(connectionId)
    {
        // 초기 능력치. TODO : 데이터 테이블/DB에서 읽기
        _stat = Stat{.hp = 100, .maxHp = 100, .speed = 5.0f};
    
        // 초기 위치: 원점, 오른쪽을 바라봄
        _transform = Transform{.position = {0.0f, 0.0f}, .yaw = 0.0f};
    }
    
    bool Player::Send(SendBufferRef buffer) const
    {
        const auto session = _session.lock();
        if (session == nullptr)
            return false;
    
        return session->TrySend(_connectionId, std::move(buffer));
    }
    
    std::uint64_t Player::GenerateId()
    {
        // 임시 id.
        // TODO : 로그인/DB가 생기면 계정 기반 id로 바뀐다
        static std::atomic<std::uint64_t> nextId{1};
        return nextId.fetch_add(1);
        }
}
