#include "GameModule.h"

#include "BotContext.h"
#include "BotPacketRouter.h"
#include "CoreMacro.h"
#include "RoomModule.h"

using namespace ServerCore;

namespace Bot
{
namespace
{
const char* ResultOf(protocol::Team myTeam, protocol::Team winTeam)
{
    if (winTeam == protocol::TEAM_NONE)
        return "Draw";
    return myTeam == winTeam ? "Win" : "Lose";
}
} // namespace

void GameModule::RegisterPackets(BotPacketRouter& router)
{
    router.On(protocol::NTF_GAME_START, &GameModule::OnNtfGameStart);
    router.On(protocol::NTF_GAME_END, &GameModule::OnNtfGameEnd);
}

void GameModule::OnDisconnected()
{
    _game = {};
}

void GameModule::OnNtfGameStart(const protocol::NtfGameStart& packet)
{
    if (Bot().GetState() != BotState::InRoom)
    {
        SERVER_LOG_WARNF(Bot().Log(), "[Bot {}] unexpected NtfGameStart. state={}", Bot().GetId(), ToString(Bot().GetState()));
        return;
    }

    _game.gameId = packet.game_id();
    SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] game started. game_id={}, players={}, match_time={}ms, target_kills={}",
        Bot().GetId(), _game.gameId, packet.players_size(), packet.match_time_ms(), packet.target_kills());

    Bot().ChangeState(BotState::Playing, Bot().Config().timeouts.play);
    Bot().Flow().OnGameStarted(packet);
}

void GameModule::OnNtfGameEnd(const protocol::NtfGameEnd& packet)
{
    if (Bot().GetState() != BotState::Playing || packet.game_id() != _game.gameId)
    {
        SERVER_LOG_WARNF(Bot().Log(), "[Bot {}] unexpected NtfGameEnd. game_id={}, my_game={}, state={}", Bot().GetId(),
            packet.game_id(), _game.gameId, ToString(Bot().GetState()));
        return;
    }

    const auto myTeam = Bot().Get<RoomModule>().GetTeam();
    SERVER_LOG_INFOF(Bot().Log(), "[Bot {}] game ended. game_id={}, {} (team={}, winner={}, reason={}, Blue {} : Red {}, {}ms)",
        Bot().GetId(), packet.game_id(), ResultOf(myTeam, packet.win_team()), protocol::Team_Name(myTeam),
        protocol::Team_Name(packet.win_team()), protocol::GameEndReason_Name(packet.reason()), packet.blue_score(),
        packet.red_score(), packet.play_time_ms());

    Bot().Flow().OnGameEnded(packet);
}
} // namespace Bot
