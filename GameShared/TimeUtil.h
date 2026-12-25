#pragma once

#include <chrono>
#include <cstdint>

// 패킷에 싣는 시각은 모두 Unix epoch 기준 밀리초 (서버/클라이언트 공통)
inline std::int64_t NowUnixMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

template <typename Rep, typename Period>
std::int32_t ToMs32(std::chrono::duration<Rep, Period> duration)
{
    return static_cast<std::int32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(duration).count());
}
