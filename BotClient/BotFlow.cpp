#include "BotFlow.h"

#include "BotContext.h"
#include "Modules/CombatModule.h"
#include "Modules/LoginModule.h"
#include "Modules/RoomModule.h"

namespace Bot
{
void BotFlow::OnConnected()
{
    _bot.Get<LoginModule>().LogIn();
}

void BotFlow::OnLoggedIn()
{
    _bot.Get<RoomModule>().Enter();
}

void BotFlow::OnGameStarted(const protocol::NtfGameStart& packet)
{
    _bot.Get<CombatModule>().Start(packet);
}

void BotFlow::OnGameEnded(const protocol::NtfGameEnd& packet)
{
    _bot.Get<CombatModule>().VerifyResult(packet);
    _bot.Get<CombatModule>().Stop();
    _bot.Complete();
}
} // namespace Bot
