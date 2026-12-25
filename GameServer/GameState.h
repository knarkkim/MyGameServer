#pragma once

#include <cstdint>

namespace GameServer {
    enum class GameState : std::uint8_t
    {
        Ready,     // 플레이어 입장 대기
        Countdown, // 시작 전 카운트다운
        Playing,   // 게임 진행 중
        Finished   // 게임 종료
    };

    inline const char* ToString(GameState state)
    {
        switch (state)
        {
        case GameState::Ready:     return "Ready";
        case GameState::Countdown: return "Countdown";
        case GameState::Playing:   return "Playing";
        case GameState::Finished:  return "Finished";
        default:                   return "Unknown";
        }
    }

    // 허용된 전이만 true. 여기에 없는 전이는 버그로 보고 거부한다.
    inline bool IsValidTransition(GameState from, GameState to)
    {
        switch (from)
        {
        case GameState::Ready:     return to == GameState::Countdown;
        case GameState::Countdown: return to == GameState::Playing;
        case GameState::Playing:   return to == GameState::Finished;
        case GameState::Finished:  return false;
        default:                   return false;
        }
    }
}

