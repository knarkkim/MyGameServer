#pragma once

#include <cstdint>

// Res 패킷의 return_code 값 (0 = 성공).
// TODO : 종류가 늘어나면 proto enum으로 옮긴다
namespace ReturnCode
{
    constexpr std::int32_t UNDEFINED = 0;

    constexpr std::int32_t OK = 200;
    constexpr std::int32_t INVALID_REQUEST = 400;
    constexpr std::int32_t INTERNAL_ERROR = 500;    // 서버 예외

    // 로그인 (1000 ~ 1999)
    constexpr std::int32_t INVALID_ACCOUNT      = 1000;
    constexpr std::int32_t ALREADY_LOGGED_IN    = 1001;
    constexpr std::int32_t DUPLICATE_LOG_IN     = 1002;
    constexpr std::int32_t SERVER_FULL          = 1003;

    // 방 (2000 ~ 2999)
    constexpr std::int32_t ROOM_NOT_FOUND       = 2000; // 방이 없음
    constexpr std::int32_t ALREADY_IN_ROOM      = 2001; // 이미 입장한 플레이어
    constexpr std::int32_t ROOM_FULL            = 2002; // 정원 초과
    constexpr std::int32_t GAME_IN_PROGRESS     = 2003; // 이미 시작했거나 끝난 게임
    constexpr std::int32_t NOT_LOGGED_IN        = 2004; // 로그인 전에 입장 요청
} // namespace ReturnCode
