#pragma once

#include "PacketParser.h"
#include "Types.h"

#include <functional>
#include <unordered_map>
#include <utility>

namespace protocol
{
// PacketId -> 처리 함수 테이블.
// Register는 시작 시점(Service Start 전)에만 호출한다. 이후 Dispatch는 여러 워커에서 동시에 읽기만 한다.
class PacketHandler
{
public:
    using RawHandler = std::function<bool(const ServerCore::SessionRef&, const PacketView&)>;

    // 사용 예: handler.Register<Ping>(PING, [](const SessionRef& s, const Ping& msg) { ...; return true; });
    template <typename TMessage, typename Func>
    void Register(PacketId id, Func&& func)
    {
        _handlers[static_cast<int>(id)] =
            [func = std::forward<Func>(func)](const ServerCore::SessionRef& session, const PacketView& packet) {
                TMessage message;
                if (!PacketParser::Parse(packet, message))
                    return false;
                return func(session, message);
            };
    }

    // 패킷 하나 처리. 헤더 불일치 / 미등록 id / 파싱 실패 / 핸들러 false -> false
    // false면 호출하는 쪽(Session::OnRecv)에서 연결을 끊을지 판단한다.
    bool Dispatch(const ServerCore::SessionRef& session, const char* data, int len) const;

private:
    std::unordered_map<int, RawHandler> _handlers;
};
} // namespace protocol
