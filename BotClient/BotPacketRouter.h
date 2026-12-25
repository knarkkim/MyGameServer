#pragma once

#include "BotContext.h"
#include "PacketParser.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace Bot
{
// 받은 패킷 -> 담당 모듈의 핸들러.
//
// 파싱은 IOCP 워커에서 하고, 파싱한 메시지를 그 봇의 Job으로 넘겨 모듈 핸들러를 부른다.
// 메시지를 통째로 넘기므로 패킷마다 따로 이벤트 구조체를 만들 필요가 없다.
//
// On은 시작 시점(봇 생성 전)에만 호출한다. 이후 Dispatch는 여러 워커에서 동시에 읽기만 한다.
class BotPacketRouter
{
public:
    enum class DispatchResult
    {
        Handled,
        Unhandled, // 봇이 처리하지 않는 패킷. 서버에 새 패킷이 생겨도 봇이 끊기지 않도록 무시한다
        Malformed  // 헤더 / payload가 깨짐 -> 연결을 끊는다
    };

    // 사용 예 (모듈의 RegisterPackets에서):
    //   router.On(protocol::RES_LOG_IN, &LoginModule::OnResLogIn);
    template <typename TModule, typename TMessage>
    void On(protocol::PacketId id, void (TModule::*handler)(const TMessage&));

    DispatchResult Dispatch(const BotContextRef& bot, std::uint64_t connectionId, const char* data, int len) const;

private:
    using RawHandler = std::function<bool(const BotContextRef&, std::uint64_t, const protocol::PacketView&)>;

    void WarnUnhandledOnce(const BotContextRef& bot, protocol::PacketId id) const;

    std::unordered_map<int, RawHandler> _handlers;

    mutable std::mutex _warnedLock;
    mutable std::unordered_set<int> _warnedIds;
};

using BotPacketRouterRef = std::shared_ptr<const BotPacketRouter>;

// 모든 모듈의 패킷을 등록한 라우터 (BotModules.cpp)
BotPacketRouterRef CreateBotPacketRouter();

template <typename TModule, typename TMessage>
void BotPacketRouter::On(protocol::PacketId id, void (TModule::*handler)(const TMessage&))
{
    _handlers[static_cast<int>(id)] = [handler](const BotContextRef& bot, std::uint64_t connectionId,
                                          const protocol::PacketView& packet) {
        // 수신 버퍼는 콜백이 끝나면 재사용되므로 파싱한 메시지를 소유한 채로 넘긴다
        auto message = std::make_shared<TMessage>();
        if (!protocol::PacketParser::Parse(packet, *message))
            return false;

        bot->PostToModule<TModule>(connectionId, [handler, message](TModule& module) { (module.*handler)(*message); });
        return true;
    };
}
} // namespace Bot
