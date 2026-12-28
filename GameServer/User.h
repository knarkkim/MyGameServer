#pragma once

#include "NetworkMetrics.h"
#include "Types.h"

#include <atomic>
#include <cstdint>
#include <memory>

// 로그인한 사용자. 로그인에 성공하면 만들어지고, 연결이 끊기면 버려진다.
//
// Session은 풀에서 재사용되므로 User는 "로그인한 연결"을 기억한다:
//   - Session은 weak_ptr로만 잡는다 (Room -> Player -> User -> Session 으로 Session을 붙잡지 않도록)
//   - 보낼 때는 TrySend(connectionId)로, 이미 끊기고 재사용된 연결이면 보내지 않는다
// id/계정/연결은 생성 이후 바뀌지 않는다(const). 현재 방 캐시만 바뀌며 atomic으로 보호한다.
namespace GameServer
{
    class Room;

    class User
    {
    public:
        User(const ServerCore::SessionRef& session, std::uint64_t connectionId, std::uint64_t accountId,
            SendMetricsRef sendMetrics = nullptr);

        User(const User&) = delete;
        User& operator=(const User&) = delete;

        // 로그인(연결)마다 새로 발급되는 id. Room과 LoginManager는 이 값으로 구분한다.
        // 같은 계정이 다시 접속하면 accountId는 같고 이 값은 다르다 (중복 로그인 처리에 필요)
        std::uint64_t GetId() const { return _id; }
        std::uint64_t GetAccountId() const { return _accountId; }

        // 이 사용자의 연결로 전송. 연결이 끊겼거나 다른 연결로 재사용됐으면 false
        bool Send(ServerCore::SendBufferRef buffer) const;
        bool SendImmediately(ServerCore::SendBufferRef buffer) const;

        // 현재 들어가 있는 방 (인게임 패킷 라우팅용 캐시).
        // Room이 입장/퇴장 시 Room Job에서 쓰고, 패킷 핸들러가 IOCP 스레드에서 읽는다 -> atomic.
        // 읽은 값은 그 순간의 사본이므로, Room은 받은 요청의 userId가 정말 방에 있는지 다시 확인한다.
        void SetRoom(std::weak_ptr<Room> room) { _room.store(std::move(room)); }
        std::weak_ptr<Room> GetRoom() const { return _room.load(); }

    private:
        static std::uint64_t GenerateId();

        const std::uint64_t _id;
        const std::weak_ptr<ServerCore::Session> _session;
        const std::uint64_t _connectionId;
        const std::uint64_t _accountId;
        const SendMetricsRef _sendMetrics; // 보낸 패킷 수 / 바이트 (비어 있으면 세지 않는다)

        std::atomic<std::weak_ptr<Room>> _room;
    };

    using UserRef = std::shared_ptr<User>;
}
