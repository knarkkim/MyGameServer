#pragma once

#include "BotContext.h"
#include "PacketParser.h"

#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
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

    // filter가 true인 패킷만 봇 Job으로 넘긴다. 나머지는 파싱만 하고 버린다 (Job을 만들지 않는다).
    // filter는 IOCP 워커에서 불리므로 어느 스레드에서 읽어도 되는 값(atomic)만 쓴다.
    //   router.On(protocol::NTF_PLAYER_ATTACK, &CombatModule::OnNtfPlayerAttack, &CombatModule::IsAttackAboutMe);
    template <typename TModule, typename TMessage>
    void On(protocol::PacketId id, void (TModule::*handler)(const TMessage&),
        bool (*filter)(BotContext&, const TMessage&));

    // 최신 하나만 의미 있는 패킷 (NtfWorldSnapshot처럼 새 패킷이 이전 것을 완전히 대체).
    // 봇 처리가 밀리면 중간 패킷은 파싱도 하지 않고 최신 것으로 대체한다. 파싱은 봇 Job에서 하고,
    // 깨진 패킷이면 그 봇을 실패 처리한다 (Job에서는 Malformed를 돌려줄 수 없으므로)
    template <typename TModule, typename TMessage>
    void OnLatest(protocol::PacketId id, void (TModule::*handler)(const TMessage&));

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
    On<TModule, TMessage>(id, handler, nullptr);
}

template <typename TModule, typename TMessage>
void BotPacketRouter::On(protocol::PacketId id, void (TModule::*handler)(const TMessage&),
    bool (*filter)(BotContext&, const TMessage&))
{
    _handlers[static_cast<int>(id)] = [handler, filter](const BotContextRef& bot, std::uint64_t connectionId,
                                          const protocol::PacketView& packet) {
        TMessage parsed;
        if (!protocol::PacketParser::Parse(packet, parsed))
            return false;
        if (filter != nullptr && !filter(*bot, parsed))
            return true; // 봇이 쓰지 않는 패킷: Job을 만들지 않는다

        // 수신 버퍼는 콜백이 끝나면 재사용되므로 파싱한 메시지를 소유한 채로 넘긴다
        auto message = std::make_shared<TMessage>(std::move(parsed));
        bot->PostToModule<TModule>(connectionId, [handler, message](TModule& module) { (module.*handler)(*message); });
        return true;
    };
}

template <typename TModule, typename TMessage>
void BotPacketRouter::OnLatest(protocol::PacketId id, void (TModule::*handler)(const TMessage&))
{
    _handlers[static_cast<int>(id)] = [handler, id](const BotContextRef& bot, std::uint64_t connectionId,
                                          const protocol::PacketView& packet) {
        bot->PostLatestToModule<TModule>(static_cast<int>(id), connectionId, packet.payload, packet.payloadSize,
            [handler, id](BotContext& self, TModule& module, std::string_view payload) {
                TMessage message;
                const protocol::PacketView view{id, payload.data(), static_cast<int>(payload.size())};
                if (!protocol::PacketParser::Parse(view, message))
                {
                    self.Fail(std::format("malformed packet. id={}", protocol::PacketId_Name(id)));
                    return;
                }
                (module.*handler)(message);
            });
        return true;
    };
}
} // namespace Bot
