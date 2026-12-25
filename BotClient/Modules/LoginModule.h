#pragma once

#include "BotModule.h"
#include "game_protocol.pb.h"

#include <cstdint>

namespace Bot
{
// 게임 서버 로그인. 성공하면 BotFlow::OnLoggedIn.
class LoginModule : public BotModule
{
public:
    explicit LoginModule(BotContext& bot);

    static void RegisterPackets(BotPacketRouter& router);

    void LogIn();
    void OnResLogIn(const protocol::ResLogIn& packet);

    std::uint64_t GetAccountId() const { return _accountId; }

private:
    const std::uint64_t _accountId;
};
} // namespace Bot
