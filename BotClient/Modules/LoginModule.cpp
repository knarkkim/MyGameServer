#include "LoginModule.h"

#include "BotContext.h"
#include "BotPacketRouter.h"
#include "CoreMacro.h"
#include "ReturnCode.h"

#include <format>

using namespace ServerCore;

namespace Bot
{
LoginModule::LoginModule(BotContext& bot)
    : BotModule(bot), _accountId(bot.Config().accountIdBase + static_cast<std::uint64_t>(bot.GetId()))
{
}

void LoginModule::RegisterPackets(BotPacketRouter& router)
{
    router.On(protocol::RES_LOG_IN, &LoginModule::OnResLogIn);
}

void LoginModule::LogIn()
{
    protocol::ReqLogIn req;
    req.set_account_id(_accountId);

    if (!Bot().Connection().SendImmediately(protocol::REQ_LOG_IN, req))
    {
        Bot().Fail("ReqLogIn send failed");
        return;
    }
    Bot().ChangeState(BotState::LoggingIn, Bot().Config().timeouts.login);
}

void LoginModule::OnResLogIn(const protocol::ResLogIn& packet)
{
    if (Bot().GetState() != BotState::LoggingIn)
    {
        SERVER_LOG_WARNF(Bot().Log(), "[Bot {}] unexpected ResLogIn. state={}", Bot().GetId(), ToString(Bot().GetState()));
        return;
    }

    if (packet.return_code() != ReturnCode::OK)
    {
        Bot().Fail(std::format("login rejected (return_code={})", packet.return_code()));
        return;
    }

    SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] logged in. account={}", Bot().GetId(), _accountId);
    Bot().ChangeState(BotState::LoggedIn);
    Bot().Flow().OnLoggedIn();
}
} // namespace Bot
