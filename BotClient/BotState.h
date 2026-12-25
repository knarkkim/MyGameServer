#pragma once

#include <cstdint>

namespace Bot
{
// 봇 하나의 진행 단계. BotContext의 Job 안에서만 바뀐다.
//
// 흐름: Connecting -> Connected -> LoggingIn -> LoggedIn -> EnteringRoom -> InRoom -> Playing -> Finished
//       어느 단계에서든 실패하면 Failed. 연결이 닫히면 마지막에 Disconnected.
//
// 새 단계를 추가할 때: 여기에 값과 ToString을 추가하고, 그 단계로 들어가는 곳에서
// ChangeState(next, 기한)으로 응답 기한을 함께 건다.
enum class BotState : std::uint8_t
{
    Connecting,   // 접속 시도 중
    Connected,    // 접속됨, 로그인 전
    LoggingIn,    // ReqLogIn 보내고 응답 대기
    LoggedIn,     // 로그인됨, 방 밖
    EnteringRoom, // ReqEnterRoom 보내고 응답 대기
    InRoom,       // 방에서 게임 시작 대기 (Ready / Countdown)
    Playing,      // 게임 중
    Finished,     // 목표까지 성공 (게임 종료 결과 받음)
    Failed,       // 실패로 끝남 (원인은 BotResult에 남는다)
    Disconnected  // 연결 종료
};

inline const char* ToString(BotState state)
{
    switch (state)
    {
    case BotState::Connecting:   return "Connecting";
    case BotState::Connected:    return "Connected";
    case BotState::LoggingIn:    return "LoggingIn";
    case BotState::LoggedIn:     return "LoggedIn";
    case BotState::EnteringRoom: return "EnteringRoom";
    case BotState::InRoom:       return "InRoom";
    case BotState::Playing:      return "Playing";
    case BotState::Finished:     return "Finished";
    case BotState::Failed:       return "Failed";
    case BotState::Disconnected: return "Disconnected";
    default:                     return "Unknown";
    }
}
} // namespace Bot
