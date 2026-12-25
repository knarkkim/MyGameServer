#include "BotFlow.h"

#include "BotContext.h"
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

void BotFlow::OnGameEnded()
{
    _bot.Complete();
}
} // namespace Bot
