#pragma once

#include "GameRule.h"
#include "GameState.h"
#include "game_protocol.pb.h"

// 서버 내부 enum(scoped) -> proto enum 변환. 패킷을 만드는 곳에서만 include한다.
namespace GameServer
{
    inline protocol::Team ToProto(Team team)
    {
        switch (team)
        {
        case Team::Blue: return protocol::TEAM_BLUE;
        case Team::Red:  return protocol::TEAM_RED;
        default:         return protocol::TEAM_NONE;
        }
    }

    inline protocol::GameState ToProto(GameState state)
    {
        switch (state)
        {
        case GameState::Ready:     return protocol::GAME_STATE_READY;
        case GameState::Countdown: return protocol::GAME_STATE_COUNTDOWN;
        case GameState::Playing:   return protocol::GAME_STATE_PLAYING;
        case GameState::Finished:  return protocol::GAME_STATE_FINISHED;
        default:                   return protocol::GAME_STATE_NONE;
        }
    }

    inline protocol::GameEndReason ToProto(EndReason reason)
    {
        switch (reason)
        {
        case EndReason::TargetKills: return protocol::END_REASON_TARGET_KILLS;
        case EndReason::TimeUp:      return protocol::END_REASON_TIME_UP;
        case EndReason::Surrender:   return protocol::END_REASON_SURRENDER;
        case EndReason::Invalidated: return protocol::END_REASON_INVALIDATED;
        default:                     return protocol::END_REASON_UNDEFINED;
        }
    }
} // namespace GameServer
